# 双串口 · STM32F407 GNSS 授时 NTP 服务器

> **Dual-UART GNSS-disciplined NTP server** on 正点原子 探索者 STM32F407ZGT6 + FreeRTOS + lwIP

本项目在正点原子「探索者 STM32F407」开发板上实现一个**由 GNSS 授时的局域网 NTP 服务器**：USART3 接收 GNSS 模块输出的 NMEA-0183 `$GNRMC` 语句，解析出 UTC 时间后校准 STM32 备份域 RTC；RTC 以 1 Hz 唤醒中断维护秒计数，并借助 GNSS 秒脉冲（PPS）对亚秒相位做硬件微调；lwIP 在 **UDP/123** 端口应答标准 NTP 报文。USART1 作为调试串口输出日志，LCD 实时显示网络信息、时间、NTP 客户端地址。

> ⚠️ **当前状态**：本仓库提交的是**开发中快照**。最近一次成功构建的固件为 2025-07-01 版本（仅存在于本地工作区 `Output/`，未入库）；2026-02 的 GNSS 解析重构后源码**当前无法编译通过**。功能正确性问题与修复步骤详见 [交接文档](交接文档.md)。

---

## 功能特性

- **GNSS 授时**：USART3（9600 8N1）接收 `$GNRMC`，做语句头、状态位、异或校验和检查后解析 UTC 时间与日期。
- **RTC 保持与秒计数**：LSE 32.768 kHz（起振失败自动回落 LSI）；RTC WAKEUP 定时器 1 s 中断维护 `g_time.timeStamp`（Unix 秒）。
- **PPS 亚秒对齐**：PB14 上升沿外部中断读取 RTC `SubSeconds`，调用 `HAL_RTCEx_SetSynchroShift()` 在 ±1 s 内做相位微调。
- **NTP 服务器**：lwIP Socket API，UDP/123；应答 48 字节 NTP 报文（Mode 4、Stratum 1、Reference ID `"GPS "`、Precision 0xFA），支持 NTP v3/v4 客户端。
- **网络自适应**：RMII + YT8512C PHY；优先 DHCP，失败自动回退静态 IP `192.168.1.30/24`；支持网线热插拔与链路状态检测。
- **人机界面**：FSMC 16 位并口 MCU 屏显示 IP、时间/日期、NTP 客户端 IP；三色 LED 指示初始化、同步、运行状态。
- **FreeRTOS**：抢占式多任务（7 个业务任务 + lwIP 3 个内部线程），消息队列传递非 NTP 的 UDP 数据并在 LCD 显示。
- **双串口分工**：USART1 = 调试/`printf`；USART3 = GNSS 数据输入。

## 系统架构

```mermaid
flowchart TB
    GPS[GNSS 模块<br/>NMEA-0183 GNRMC + PPS] -->|USART3 9600| U3[usart3 驱动<br/>逐字节中断组帧]
    GPS -->|PPS PB14| EXTI[EXTI15_10 中断]
    U3 --> PARSER[parser_task<br/>校验/解析 GNRMC]
    PARSER -->|写 UTC 时间| RTC[STM32 RTC<br/>LSE/LSI + 1Hz WAKEUP]
    RTC -->|1Hz 中断| TICK[g_time.timeStamp++]
    EXTI -->|读 SubSeconds| SHIFT[RTC 同步移位<br/>HAL_RTCEx_SetSynchroShift]
    TICK --> NTP[lwip_demo_task<br/>UDP:123 NTP Server]
    RTC --> LCD[display_task / sec_plus_task<br/>LCD 显示]
    NTP -->|48B NTP 应答| CLIENT[PC / NTP 客户端]
    ETH[ETH RMII + YT8512C] --> LWIP[lwIP 2.1.3<br/>DHCP / Sockets]
    LWIP --> NTP
    USART1[USART1 115200] --> LOG[printf 调试日志]
    KEY[KEY 扫描] --> TASKS[FreeRTOS 调度]
    TASKS --> PARSER
    TASKS --> NTP
    TASKS --> LCD
```

