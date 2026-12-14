# 双串口 · STM32F407 GNSS 授时 NTP 服务器

> **Dual-UART GNSS-disciplined NTP server** on 正点原子 探索者 STM32F407ZGT6 + FreeRTOS + lwIP

本项目在正点原子「探索者 STM32F407」开发板上实现一个**由 GNSS 授时的局域网 NTP 服务器**：串口角色（GNSS / WiFi AT）由固件**自动识别**，GNSS 模块输出的 NMEA-0183 `$GNRMC` 解析出 UTC 时间后校准 STM32 备份域 RTC；RTC 以 1 Hz 唤醒中断维护秒计数，并借助 GNSS 秒脉冲（PPS）对亚秒相位做硬件微调。授时出口有两条：**以太网 lwIP（UDP/123）** 与 **WiFi（ATK-MW8266D，ESP-AT SoftAP + UDP/123）**，两者共用同一套 NTP 报文构造。USART1 为调试日志，LCD 实时显示网络、时间、GNSS/PPS 与 NTP 客户端信息。

> ✅ **当前状态（2026-12-14）**：Rebuild **0 Error / 0 Warning**（96 个文件：95 C + 1 汇编），已上板运行。启动/LCD/以太网/NTP/WiFi SoftAP 均验证通过；串口角色自动识别与日志控制台自动选口已实测（`USART3=AT USART6=GNSS (auto)`）。网络默认使用**独立测试网段固定静态 IP `192.168.7.10/24`**（`LWIP_DHCP=0`，网关 `192.168.7.1`，PC 需配 `192.168.7.2/24`）。WiFi 侧 SoftAP `GNSS_NTP`（密码 `12345678`）已能被手机连接并分配 `192.168.4.x`；**待完成**：手机/PC NTP 客户端对 WiFi 通道 UDP/123 的端到端授时实测，以及室外 GNSS 定位（≥4 星）+ PPS 锁定后的 `stratum=1` 精度验证。

---

## 功能特性

- **GNSS 授时**：GNSS 口（默认 USART6，PC6/PC7，38400 8N1；自动识别后可落在 USART3）接收 `$GNRMC`，做语句头、状态位、异或校验和检查后解析 UTC 时间与日期。
- **RTC 保持与秒计数**：LSE 32.768 kHz（起振失败自动回落 LSI）；RTC WAKEUP 定时器 1 s 中断维护 `g_time.timeStamp`（Unix 秒）。
- **PPS 亚秒对齐**：PB14 上升沿中断只记录 `RTC->SSR` 快照并通知 `pps_task`，由任务调用 `HAL_RTCEx_SetSynchroShift()` 做相位微调（HAL 调用移出 ISR）。
- **NTP 服务器**：lwIP Socket API，UDP/123；应答 48 字节 NTP 报文（Mode 4、Precision 0xFA），Stratum/RefID/LI/dispersion 由时间服务状态机给出（锁定 1/`GPS `，守时 2~4/`RTC `，未同步 16/`INIT `）。
- **WiFi 授时通道（第二条出口）**：ATK-MW8266D（ESP-AT 固件）经 USART3 挂在板载 ATK MODULE 座；固件启动 SoftAP `GNSS_NTP`/`12345678`、AP IP `192.168.4.1`，用 `AT+CIPSTART="UDP",...,2`（远端可变）打开 UDP/123，收到 NTP 请求后回 48 字节应答；与以太网通道共用 `ntp_build_reply()` 纯函数。
- **串口角色自动识别**：上电时 `uart_router` 在 USART3/USART6 上嗅探 NMEA（`$GNRMC`）与 AT（`AT`→`OK`），自动判定 GNSS/AT，结果缓存到 BKP 寄存器供下次上电快速校验；支持运行中热切换（例如 GNSS 插到 AT 口会被自动提升为 GNSS）。
- **日志控制台自动选口**：无模块在位的串口自动加入日志位图（USART1 恒在），模块口只跑数据、不发调试日志；AT 口被选作日志口时自动抑制 AT 发送，避免日志字节污染 AT 通道。
- **守时状态机与周期重同步（#11）**：`parser_task` 常驻并按帧校准；断星自动进入 HOLDOVER（stratum 逐级降、dispersion 增长）；恢复后按偏差 step 或 ≈488 ppm 平滑 slewing；PPS 丢失 2 s / RMC 超时 5 s 内降级，LCD 显示 `GNSS:SYNCED/HOLDOVER`。
- **固定静态 IP（独立测试网段）**：RMII + YT8512C PHY；默认静态 IP `192.168.7.10/24`、网关 `192.168.7.1`（`LWIP_DHCP=0`，地址在 `lwip_comm.c` 编译期配置，NTP 客户端无需再找动态地址；直连 PC 时 PC 配 `192.168.7.2/24` 即可）；MAC 侧不自协商、由 PHY 自行协商 + `lwip_link_thread` 热插拔检测，避免直连 PC 时链路重建慢导致启动卡死；支持网线热插拔与链路状态检测。
- **人机界面**：FSMC 16 位并口 MCU 屏显示 IP、时间/日期、NTP 客户端 IP；三色 LED 指示初始化、同步、运行状态。
- **FreeRTOS**：抢占式多任务（9 个业务任务 + lwIP 内部线程），消息队列传递非 NTP 的 UDP 数据并在 LCD 显示；堆 38 KB（`configTOTAL_HEAP_SIZE`）。
- **串口分工（自动，不再硬编码）**：USART1 = 调试/`printf` 基准；USART3 = WiFi AT（ATK MODULE 座，PB10/PB11）；USART6 = GNSS（PC6/PC7）；USART3/USART6 角色由固件自动识别并缓存。

