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
#define START_STK_SIZE              128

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
#define APP_WDG_TIMEOUT_MS          2000    /* 独立看门狗超时时间(ms) */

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

#endif /* __APP_CONFIG_H */
