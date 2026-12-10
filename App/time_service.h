/**
 ****************************************************************************************************
 * @file        time_service.h
 * @brief       时间服务：GNSS 同步/守时状态机与 NTP 一致性快照（评审项 #11 阶段 A）
 * @note        阶段 A 只做状态机与快照；周期重同步（step + slew）在阶段 B 实现
 ****************************************************************************************************
 */

#ifndef __TIME_SERVICE_H
#define __TIME_SERVICE_H

#include <stdint.h>

/* 时间服务状态机 */
typedef enum
{
    TS_BOOT = 0,      /* 上电，尚未同步 */
    TS_WAIT_GNSS,     /* 从未同步且等待 GNSS 数据 */
    TS_SYNCING,       /* 收到数据，防抖/锁定中 */
    TS_SYNCED,        /* PPS 锁定 + RMC 新鲜：stratum 1 */
    TS_HOLDOVER,      /* GNSS 丢失，RTC 守时 */
    TS_FAULT          /* 时基不可信：LI=3 / stratum 16 */
} ts_state_t;

/* 一致性快照：秒/亚秒/状态一次性取出，避免跨秒或校时窗口内读到混合状态 */
typedef struct
{
    uint32_t sec;         /* NTP 纪元秒（已含 2208988800） */
    uint32_t frac;        /* NTP 32 位小数 */
    uint32_t ref_sec;     /* Reference Timestamp 秒 */
    uint32_t disp_ms;     /* Root Dispersion（ms） */
    uint32_t holdover_s;  /* 已守时秒数（SYNCED 时为 0） */
    uint16_t stratum;     /* NTP Stratum */
    uint8_t  li;          /* 0=正常, 3=未同步 */
    char     refid[4];    /* "GPS " / "RTC " / "INIT" */
} ts_snapshot_t;

#define TS_SYNC_STREAK          3U              /* 连续有效帧数：达到后才允许宣称 stratum 1 */
#define TS_RMC_TIMEOUT_MS       5000U           /* RMC 超时：超过则判失锁 */
#define TS_PPS_TIMEOUT_MS       2000U           /* PPS 超时 */
#define TS_NTP_DELTA            2208988800UL    /* 1900→1970 秒差 */
#define TS_NTP_FRAC_SHIFT       22U             /* 1024 tick/s → NTP 小数左移 22 位 */
#define TS_RTC_SYNC_PREDIV      1023U           /* RTC SynchPrediv，SubSeconds 从 1023 递减到 0 */
#define TS_DISP_SYNCED_MS       2U              /* 锁定态 root dispersion */
#define TS_DISP_HOLDOVER_MS     100U            /* 守时态 root dispersion 基准 */
#define TS_DISP_FAULT_MS        500U            /* 未同步/故障态 root dispersion */
#define TS_DISP_SLEW_MS         50U             /* slewing 期间额外的不确定度(ms) */

/* 阶段 B：周期重同步策略 */
#define TS_DEBOUNCE_FRAMES      2U              /* 连续同向偏差帧数达到后才动作 */
#define TS_SLEW_MAX_SEC         10              /* |偏差| ≤ 10 s 用 slewing；更大直接 step */
#define TS_SLEW_RATE_S_PER_S    2053UL          /* 488ppm → 每 2053 s 追平 1 s */
#define TS_SLEW_MAX_MS          (7UL*3600UL*1000UL) /* 单次 slewing 最长 7 h（保护） */

void        ts_init(void);                          /* 初始化（main 中、调度器启动前调用） */
void        ts_on_gnss_frame(uint32_t rtc_sec_before); /* parser 每收到一帧有效 RMC 后调用（传入解析前 RTC 秒） */
void        ts_poll(void);                          /* 1 Hz 周期调用：超时检测与状态迁移 */
void        ts_get_snapshot(ts_snapshot_t *snap);   /* NTP 服务取一致性快照（任务上下文） */
uint8_t     ts_slew_active(void);                   /* 是否正在渐进校准（此时 PPS 不做相位跳变） */
ts_state_t  ts_get_state(void);                     /* 轻量读取当前状态（LCD/日志） */
const char *ts_state_name(ts_state_t state);        /* 状态名（ASCII，便于串口日志） */

#endif
