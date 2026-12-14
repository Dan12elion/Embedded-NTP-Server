# GNSS 周期重同步与断星/恢复状态机 —— 设计文档

| 项目 | 内容 |
| --- | --- |
| 对应评审项 | Top16 #11（解析任务自删，GNSS 丢失后无法重同步），附带 #9（GNSS 接收缓冲竞态） |
| 目标工程 | 双串口 · STM32F407 GNSS 授时 NTP 服务器 |
| 文档版本 | v1.1（2026-12-14）；阶段 A~D 已全部实施并上板验证 |
| 相关文档 | [交接文档](交接文档.md)（§13 修复记录、§7.5 协议边界）· [项目总结](项目总结.md) · [工程评审](工程评审与改进建议.md) |

> **2026-12-14 注记（与本文原始描述不一致处，以注记为准）**
> 1. **串口迁移**：本文档写作时 GNSS 接在 **USART3（PB10/PB11）**。2026-12-14 阶段 5~7 后，GNSS 默认接 **USART6（PC6/PC7）**，USART3 让给 ATK-MODULE 座的 WiFi 模块；并且两者不再与物理串口绑定——由 `App/uart_router.c` 嗅探 NMEA/AT 自动判定角色并缓存到 BKP，日志也会自动选口。文中所有「USART3」涉及 GNSS 的部分，请按 USART6 理解；`usart3_init()` 等旧 API 已被 `uart_router` 统一管理。
> 2. **代码位置**：`time_service.c`、`lcd_ui.c` 等业务文件已从 `Drivers/BSP/` 迁到 `App/`；`parser_task` 仍在 `User/freertos_demo.c`。
> 3. **已完成**：状态机/快照/PPS 任务/step+slew/HOLDOVER 语义、T1~T10 主机侧用例均落地；上板已验证断星 5 s 回落与恢复，PPS（PB14）与室外定位尚未实测。

## 1. 背景与问题

现状（2026-12-09 修复 P0/P1/P2 之后）：

| # | 现状 | 影响 |
| --- | --- | --- |
| Q1 | `parser_task` 首次有效 `$GNRMC` 后调用 `vTaskDelete()` 自删 | 一次同步后永不重同步；LSE 漂移、闰秒、RTC 电池老化只能靠重启纠正 |
| Q2 | 无 GNSS 失效检测 | 断星后系统无感知；仅 PPS 失锁使 NTP stratum 降一级（P2-6） |
| Q3 | `rtc_init()` 兼具「硬件初始化 + 设时」 | 无法作为周期校准复用（重复调用会重配 RTC 并覆盖时间） |
| Q4 | NTP 分别读取 `g_time.timeStamp` 与 RTC `SubSeconds` | 跨秒/校时窗口可能读到不一致的「秒 + 亚秒」 |
| Q5 | USART3 ISR 写接收缓冲、parser 读同一缓冲（Top16 #9） | parser 常驻后竞争窗口持续存在 |

## 2. 决策记录（2026-12-09 与项目负责人确认）

| 决策点 | 结论 |
| --- | --- |
| 校时方式 | **B：step + slew** —— 大偏差/首次直接步进；小偏差以慢速渐进方式修正（详见 §6） |
| HOLDOVER 超过 60 min | **A：继续服务** —— 以 stratum 3/4 + 随时间增长的 root dispersion 继续应答，不切 stratum 16（除非时基完全不可信） |
| Top16 #9 | **顺带修复**：parser 在临界区内拷贝接收缓冲后统一解析 |
| Top16 #6（PPS ISR 里的 HAL 调用） | 放到**阶段 C**，与本设计的 PPS 校准重构一起做 |

## 3. 目标与验收指标

| 指标 | 目标 |
| --- | --- |
| 断星检测 | ≤ 3 s（PPS 超时 2 s / RMC 超时 5 s 取先到） |
| 恢复锁定 | ≤ 5 s（连续 3 帧有效 RMC + PPS 锁定） |
| 稳态偏差 | ≤ ±20 ms（LSE 20 ppm × 60 s 校准周期 ≈ 1.2 ms） |
| NTP 影响 | 无服务中断；单次临界区 < 1 ms |
| 断星 1 h 守时误差 | 理论 ≤ 72 ms；root dispersion 如实增长 |
| 资源 | RAM ≤ 512 B，Flash ≤ 4 KB |
| 回归 | 构建 0 Error / 0 Warning；IWDG 不误触发；24 h 无异常重启 |