## 系统架构

```mermaid
flowchart TB
    GPS[GNSS 模块<br/>NMEA-0183 GNRMC + PPS] -->|USART6 38400（自动识别）| U3[usart6 驱动<br/>逐字节中断组帧]
    GPS -->|PPS PB14| EXTI[EXTI15_10 中断]
    U3 --> PARSER[parser_task<br/>校验/解析 GNRMC]
    PARSER -->|写 UTC 时间| RTC[STM32 RTC<br/>LSE/LSI + 1Hz WAKEUP]
    RTC -->|1Hz 中断| TICK[g_time.timeStamp++]
    EXTI -->|读 SubSeconds| SHIFT[RTC 同步移位<br/>HAL_RTCEx_SetSynchroShift]
    TICK --> NTP[lwip_demo_task<br/>UDP:123 NTP Server]
    RTC --> LCD[display_task / sec_plus_task<br/>LCD 显示]
    NTP -->|48B NTP 应答| CLIENT[PC / NTP 客户端]
    ETH[ETH RMII + YT8512C] --> LWIP[lwIP 2.1.3<br/>Static IP / Sockets]
    LWIP --> NTP
    AT[ATK-MW8266D<br/>ESP-AT SoftAP GNSS_NTP] -->|USART3 AT| WIFI[wifi_service_task<br/>UDP:123 NTP Server]
    WIFI -->|48B NTP 应答| PHONE[手机 / WiFi 客户端]
    USART1[USART1 115200] --> LOG[printf 调试日志]
    KEY[KEY 扫描] --> TASKS[FreeRTOS 调度]
    TASKS --> PARSER
    TASKS --> NTP
    TASKS --> LCD
```

数据链路一句话概括：**GNSS → USART6（自动识别） → parser_task → RTC/UTC 秒 → NTP 报文（以太网 + WiFi 双出口）；PPS → EXTI → RTC 亚秒移位**。

## 硬件平台

| 项目 | 规格 |
| --- | --- |
| 开发板 | 正点原子 探索者 F407（ALIENTEK Explorer STM32F407） |
| MCU | STM32F407ZGT6，Cortex-M4F，168 MHz，1 MB Flash，192 KB SRAM（128 KB SRAM + 64 KB CCM） |
| 外部 SRAM | FSMC NE3，1 MB（正点原子板载，用于网络缓冲与内存池） |
| 以太网 | RMII，YT8512C PHY（`PHY_TYPE = YT8512C`，PHY 地址 0x00） |
| WiFi | 正点原子 ATK-MW8266D（ESP8266 + ESP-AT），插 ATK MODULE 座，USART3（PB10/PB11），RST=PF6、IO_0=PC0 |
| GNSS | 外部 NMEA-0183 模块，默认 USART6（PC6/PC7），38400 8N1，输出 `$GNRMC`；角色由固件自动识别 |
| 调试串口 | USART1，PA9/PA10，115200 8N1（板载 USB 转串口） |
| RTC 时钟 | LSE 32.768 kHz；起振失败自动切换 LSI |
| 显示 | FSMC NE4 / A6，16 位并口 MCU 屏（ILI9341/ST7789 等），仅支持 MCU 屏 |
| 调试器 | ST-Link（SWD） |

主要引脚分配：

