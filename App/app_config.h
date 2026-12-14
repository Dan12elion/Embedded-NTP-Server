/**
 ****************************************************************************************************
 * @file        app_config.h
 * @brief       应用层集中配置（架构优化 阶段 1）
 * @note        任务表、网络默认参数、时区、GNSS/NTP 常量统一在此维护，
 *              避免散落在 User/freertos_demo.c、lwip_comm.c、rtc.c、lwip_demo.c 等文件。
 ****************************************************************************************************
 */

#ifndef __APP_CONFIG_H
#define __APP_CONFIG_H

/* ================================ 任务配置 ================================ */
/* 任务优先级与栈大小（单位：字），集中维护便于统一评估 RAM 预算 */
#define START_TASK_PRIO             5
/* start_task 在启动链上深调用：lwip_comm_init → LCD 启动屏 → 超时降级分支。
 * 128 字实测会触发 stack overflow hook（2026-12-14 上板），故放大到 256 字（1 KB）。 */
#define START_STK_SIZE              256

#define LED1_TASK_PRIO              10
#define LED1_STK_SIZE               128

#define KEY_TASK_PRIO               11
#define KEY_STK_SIZE                128

#define LWIP_DMEO_TASK_PRIO         11
#define LWIP_DMEO_STK_SIZE          1024

#define PARSER_TASK_PRIO            11
#define PARSER_STK_SIZE             512

#define DISPLAY_TASK_PRIO           12
#define DISPLAY_STK_SIZE            258

#define SEC_PLUS_TODO_TASK_PRIO     11
#define SEC_PLUS_TODO_STK_SIZE      256

#define PPS_TASK_PRIO               12
#define PPS_STK_SIZE                128

#define WDG_TASK_PRIO               1
#define WDG_STK_SIZE                128
#define APP_WDG_TIMEOUT_MS          2000     /* 独立看门狗超时时间(ms) */

/* 启动阶段超时（Top16 #13）：任何一步失败都不允许永久卡死。
 * 超时后进入「网络故障」降级：继续创建其余任务、LCD/看门狗正常工作，
 * 只是以太网 NTP 不可用（WiFi/GNSS/LCD 不受影响）。 */
#define APP_NET_INIT_TIMEOUT_MS     30000    /* lwip_comm_init 总重试上限 */
#define APP_PHY_WAIT_TIMEOUT_MS     5000     /* MCU-PHY 通信等待上限 */
#define APP_DHCP_WAIT_TIMEOUT_MS    30000    /* DHCP 等待上限（LWIP_DHCP=1 时生效） */

/* 显示消息队列：项数 x 单项字节数 */
#define DISPLAYMSG_Q_NUM            20
#define DISPLAY_MSG_LEN             200

/* ================================ 网络配置 ================================ */
/* 默认静态 IP：独立测试网段，PC 侧网卡需同网段（如 192.168.7.2/24），
 * 直连时网关不存在也不影响 NTP 服务。 */
#define APP_STATIC_IP0              192
#define APP_STATIC_IP1              168
#define APP_STATIC_IP2              7
#define APP_STATIC_IP3              10

#define APP_STATIC_NETMASK0         255
#define APP_STATIC_NETMASK1         255
#define APP_STATIC_NETMASK2         255
#define APP_STATIC_NETMASK3         0

#define APP_STATIC_GW0              192
#define APP_STATIC_GW1              168
#define APP_STATIC_GW2              7
#define APP_STATIC_GW3              1

/* 调试用远端主机 IP（保留字段，当前未使用） */
#define APP_REMOTE_IP0              192
#define APP_REMOTE_IP1              168
#define APP_REMOTE_IP2              7
#define APP_REMOTE_IP3              2

/* ================================ 时区配置 ================================ */
/* RTC 保存本地时间（UTC+8），NTP 对外输出 UTC */
#define APP_TZ_OFFSET_HOURS         8

/* ============================== GNSS / NTP ============================== */
#define APP_GNSS_BAUD               38400   /* GNSS 模块实测波特率 */

#define APP_NTP_PORT                123
#define APP_NTP_PACKET_SIZE         48      /* NTP 报文长度(字节) */
#define APP_NTP_ROOT_DELAY_MS       1U      /* 链路时延估计(ms) */
#define APP_NTP_ROOT_DISP_MS        2U      /* 累计误差估计(ms) */
#define APP_NTP_ROLLOVER_UNIX       2085978496UL    /* 2036-02-07 07:28:16 UTC（NTP Era 1 起点） */

/* ============================== WiFi / ATK-MW8266D ============================== */
/* ATK MODULE 座（USART3 PB10/PB11）上的 ESP8266 AT 固件：
 * - SoftAP 供手机/PC 直连，UDP 123 作为第二条授时通道（ESP-AT UDP mode 2 远端可变）；
 * - CIPSTART 需要一个占位远端 IP，首个来包会把远端更新为真实客户端。 */
#define APP_WIFI_BAUD               115200
#define APP_WIFI_AP_SSID            "GNSS_NTP"
#define APP_WIFI_AP_PWD             "12345678"
#define APP_WIFI_UDP_PORT           123
#define APP_WIFI_UDP_PEER_PLACEHOLDER   "192.168.4.255"   /* 占位远端，待 P3 实测确认 */
#define APP_WIFI_RETRY_MS           5000    /* AT 初始化失败后的重试间隔 */
#define APP_WIFI_POLL_MS            10      /* +IPD 轮询周期(ms) */
#define APP_WIFI_STATUS_PERIOD_MS   5000    /* SoftAP 客户端数/状态刷新周期(ms) */

#define WIFI_TASK_PRIO              10
#define WIFI_TASK_STK_SIZE          512

/* ====================== UART 角色自动识别（架构优化 阶段 6） ======================
 * 目标：GNSS / WiFi-AT 模块插在 USART3(PB10/PB11) 或 USART6(PC6/PC7) 任意一口，
 *       上电后由 App/uart_router.c 自动探测角色，业务层只按"角色"收发。
 * 注意：APP_UART_DEFAULT_* 使用 usart.h 中的端口宏（UART_PORT_3/6），
 *       这些宏在 uart_router.c 内展开，app_config.h 不必包含 usart.h。
 */
#define APP_UART_AUTODETECT             1       /* 1=自动识别；0=静态绑定（与旧版一致） */
#define APP_UART_DEFAULT_GNSS_PORT      UART_PORT_6   /* 静态回退/缺省：GNSS 在 USART6 */
#define APP_UART_DEFAULT_AT_PORT        UART_PORT_3   /* 静态回退/缺省：AT 在 USART3 */
#define APP_UART_GNSS_PROBE_MS          1500U   /* 全量探测：每个口被动听 NMEA 的时长(ms) */
#define APP_UART_AT_PROBE_MS            400U    /* 全量探测：每口发 AT 等 OK 的时长(ms) */
#define APP_UART_FAST_VERIFY_MS         1200U   /* 缓存命中后的快速校验时长(ms)，需覆盖 1Hz NMEA */

#define UART_ROUTER_TASK_PRIO           8       /* 低于 parser/wifi，高于 start */
#define UART_ROUTER_STK_SIZE            512

/* 阶段 7：日志控制台口自动选择
 * 没有模块在位的 UART 口会被同时作为日志控制台，统一按 APP_LOG_BAUD 输出（方便任何
 * USB-TTL 用同一个波特率就能看到日志）；USART1 调试口固定 115200。 */
#define APP_LOG_BAUD                    115200U

#endif /* __APP_CONFIG_H */