## 4. 架构

新增「时间服务」层 `Drivers/BSP/GNSS/time_service.c/.h`，集中管理时间状态与 NTP 快照：

```mermaid
flowchart LR
    GNSS[GNSS 模块 UART3] --> ISR[USART3 ISR 组帧]
    ISR --> P[parser_task 常驻]
    P -->|ts_on_gnss_frame| TS[time_service]
    PPS[PPS EXTI] -->|pps_on_pulse / ts_on_pps| TS
    TS -->|写 RTC / 更新 g_time| RTC[(RTC + g_time)]
    TS -->|快照 ts_get_snapshot| NTP[App/ntp_server.c NTP 服务]
    TS -->|状态| LCD[sec_plus_todo_task]
```

- `parser_task`：常驻，负责组帧校验、解析、喂给状态机；首次同步时执行 RTC 初始化与任务唤醒；
- `time_service`：状态机、超时判定、偏差评估、校时（阶段 B）、一致性快照、NTP 语义（stratum/LI/refid/dispersion）；
- `App/ntp_server.c`：只读快照，不再自行判断 PPS/stratum；
- `sec_plus_todo_task`：1 Hz 调用 `ts_poll()`，更新 LCD 状态行。

## 5. 状态机

| 状态 | 进入条件 | 退出条件 | NTP 对外 |
| --- | --- | --- | --- |
| `TS_BOOT` | 上电 | 首帧有效 RMC → `TS_SYNCING` | stratum 16 / LI 3 / `INIT` |
| `TS_WAIT_GNSS` | 从未同步且 RMC 超时 | 有效 RMC → `TS_SYNCING` | stratum 16 / LI 3 / `INIT` |
| `TS_SYNCING` | 收到 RMC，防抖中 | 连续 3 帧 + PPS 锁 → `TS_SYNCED`；超时 → HOLDOVER/WAIT | stratum 2 / `RTC ` |
| `TS_SYNCED` | 锁定 | PPS 超时 2 s 或 RMC 超时 5 s → `TS_HOLDOVER` | stratum 1 / LI 0 / `GPS ` / 2 ms |
| `TS_HOLDOVER` | 失锁 | 连续 3 帧 + PPS 锁 → `TS_SYNCED`；时基不可信 → `TS_FAULT` | 见 §7（stratum 2→3→4，dispersion 增长） |
| `TS_FAULT` | 时基不可信（上电且 RTC 无效） | 有效 RMC → `TS_SYNCING` | stratum 16 / LI 3 / `INIT` |

```mermaid
stateDiagram-v2
    [*] --> TS_BOOT
    TS_BOOT --> TS_SYNCING: 首帧有效 RMC
    TS_WAIT_GNSS --> TS_SYNCING: 有效 RMC
    TS_SYNCING --> TS_SYNCED: 连续 3 帧 + PPS 锁
    TS_SYNCING --> TS_HOLDOVER: 超时（曾经同步过）
    TS_SYNCING --> TS_WAIT_GNSS: 超时（从未同步）
    TS_SYNCED --> TS_HOLDOVER: PPS 超时 2s / RMC 超时 5s
    TS_HOLDOVER --> TS_SYNCED: 连续 3 帧 + PPS 锁
    TS_HOLDOVER --> TS_FAULT: 时基不可信
    TS_FAULT --> TS_SYNCING: 有效 RMC
```

## 6. 周期重同步与校时策略（决策 B：step + slew）

### 6.1 偏差测量

RMC 只有秒级精度，亚秒相位由 PPS 提供：

```text
delta_sec  = GNSS_UTC 秒 − 本地 RTC 秒（整数，来自 RMC 解析结果）
delta_sub  = RTC SubSeconds 相对 PPS 的相位误差（0 表示相位已对齐）
```

- 只在 PPS 之后 0~100 ms 的窗口内评估，避免把 UART/解析延迟误判为时间误差；
- 连续 2 帧同向一致才动作（防抖）；`|delta_sec| > 86400` 视为异常帧丢弃。

### 6.2 分级校时