| 功能 | 引脚 |
| --- | --- |
| USART1 TX / RX | PA9 / PA10 |
| USART3 TX / RX（WiFi AT） | PB10 / PB11 |
| USART6 TX / RX（GNSS） | PC6 / PC7 |
| WiFi RST / IO_0 | PF6 / PC0 |
| ETH_MDIO / MDC | PA2 / PC1 |
| ETH_RMII_REF_CLK / CRS_DV | PA1 / PA7 |
| ETH_RXD0 / RXD1 | PC4 / PC5 |
| ETH_TX_EN / TXD0 / TXD1 | PG11 / PG13 / PG14 |
| ETH_RESET | PD3 |
| GNSS PPS（外部中断） | PB14（上升沿） |
| TIM2 调试输出 | PA5（1 ms 翻转） |
| LED0 / LED1 | PF9 / PF10 |
| KEY0 / KEY1 / KEY2 / WKUP | PE4 / PE3 / PE2 / PA0 |
| LCD_BL / CS / RS | PB15 / PG12 / PF12 |

> 根目录 `readme.txt`（正点原子 UDP 例程说明）已于 2026-12-09 删除（P2-11），以本 README 与源码为准。

## 软件栈

| 层 | 组件 | 版本 / 说明 |
| --- | --- | --- |
| 工具链 | Keil MDK-ARM（μVision） | V5.24.x，ARMCC V5.06 update 5（AC5） |
| 器件支持 | Keil.STM32F4xx_DFP | 1.0.8 |
| MCU 驱动 | STM32F4xx_HAL_Driver | HAL，`USE_HAL_DRIVER, STM32F407xx` |
| RTOS | FreeRTOS | V10.4.6，heap_4，堆 38 KB，tick 1 kHz |
| 协议栈 | lwIP | 2.1.3（release），Socket + Netconn API，静态 IP（DHCP 可裁剪），`MEM_SIZE=21 KB`，硬件校验和 |
| 应用 | 自定义 | GNSS 解析、RTC 授时、NTP 服务、LCD UI |

## 目录结构

```text
双串口/
├── App/                      # 应用层：app_main / app_config / time_service / gnss_service / ntp_server / lcd_ui / uart_router / wifi_at / wifi_service
├── Drivers/
│   ├── BSP/                  # 板级驱动：GPIO(EXTI/TIM2)、GNSS(gnss_port 仅串口)、WIFI(wifi_port 控制脚)、RTC、ETHERNET、LCD、LED、KEY、SRAM、DMA
│   ├── CMSIS/                # Cortex-M4 内核与 STM32F4 器件支持
│   ├── STM32F4xx_HAL_Driver # ST HAL 驱动
│   └── SYSTEM/               # 系统级：sys/delay/usart/tim（tim.c 已删除，TIM2 见 gpio.c）
├── Middlewares/
│   ├── FreeRTOS/             # FreeRTOS 内核与 ARM_CM4F 移植
│   ├── lwip/                 # lwIP 2.1.3 + arch 适配层（lwip_app 组已删除）
│   ├── MALLOC/               # 正点原子内存池管理（内部 SRAM / CCM / 外部 SRAM）
│   └── USMART/               # 串口调试组件（已移出编译，目录保留，P2-13）
├── Projects/MDK-ARM/         # atk_f407.uvprojx / uvoptx（Keil 工程）
├── User/                     # main.c、freertos_demo.c、FreeRTOSConfig.h、中断向量
├── Output/                   # Keil 编译输出（已 .gitignore，不入库）
├── tools/                    # 源码卫生检查脚本（check_source_hygiene.py）
├── .github/workflows/        # GitHub Actions：编码/乱码/全角标点检查
├── .editorconfig             # UTF-8 + CRLF 约定
└── keilkill.bat              # 清理 Keil 中间文件脚本
```

核心业务代码在 `App/` 层：`app_main.c`（入口）、`app_config.h`（全部可调参数）、`time_service.c`（状态机/step-slew 校时）、`gnss_service.c`（NMEA 解析/时间换算）、`ntp_server.c`（NTP 服务）、`lcd_ui.c`（仪表盘 UI）；`User/freertos_demo.c` 只做任务编排，`Drivers/BSP/` 只做硬件操作。

## 快速开始

### 1. 编译

1. 安装 Keil MDK 5.24+，并安装 `Keil.STM32F4xx_DFP.1.0.8` 器件包（AC5 编译器）。
2. 打开 `Projects/MDK-ARM/atk_f407.uvprojx`，Target 选择 `lwIP`。
3. `Rebuild`，生成 `Output/atk_f407.axf` / `atk_f407.hex`。