数据链路一句话概括：**GNSS → USART3 → parser_task → RTC/UTC 秒 → NTP 报文；PPS → EXTI → RTC 亚秒移位**。

## 硬件平台

| 项目 | 规格 |
| --- | --- |
| 开发板 | 正点原子 探索者 F407（ALIENTEK Explorer STM32F407） |
| MCU | STM32F407ZGT6，Cortex-M4F，168 MHz，1 MB Flash，192 KB SRAM（128 KB SRAM + 64 KB CCM） |
| 外部 SRAM | FSMC NE3，1 MB（正点原子板载，用于网络缓冲与内存池） |
| 以太网 | RMII，YT8512C PHY（`PHY_TYPE = YT8512C`，PHY 地址 0x00） |
| GNSS | 外部 NMEA-0183 模块，USART3，9600 8N1，输出 `$GNRMC` |
| 调试串口 | USART1，PA9/PA10，115200 8N1（板载 USB 转串口） |
| RTC 时钟 | LSE 32.768 kHz；起振失败自动切换 LSI |
| 显示 | FSMC NE4 / A6，16 位并口 MCU 屏（ILI9341/ST7789 等），仅支持 MCU 屏 |
| 调试器 | ST-Link（SWD） |

主要引脚分配：

| 功能 | 引脚 |
| --- | --- |
| USART1 TX / RX | PA9 / PA10 |
| USART3 TX / RX | PB10 / PB11 |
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

> `readme.txt` 为正点原子原始例程说明，其中的 LED 引脚（PE0）、PHY 型号（YT8521）与当前工程不一致，以本表与源码为准。

## 软件栈

| 层 | 组件 | 版本 / 说明 |
| --- | --- | --- |
| 工具链 | Keil MDK-ARM（μVision） | V5.24.x，ARMCC V5.06 update 5（AC5） |
| 器件支持 | Keil.STM32F4xx_DFP | 1.0.8 |
| MCU 驱动 | STM32F4xx_HAL_Driver | HAL，`USE_HAL_DRIVER, STM32F407xx` |
| RTOS | FreeRTOS | V10.4.6，heap_4，堆 35 KB，tick 1 kHz |
| 协议栈 | lwIP | 2.1.3（release），Socket + Netconn API，DHCP，硬件校验和 |
| 应用 | 自定义 | GNSS 解析、RTC 授时、NTP 服务、LCD UI |

## 目录结构

```text
双串口/
├── Drivers/
│   ├── BSP/                 # 板级驱动：GPIO(EXTI/TIM2)、GNSS、RTC、ETHERNET、LCD、LED、KEY、SRAM、DMA
│   ├── CMSIS/               # Cortex-M4 内核与 STM32F4 器件支持
│   ├── STM32F4xx_HAL_Driver # ST HAL 驱动
│   └── SYSTEM/              # 系统级：sys/delay/usart/tim
├── Middlewares/
│   ├── FreeRTOS/            # FreeRTOS 内核与 ARM_CM4F 移植
│   ├── lwip/                # lwIP 2.1.3 + arch 适配层 + lwip_app 应用
│   ├── MALLOC/              # 正点原子内存池管理（内部 SRAM / CCM / 外部 SRAM）
│   └── USMART/              # 串口调试组件（当前未启用）
├── Projects/MDK-ARM/        # atk_f407.uvprojx / uvoptx（Keil 工程）
├── User/                    # main.c、freertos_demo.c、FreeRTOSConfig.h、中断向量
├── Output/                  # Keil 编译输出（已 .gitignore，不入库）
├── readme.txt               # 正点原子原始例程说明
└── keilkill.bat             # 清理 Keil 中间文件脚本
```