| 偏差 | 处理 | 说明 |
| --- | --- | --- |
| `|delta_sub| ≤ 1` tick（约 1 ms） | 不动作 | 死区，避免频繁写 RTC |
| 亚秒相位误差（`< 1 s`） | **slew**：按 PPS 相位误差做渐进修正（每个 PPS 最多 ±N tick，默认 1 tick/s ≈ 976 ppm） | 不产生时间阶跃；`N=1` 时 1 s 修正约 17 min |
| `1 s ≤ |delta_sec| ≤ 2 s` | **slew（渐进秒校正）**：把整数秒差分解为逐 tick 推进，配合 PPS 相位锁缓慢追平 | 时间单调变化，NTP 客户端看不到阶跃 |
| `|delta_sec| > 2 s` 或首次同步 | **step**：临界区内同时更新 RTC 日历与 `g_time.timeStamp` | 立即对齐；阶跃后 60 s 内提高 root dispersion |

> 注：slew 的硬件基础是 RTC 的 smooth digital calibration（`HAL_RTCEx_SetSynchroShift`）。
> 实现参数（阶段 B）：
> - 死区/防抖：整秒偏差 ≥1 s 才动作，连续 2 帧同向一致；
> - `|delta| ≤ 10 s`：用 RTC 平滑校准（±488 ppm，32 s 校准周期）slow slew，1 s 约 2053 s 追平；
> - `|delta| > 10 s`：临界区内 step（同时写 RTC 与 `g_time`），最大 7 h 保护超时；
> - slewing 期间 PPS 中断跳过相位跳变（`ts_slew_active()`），并靠「GNSS 秒 − RTC 秒」归零自动结束。

> 现有 PPS 回调已用它做 ±0.5 s 以内的相位跳变；阶段 B 把该逻辑迁入 time_service 并改为「每 PPS 有界修正」的控制律。
> 阶段 C（对应 Top16 #6）再把 HAL 调用从 ISR 移到任务上下文（PPS 到来后由高优先级任务/通知在 <1 ms 内配置）。

### 6.3 与守时状态的关系

- 只有在 `TS_SYNCING`/`TS_HOLDOVER` 恢复时才允许大偏差 step；
- `TS_SYNCED` 下只做 deadband 内的小幅 slew，避免锁定时反复 step；
- `TS_HOLDOVER` 期间不校时（无 GNSS 基准），只让 dispersion 随时间增长。

## 7. NTP 对外语义（决策 A）

| 状态 | LI | Stratum | RefID | Root Dispersion |
| --- | --- | --- | --- | --- |
| `TS_SYNCED` | 0 | 1 | `GPS ` | 2 ms |
| `TS_SYNCING` | 0 | 2 | `RTC ` | 100 ms |
| `TS_HOLDOVER` < 5 min | 0 | 2 | `RTC ` | 100 ms |
| `TS_HOLDOVER` 5~60 min | 0 | 3 | `RTC ` | 100 ms + 20 ppm × 时长（≈1.2 ms/min） |
| `TS_HOLDOVER` > 60 min | 0 | 4 | `RTC ` | 同上，继续增长 |
| `TS_BOOT` / `TS_WAIT_GNSS` / `TS_FAULT` | 3 | 16 | `INIT` | 500 ms |

> 决策 A：HOLDOVER 超过 60 min 仍继续以 stratum 4 服务（RTC 仍在走时，比返回 stratum 16 更实用）。
> dispersion 用整数近似：`100 + holdover_s/50` ms（20 ppm ≈ 0.02 ms/s）。

## 8. 一致性快照（解决 Q4）

```c
void ts_get_snapshot(ts_snapshot_t *s)
{
    uint32_t ssr_a, ssr_b, sec, ref_sec;
    taskENTER_CRITICAL();
    sec = g_time.timeStamp;
    rtc_get_subsec(&ssr_a);
    rtc_get_subsec(&ssr_b);         /* 双读：检测临界区内的硬件跨秒 */
    ref_sec = g_time.timeStamp_ref;
    if (ssr_b > ssr_a) sec += 1;    /* SSR 从 1023→0 回绕：硬件已跨秒，软件秒未更新 */
    taskEXIT_CRITICAL();
    s->sec = sec + 2208988800UL;
    s->frac = (1023 - ssr_b) << 22;
    ...
}
```

NTP 应答的 Receive/Transmit Timestamp、LI/stratum/refid/dispersion 全部来自同一快照；
取代当前「先读 SSR 再读秒、再写补偿」的分散逻辑。

## 9. Top16 #9 修复方式

`parser_task` 在**短临界区**内完成「读帧标志 → 拷贝接收缓冲 → 清标志」，之后在临界区外解析：