> 2026-12-09 起 Rebuild 直接通过（**0 Error / 0 Warning**）；构建/链接/下载相关问题见[交接文档 §7.4 常见故障排查](交接文档.md#74-常见故障排查表)。`Output/` 已被 `.gitignore` 排除，仓库不提供 hex，需本地编译生成。

### 2. 烧录

使用 ST-Link 通过 SWD 烧录编译生成的 `atk_f407.hex`，或 Keil 中直接 `Download`；建议勾选 Reset and Run。

### 3. 接线与验证

1. USB 线接板载 `USB_UART`，串口工具 115200 打开 USART1 日志；若板子没有板载 CH340，也可把 USB-TTL 的 RXD 接到 **PC6（USART6 TX）** 看同一份日志（固件会自动把无模块串口加入日志位图）；
2. GNSS 模块默认接 **USART6（PC6=TX、PC7=RX，38400）**——本工程模块实测值，其它模块请改 `App/app_config.h` 的 `APP_GNSS_BAUD`；PPS 接 PB14（可选，接上才能 stratum 1）。串口角色由固件自动识别，GNSS 接到 USART3 也能自动工作；
3. WiFi：把 **ATK-MW8266D 插进板载 ATK MODULE 座**（P2 跳线保持 PB10↔GBC_RX、PB11↔GBC_TX），固件上电后自动 SoftAP `GNSS_NTP`/`12345678`，AP IP `192.168.4.1`；
4. 网线直连 PC（或接入同一交换机；独立网段 `192.168.7.0/24`）；PC 网卡需配置静态地址 `192.168.7.2/24`（不要保持 DHCP），测试时建议禁用 Wi-Fi 以免同网段路由干扰；上电后 LCD 显示固定 IP `192.168.7.10`（网关 `192.168.7.1`）；
5. 在 PC 上验证 NTP：

```powershell
# Windows：观察 5 个样本的偏移
w32tm /stripchart /computer:192.168.7.10 /dataonly /samples:5
```

```bash
# Linux
ntpdate -q 192.168.7.10
# 或 chrony 一次性校时
chronyd -Q 'server 192.168.7.10 iburst'
```

> **改 IP**：编辑 `App/app_config.h` 的 `APP_STATIC_IP` / `APP_NETMASK` / `APP_GATEWAY` / `APP_REMOTE_IP`（`lwip_comm.c` 直接引用这组宏），重新编译烧录即可；默认使用独立网段 `192.168.7.0/24`，PC 直连时配 `192.168.7.2/24` 即可，不与常见家用路由网段冲突。若想临时恢复 DHCP，把 `Middlewares/lwip/arch/lwipopts.h` 里的 `LWIP_DHCP` 改为 `1`（DHCP 超时会回退到上述静态地址）。

> **直连 PC 启动卡在 `Network: retrying`**：这是 MAC 侧阻塞式自协商等待（最长 5 s）与 PC 网卡链路重建慢（实测 6~8 s）叠加造成的复位死循环；`ethernet.c` 已改为 MAC 固定 100M 全双工、PHY 仍自协商，链路启停交给 `lwip_link_thread`（每 100 ms 轮询 PHY BSR）。详见交接文档 13.11。若现场 PHY 最终只协商出 10M/半双工，可把 `ethernet.c` 中 `AutoNegotiation` 改回 `ETH_AUTONEGOTIATION_ENABLE`（会恢复启动等待行为）。

WiFi 侧验证：手机连 `GNSS_NTP`（密码 `12345678`）后应拿到 `192.168.4.x`，NTP 客户端指向 `192.168.4.1`、UDP 123 即可（ESP-AT UDP 远端可变模式，服务端端口固定 123）；LCD 的 WIFI 行显示 SoftAP 状态与已连客户端信息。

正常情况下返回 `stratum=1`，Reference ID 为 `GPS `——**前提是 GNSS 已授时且 PPS 已接入并锁定**；未接 PPS 会返回 `stratum=2` / `RTC `，属正常降级（见交接文档 §7.5）。串口日志（英文）应依次出现 `MAC address...`、`Static IP address...`、`GNRMC Recived!`、`UTCTime = ...`、`GNRMC Parsered!`，WiFi 通道还会出现 `[WIFI] AT ok @115200`、`[WIFI] SoftAP "GNSS_NTP" up`、`[WIFI] UDP 123 opened`。

## ✅ 当前状态（2026-12-14）

| 项目 | 状态 | 说明 |
| --- | --- | --- |
| 源码编译 | ✅ 通过 | Rebuild **0 Error / 0 Warning**，96 个文件；2026-12-14 15:17 Top16 收尾版 Code=126,172 RO=14,080 RW=736 ZI=736,416，hex 394,854 B；内存预算脚本 PASS |
| 架构分层 | ✅ 已完成 | 阶段 1~7：`App/` 层（app_main/app_config/time_service/gnss_service/ntp_server/lcd_ui/uart_router/wifi_at/wifi_service），BSP 只留硬件、`main.c` 四段式初始化；阶段 6/7 新增 UART 角色自动识别与日志自动选口；详见交接文档 §13.12/§13.13 |
| 链接 | ✅ 通过 | `L6971E`（IRAM2/CCM scatter）已修复，`axf/hex/map` 正常生成 |
| 烧录 | ✅ 通过 | ST-Link/V2 驱动已安装（`pnputil` 安装 `oem49.inf`），Keil 下载成功 |
| 上板功能 | ✅ 部分通过 | 启动/LCD/以太网/NTP/WiFi SoftAP/UART 自动识别已验证；GNSS 室内仅 1 星未定位，待室外验证 `SYNCED` |
| 网络与 NTP | ✅ 通过 | 独立网段静态 IP 192.168.7.10（`LWIP_DHCP=0`）；`ntp_query.py` 实测有应答（未接 GNSS 时为 stratum 16/INIT，属正常）；WiFi SoftAP `GNSS_NTP` 手机可连、UDP 123 已打开，NTP 端到端待客户端实测 |
| 人机界面 | ✅ 已实现 | 480×800 仪表盘（NETWORK / TIME / GNSS+PPS / NTP CLIENT / RX），开机进度条（10%→100%）；`lcd_ui.c` 互斥串行化 |
| 鲁棒性 | ✅ 已实现 | IWDG 2 s、栈溢出/堆失败钩子、HardFault 记录、线程安全日志/多口控制台、GNSS 周期重同步/守时状态机、UART 热切换；ETH 链路慢重建不再卡启动；启动联网/PHY/DHCP 均有超时与 FAULT 降级；堆 38 KB + lwIP 21 KB 已按 RAM 余量核算 |
| 代码质量 | ✅ 已整理 | 编码统一 UTF-8（+CI）、死代码清理、文档同步 |
| 上板联调 | ✅ 已修复 | `TIM2_IRQHandler` 缺失（启动死循环）、PPS 早使能、CH340 驱动、USART3 38400、状态机恢复迁移、直连 PC 启动卡 `Network: retrying` |
| NTP 精度 | ⏳ 待实测 | 修复 P1-1 后预期毫秒级，需 `w32tm` / 抓包实测确认 |

> 详细构建数据、缺陷修复记录与验收清单见[交接文档](交接文档.md)（§2、§13）。

## 文档

- [项目总结](项目总结.md) —— 系统设计、模块详解、NTP 报文与时间换算、配置参数、内存布局
- [工程评审与改进建议](工程评审与改进建议.md) —— 第三方视角评审、Top16 缺陷、重构与论文建议
- [GNSS周期重同步设计](GNSS周期重同步设计.md) —— #11 状态机、step/slew 校时策略、测试计划与完成记录
- [内存预算表](内存预算.md) —— Flash/SRAM 硬预算、当前构成与新增功能准则（`tools/check_memory_budget.py` 校验）
- [交接文档](交接文档.md) —— 当前状态、编译修复清单、缺陷/风险清单、调试指南、待办路线图

## 版权与致谢

- 工程骨架、BSP/HAL 适配与 `lwIP` 示例改编自**广州市星翼电子科技有限公司（正点原子 ALIENTEK）** 探索者 F407 例程，原始文件版权归其所有（见各文件头注释）。
- GNSS 授时、NTP 服务、RTC 校准与任务编排部分为本项目二次开发。
- NTP 协议参考 [RFC 5905](https://www.rfc-editor.org/rfc/rfc5905)；NMEA 0183 参考各 GNSS 模块手册。
- 本仓库未附带开源许可证；如需对外发布，请先确认正点原子例程代码的授权范围。

---

> 2026-12-09 起源码统一为 **UTF-8（无 BOM）+ CRLF**（`.bat` 脚本保持 ANSI）。Keil 中查看中文注释请设置 `Edit → Configuration → Editor → Encoding = UTF-8`。仓库附带 `tools/check_source_hygiene.py` 与 GitHub Actions 检查，防止再次混入 GBK 文件、`??` 乱码或全角标点。