核心业务代码集中在 5 个文件：`User/freertos_demo.c`（任务编排）、`Drivers/BSP/GNSS/gnss.c`（NMEA 解析/时间换算）、`Drivers/BSP/RTC/rtc.c`（RTC 与 1 Hz 中断）、`Drivers/BSP/GPIO/gpio.c`（PPS 与 TIM2）、`Middlewares/lwip/lwip_app/lwip_demo.c`（NTP 服务）。

## 快速开始

### 1. 编译

1. 安装 Keil MDK 5.24+，并安装 `Keil.STM32F4xx_DFP.1.0.8` 器件包（AC5 编译器）。
2. 打开 `Projects/MDK-ARM/atk_f407.uvprojx`，Target 选择 `lwIP`。
3. `Rebuild`，生成 `Output/atk_f407.axf` / `atk_f407.hex`。

> 当前源码存在编译错误，直接 Rebuild 会失败。修复步骤见 [交接文档 · 恢复编译](交接文档.md#4-恢复编译的修复清单)。`Output/` 已被 `.gitignore` 排除，仓库中不提供 hex 固件。

### 2. 烧录

使用 ST-Link 通过 SWD 烧录编译生成的 `atk_f407.hex`，或 Keil 中直接 `Download`；建议勾选 Reset and Run。

### 3. 接线与验证

1. USB 线接板载 `USB_UART`，串口工具 115200 打开 USART1 日志；
2. GNSS 模块接 USART3（PB10/PB11，9600），PPS 接 PB14（如硬件已支持）；
3. 网线接入同一局域网，上电后 LCD 显示 IP（DHCP 或静态 `192.168.1.30`）；
4. 在 PC 上验证 NTP：

```powershell
# Windows：观察 5 个样本的偏移
w32tm /stripchart /computer:192.168.1.30 /dataonly /samples:5
```

```bash
# Linux
ntpdate -q 192.168.1.30
# 或 chrony 一次性校时
chronyd -Q 'server 192.168.1.30 iburst'
```

正常情况下返回 `stratum=1`，Reference ID 为 `GPS `。串口日志可见 `GNRMC Recived!`、IP/网关信息以及每秒时间戳维护。

## ⚠️ 当前状态

| 项目 | 状态 | 说明 |
| --- | --- | --- |
| 源码编译 | ❌ 失败 | 2026-02-18 构建记录 11 个错误（`freertos_demo.c`），此后 `gnss.c` 又改但未再构建 |
| 现有 hex | ⚠️ 过期 | `Output/atk_f407.hex` 生成于 2025-07-01，与当前源码不对应，且未入库 |
| 上板功能 | ⚠️ 未验证 | 静态审查发现 GNSS 校验/字段偏移等逻辑问题，详见交接文档 |
| NTP 精度 | ⚠️ 待实测 | 亚秒换算与时间戳打点方式需硬件实测校准 |

这不是一个「开箱即用」的发布版本，而是一份**带完整技术档案的开发中快照**。接手前请先阅读 [交接文档](交接文档.md)。

## 文档

- [项目总结](项目总结.md) —— 系统设计、模块详解、NTP 报文与时间换算、配置参数、内存布局
- [交接文档](交接文档.md) —— 当前状态、编译修复清单、缺陷/风险清单、调试指南、待办路线图

## 版权与致谢

- 工程骨架、BSP/HAL 适配与 `lwIP` 示例改编自**广州市星翼电子科技有限公司（正点原子 ALIENTEK）** 探索者 F407 例程，原始文件版权归其所有（见各文件头注释）。
- GNSS 授时、NTP 服务、RTC 校准与任务编排部分为本项目二次开发。
- NTP 协议参考 [RFC 5905](https://www.rfc-editor.org/rfc/rfc5905)；NMEA 0183 参考各 GNSS 模块手册。
- 本仓库未附带开源许可证；如需对外发布，请先确认正点原子例程代码的授权范围。

---

> 源码文件为 **GBK/ANSI 编码**（Keil 默认中文环境），在 GitHub 网页直接预览中文注释可能显示为乱码，属正常现象；请用 Keil 或设置 GBK 编码的编辑器查看。