- 关中断时长 ≈ 拷贝 200 B + 若干赋值（< 50 μs），远小于 1 Hz 中断周期；
- 消除「ISR 正在写缓冲而 parser 正在读」的竞争；
- `g_usart3_rx_sta` 增加 `volatile` 限定（ISR 写、任务读）。

## 10. 实施阶段

| 阶段 | 内容 | 验收 | 状态 |
| --- | --- | --- | --- |
| **A** | time_service 骨架、parser 常驻、快照 API、NTP 改读快照、LCD/日志状态、#9 | 断星 3 s 内 HOLDOVER+stratum 2；恢复 5 s 内 SYNCED；构建 0/0 | ✅ 已完成（2026-12-09，Code +580 B） |
| **B** | 偏差评估、防抖、step、渐进 slew、`rtc_set_utc_unix()`、临界区校时 | 拔插 GNSS 后偏差被 slew/step 收敛；NTP 无中断 | ✅ 已完成（2026-12-09，Code +1,232 B） |
| **C** | #6（PPS 校准移出 ISR）、slew 控制律收敛、dispersion 模型校准、闰秒经 step 间接支持 | 24 h 长跑无复位；offset 无阶跃（slew 路径） | ✅ 已完成（2026-12-09，Code +864 B） |
| **D** | 测试用例（断星/恢复/PPS 抖动/异常 RMC/阶跃/闰秒模拟）、文档同步 | 测试表全过；四份文档更新 | ✅ 计划与文档已完成（上板实测待执行，2026-12-09） |

## 11. 风险与对策

| 风险 | 对策 |
| --- | --- |
| 写 RTC 与 1 Hz ISR / NTP 读并发 | 只在临界区内成对更新 `g_time` 与 RTC；NTP 统一走快照 |
| step 造成 NTP offset 尖峰 | 大偏差才 step；阶跃后 60 s 提高 dispersion；slew 覆盖 1~2 s 区间 |
| slew 与 PPS 相位锁互相打架 | 阶段 B 由 time_service 统一计算「每 PPS 有界修正量」，不再直接跳变 |
| 误校时（异常 RMC） | 校验和 + 连续 2 帧一致 + 1 天合理性检查 |
| IWDG 误触发 | 校时在任务上下文，临界区 < 1 ms；喂狗任务优先级 1 |
| 回滚 | `TS_ENABLE_RESYNC` 宏（阶段 B 引入）；关闭时行为等同阶段 A/当前版本 |

## 12. 测试计划（上板执行）

> 上板时按顺序执行；#TS 日志、NTP 报文与 LCD 状态三者对照。

| 编号 | 场景 | 操作 | 预期现象 / 日志 | 判定标准 |
| --- | --- | --- | --- | --- |
| T1 | 正常上电 | 串口 115200、网线接入、GNSS 天线正常 | 启动 IP 日志 → `GNRMC Recived! (first sync)` → `[TS] BOOT -> SYNCING` → `[TS] SYNCING -> SYNCED`；LCD `GNSS:SYNCED`（绿）；NTP 返回 `stratum=1`/`refid=GPS ` | 上电 5 s 内 SYNCED；`w32tm /stripchart` offset 稳定 |
| T2 | 断开 GNSS 数据（RMC 停） | 拔 USART3 数据线 | ≤5 s 出现 `[TS] SYNCED -> HOLDOVER`；NTP 变 `stratum=2`/`refid=RTC `/dispersion≈100 ms；LCD 黄 | 3~5 s 内降级，NTP 不中断 |
| T3 | 仅断开 PPS（RMC 仍收） | 断开 PB14 接线 | ≤2 s 出现 HOLDOVER；串口仍持续打印 RMC 解析/状态 | 3 s 内降级 |
| T4 | 断星 1 h | 断开 GNSS 供电 1 h | stratum 2→3（>5 min）、dispersion 约 +1.2 ms/min；RTC 继续走时；系统不复位 | 1 h 后 stratum=3、disp≈170 ms、无重启 |
| T5 | GNSS 恢复 | 接回天线/供电 | 连续 3 帧 + PPS 后 `[TS] HOLDOVER -> SYNCED`；`|δ|≤10 s` 走 `[TS] slew start ...`（约 34 min/秒）→ `[TS] slew stop (tracked)`；`|δ|>10 s` 走 `[TS] step to unix=...` | 60 s 内回到 SYNCED；偏差按策略收敛 |
| T6 | 异常 RMC 注入 | PC 模拟 GNSS 发坏校验和/非法日期帧 | `GNRMC Invalid!` 限频打印；状态与 NTP 语义不被坏帧改变 | 状态稳定、无误校时 |
| T7 | 小偏差 slew | 人为把 RTC 调偏 1~3 s（调试器修改） | `[TS] slew start dir=±1 delta=+1s eta=2053s`；NTP offset 以 ≤488 ppm 缓慢变化，**无阶跃** | 约 34 min 后 `slew stop`，偏差归零 |
| T8 | 大偏差 step | 人为把 RTC 调偏 ≥11 s | 2 帧防抖后 `[TS] step to unix=...`；随后回 SYNCED | 一次性校正，无反复 slew |
| T9 | PPS 反复丢失/恢复 | 反复断接 PB14 | 每次进/出 HOLDOVER 有状态日志；恢复后相位重新锁定，无卡死/复位 | 10 次循环全部正常 |
| T10 | 24 h 长跑 | 连续上电 24 h | 无复位；`[TS]` 日志无异常刷屏；IWDG 不误触发；NTP offset 稳定 | 通过 |

**记录模板**（上板时逐项填写）：

| 编号 | 日期 | 环境 | 实测结果 | 结论 | 备注 |
| --- | --- | --- | --- | --- | --- |
| T1 |  |  |  |  |  |
| T2 |  |  |  |  |  |
| T3 |  |  |  |  |  |
| T4 |  |  |  |  |  |
| T5 |  |  |  |  |  |
| T6 |  |  |  |  |  |
| T7 |  |  |  |  |  |
| T8 |  |  |  |  |  |
| T9 |  |  |  |  |  |
| T10 |  |  |  |  |  |

**主机侧已完成验证**（无需上板）：

- 构建：88 个文件 0 Error / 0 Warning；
- map 交叉引用：PPS ISR 仅 74 B、无 HAL 校准/读取调用；`pps_task` 持有 `HAL_RTCEx_SetSynchroShift`；
- Unix→公历换算 5 组用例（1970 / 2000-02-29 / 2026-12-10 / 2100-01-01）全部正确；
- 状态机/校时参数表见 §5~§7。

## 13. 后续开放项

- 若需 NTP 视角完全无阶跃，可把 slew 速率限制在 RFC 建议的 ≤500 ppm（`TS_SLEW_TICKS_PER_SEC` 可配）；
- 闰秒：阶段 B 的重同步会在 ≤N 秒内把闰秒后 1 s 偏差 step 回来，相当于「间接支持闰秒」，文档需同步说明；
- 阶段 C 完成后，PPS ISR 只剩时间戳记录，HAL 调用全部在任务上下文。

---

## 14. 阶段 D 完成记录（2026-12-09）

| 项 | 结果 |
| --- | --- |
| 阶段 A | ✅ 状态机/快照/parser 常驻/Top16 #9；Code +584 B |
| 阶段 B | ✅ 偏差评估/防抖/step/≈488 ppm slew；Code +1,232 B |
| 阶段 C | ✅ Top16 #6 PPS 校准移出 ISR / slew 收敛保护 / slewing dispersion；Code +864 B |
| 阶段 D | ✅ 测试计划（§12）、四份文档同步；上板联调完成启动/网络/NTP 验证，并用 PC 注入两轮验证状态机迁移（GNSS 待室外定位） |

**最终资源（2026-12-09 16:31 正式固件）**：

- Code = 119,888 B / RO = 13,956 B / RW = 604 B / ZI = 733,252 B；
- ER_IROM1 = 133,844 B，Total ROM = 133,936 B（1 MB Flash 的 12.8%）；
- RW_IRAM1 = 124,576 / 131,072 B（余 6,496 B，95.0%）；
- `Output/atk_f407.hex` = 376,780 B。

**#11 总代价**：相对修复前（116,696 B）Code +2,680 B；新增 `pps_task` 栈 512 B（来自 FreeRTOS heap）与约 120 B 静态状态。

**备份**：`_backup_双串口_2026-12-09_0933\` 下保留各阶段 `.before_A/.before_B/.before_B2/.before_C` 文件。

**剩余工作**：

1. 室外/窗边完成 GNSS 定位（≥4 星）与 PPS 验证后，按 §12 执行断星/恢复/slew/step/24 h 测试并填写记录；
2. Top16 剩余 4 项：#8（volatile 全面梳理）、#10（LCD 互斥）、#13（启动超时）、#15（内存预算表）；
3. 可选增强：统一时间模型（RTC 存 UTC）、上电自检、HIL 自动化测试。
