/**
 ****************************************************************************************************
 * @file        time_service.c
 * @brief       时间服务：GNSS 同步/守时状态机与 NTP 一致性快照（评审项 #11 阶段 A）
 * @note        1) 阶段 A：parser 常驻 + 状态机 + 快照；不做主动校时（阶段 B 实现 step + slew）
 *               2) 状态迁移只在任务上下文发生；快照在短临界区内读取
 *               3) NTP 语义：SYNCED=1/GPS；HOLDOVER 按守时时长升 stratum；未同步=16/LI3
 ****************************************************************************************************
 */

#include "time_service.h"
#include "./SYSTEM/sys/sys.h"
#include "FreeRTOS.h"
#include "task.h"
#include "gnss_service.h"
#include "./BSP/RTC/rtc.h"
#include "./BSP/GPIO/gpio.h"
#include "./SYSTEM/usart/usart.h"
#include <string.h>

/* ---------------- 内部状态 ---------------- */
static volatile ts_state_t s_state      = TS_BOOT;   /* 当前状态 */
static volatile uint8_t    s_ever_synced = 0;        /* 是否曾经锁定过 */
static volatile uint32_t   s_last_fix_ms = 0;        /* 最近一次有效 RMC 的时刻 */
static volatile uint32_t   s_last_sync_ms = 0;       /* 最近一次「锁定且数据新鲜」的时刻 */
static uint8_t             s_streak      = 0;        /* 连续有效帧计数 */
static int8_t              s_slew_dir   = 0;         /* slewing 方向：+1 加速 / -1 减速 / 0 关闭 */
static uint32_t            s_slew_start_ms = 0;      /* slewing 开始时刻 */
static int8_t              s_delta_sign = 0;         /* 偏差方向（防抖用） */
static uint8_t             s_delta_cnt  = 0;         /* 连续同向偏差帧数 */
static uint8_t             s_force_step = 0;         /* 方向翻转/超时后，下一次直接 step 收敛 */

/**
 * @brief       状态名（ASCII，便于串口日志/调试）
 * @param       state : 状态
 * @retval      状态名
 */
const char *ts_state_name(ts_state_t state)
{
    switch (state)
    {
        case TS_BOOT:      return "BOOT";
        case TS_WAIT_GNSS: return "WAIT_GNSS";
        case TS_SYNCING:   return "SYNCING";
        case TS_SYNCED:    return "SYNCED";
        case TS_HOLDOVER:  return "HOLDOVER";
        case TS_FAULT:     return "FAULT";
        default:           return "UNKNOWN";
    }
}

/**
 * @brief       PPS 是否锁定（复用 P2-6 的锁定监测）
 * @param       无
 * @retval      1=锁定，0=失锁
 */
static uint8_t ts_pps_ok(void)
{
    return pps_is_locked(TS_PPS_TIMEOUT_MS);
}

/**
 * @brief       切换状态并打印一次日志（只在变化时打印）
 * @param       next : 目标状态
 * @retval      无
 */
static void ts_set_state(ts_state_t next)
{
    ts_state_t old = s_state;

    if (next == old)
    {
        return;
    }

    s_state = next;
    log_printf("[TS] %s -> %s\r\n", ts_state_name(old), ts_state_name(next));
}

/**
 * @brief       RTC 1 Hz 回调：维护软件秒计数与秒任务标志
 * @note        由 rtc.c 在中断上下文回调（位置与 P2-10 原实现等价），业务留在时间服务侧
 * @param       无
 * @retval      无
 */
static void ts_rtc_1hz(void)
{
    g_time.timeStamp++;             /* 纯软件计秒：不做闰秒补偿，闰秒后与 UTC 差 1 s(P2-10) */

    if (sec_plus_flg == 0)
    {
        sec_plus_flg = 1;
    }
}

/**
 * @brief       初始化时间服务
 * @note        在 main() 中、调度器启动前调用
 * @param       无
 * @retval      无
 */
void ts_init(void)
{
    s_state        = TS_BOOT;
    s_ever_synced  = 0;
    s_last_fix_ms  = 0;
    s_last_sync_ms = 0;
    s_streak       = 0;
    s_slew_dir      = 0;
    s_slew_start_ms = 0;
    s_delta_sign    = 0;
    s_delta_cnt     = 0;
    s_force_step    = 0;
    g_timebase_from_gnss = 1;          /* 上电重新由 GNSS 建立时基 */
    rtc_set_1hz_callback(ts_rtc_1hz);  /* RTC 1 Hz 回调（阶段 2：BSP 不再直接操作 g_time） */
}

/**
 * @brief       停止 slewing 并恢复相位锁（RTC 平滑校准清零）
 * @param       why : 停止原因（日志用）
 * @retval      无
 */
static void ts_slew_stop(const char *why)
{
    if (s_slew_dir == 0)
    {
        return;
    }

    rtc_slew_set(0);
    s_slew_dir   = 0;
    s_delta_cnt  = 0;
    s_delta_sign = 0;
    log_printf("[TS] slew stop (%s)\r\n", why);
}

/**
 * @brief       step 校时：临界区内同时更新软件秒与 RTC 本地时间
 * @param       unix_sec : 目标 Unix 秒(UTC)
 * @retval      无
 */
static void ts_step_to(uint32_t unix_sec)
{
    taskENTER_CRITICAL();
    g_time.timeStamp     = unix_sec;
    g_time.timeStamp_ref = unix_sec;
    rtc_set_utc_unix(unix_sec);
    taskEXIT_CRITICAL();

    log_printf("[TS] step to unix=%lu\r\n", (unsigned long)unix_sec);
}

/**
 * @brief       偏差评估与校时决策（防抖 + 死区 + step/slew 分级）
 * @param       delta : GNSS 秒 − 本地 RTC 秒
 * @param       now   : 当前 HAL tick
 * @retval      无
 */
static void ts_maybe_correct(int32_t delta, uint32_t now)
{
    int8_t   sign = (delta > 0) ? 1 : -1;
    uint32_t mag;

    if (delta == 0)                       /* 死区：整秒已一致，亚秒由 PPS 相位锁处理 */
    {
        s_delta_cnt  = 0;
        s_delta_sign = 0;
        return;
    }

    if (sign == s_delta_sign)             /* 防抖：连续同向才动作 */
    {
        if (s_delta_cnt < 255U)
        {
            s_delta_cnt++;
        }
    }
    else
    {
        s_delta_sign = sign;
        s_delta_cnt  = 1U;
    }

    if (s_delta_cnt < TS_DEBOUNCE_FRAMES)
    {
        return;
    }

    mag = (delta < 0) ? (uint32_t)(-delta) : (uint32_t)delta;

    if (s_force_step != 0)                     /* 上一次 slewing 翻转/超时：直接 step 收敛 */
    {
        s_force_step = 0;
        ts_step_to(g_gnss_unix_sec);
        return;
    }
    if (mag <= (uint32_t)TS_SLEW_MAX_SEC)
    {
        /* 小偏差：±488ppm 平滑追平，NTP 客户端看不到阶跃 */
        s_slew_dir      = sign;      /* 先置位，PPS ISR 立即让出相位跳变 */
        rtc_slew_set(sign);
        s_slew_start_ms = now;
        s_delta_cnt     = 0;
        s_delta_sign    = 0;
        log_printf("[TS] slew start dir=%d delta=%lds eta=%lus\r\n",
                   (int)sign, (long)delta,
                   (unsigned long)(mag * TS_SLEW_RATE_S_PER_S));
    }
    else
    {
        /* 大偏差：直接 step（临界区内同时写 g_time 与 RTC） */
        s_delta_cnt  = 0;
        s_delta_sign = 0;
        ts_step_to(g_gnss_unix_sec);
    }
}

/**
 * @brief       喂入一帧有效 RMC（parser_task 在 parseGpsBuffer() 之后调用）
 * @note        帧的 UTC 时间已由 parseGpsBuffer() 写入 g_time
 * @param       无
 * @retval      无
 */
void ts_on_gnss_frame(uint32_t rtc_sec_before)
{
    uint32_t now        = HAL_GetTick();
    int32_t  delta      = (int32_t)(g_gnss_unix_sec - rtc_sec_before);  /* GNSS 秒 − 本地 RTC 秒 */
    uint8_t  was_synced = s_ever_synced;

    s_last_fix_ms = now;
    s_streak++;

    /* 1) slewing 期间：用「GNSS 秒 − RTC 秒」判断追平 / 方向翻转 / 超时 */
    if (s_slew_dir != 0)
    {
        uint8_t reversed = (uint8_t)(((delta > 0) ? 1U : 0U) != ((s_slew_dir > 0) ? 1U : 0U));

        if (delta == 0)
        {
            ts_slew_stop("tracked");
        }
        else if ((reversed != 0) || ((now - s_slew_start_ms) > TS_SLEW_MAX_MS))
        {
            s_force_step = 1;              /* 收敛保护：下一次直接用 step，避免来回 slew */
            ts_slew_stop("reversed");
        }
    }

    /* 2) 状态迁移 */
    if ((s_streak >= TS_SYNC_STREAK) && (ts_pps_ok() != 0))
    {
        if (s_ever_synced == 0)
        {
            g_timebase_from_gnss = 0;          /* 首次锁定：此后时基由 RTC 1Hz 维持 */
        }
        s_ever_synced  = 1;
        s_last_sync_ms = now;
        ts_set_state(TS_SYNCED);
    }
    else if (s_state == TS_SYNCED)
    {
        s_streak = 0;
        ts_slew_stop("pps lost");
        ts_set_state(TS_HOLDOVER);
    }
    else if ((s_state == TS_BOOT) || (s_state == TS_WAIT_GNSS) ||
             (s_state == TS_FAULT) || (s_state == TS_HOLDOVER))
    {
        /* 收到有效帧但 PPS 未锁定：进入 SYNCING（数据在流动、等待锁定） */
        ts_set_state(TS_SYNCING);
    }

    /* 3) 校时：仅曾锁定过、PPS 锁定、处于 SYNCED 且未在 slewing 时进行（首帧建时基阶段不校） */
    if ((was_synced != 0) && (s_slew_dir == 0) &&
        (s_state == TS_SYNCED) && (ts_pps_ok() != 0))
    {
        ts_maybe_correct(delta, now);
    }
}

/**
 * @brief       1 Hz 周期处理：超时检测与状态迁移
 * @note        在 sec_plus_todo_task 中每秒调用一次
 * @param       无
 * @retval      无
 */
void ts_poll(void)
{
    uint32_t now     = HAL_GetTick();
    uint32_t fix_age = now - s_last_fix_ms;
    uint8_t  pps_ok  = ts_pps_ok();

    switch (s_state)
    {
        case TS_SYNCED:
            if ((pps_ok == 0) || (fix_age > TS_RMC_TIMEOUT_MS))
            {
                s_streak = 0;
                ts_slew_stop("holdover");
                ts_set_state(TS_HOLDOVER);
            }
            break;

        case TS_SYNCING:
            if (fix_age > TS_RMC_TIMEOUT_MS)
            {
                ts_slew_stop("timeout");
                ts_set_state((s_ever_synced != 0) ? TS_HOLDOVER : TS_WAIT_GNSS);
            }
            break;

        case TS_HOLDOVER:
            /* 恢复由 ts_on_gnss_frame() 负责；这里只记录日志在内部完成 */
            break;

        default:
            break;
    }
}

/**
 * @brief       取一致性快照：秒/亚秒/状态同批读出（解决 Q4）
 * @param       snap : 输出快照
 * @retval      无
 */
void ts_get_snapshot(ts_snapshot_t *snap)
{
    uint32_t   ssr_a, ssr_b, sec, ref_sec;
    ts_state_t st;

    if (snap == NULL)
    {
        return;
    }

    taskENTER_CRITICAL();
    st = s_state;
    sec = g_time.timeStamp;
    rtc_get_subsec(&ssr_a);
    rtc_get_subsec(&ssr_b);            /* 双读：检测临界区内硬件跨秒（SSR 1023→0 回绕） */
    ref_sec = g_time.timeStamp_ref;
    if (ssr_b > ssr_a)
    {
        sec += 1U;                     /* 硬件已跨秒，而 1Hz 中断被临界区屏蔽、软件秒尚未更新 */
    }
    taskEXIT_CRITICAL();

    snap->sec     = sec + TS_NTP_DELTA;
    snap->ref_sec = ref_sec + TS_NTP_DELTA;
    snap->frac    = (ssr_b <= TS_RTC_SYNC_PREDIV)
                    ? ((uint32_t)(TS_RTC_SYNC_PREDIV - ssr_b) << TS_NTP_FRAC_SHIFT)
                    : 0U;

    /* 按状态给出 NTP 语义（决策 A：HOLDOVER 60 min 后仍继续服务） */
    switch (st)
    {
        case TS_SYNCED:
            snap->stratum    = 1U;
            snap->li         = 0U;
            snap->disp_ms    = TS_DISP_SYNCED_MS + ((s_slew_dir != 0) ? TS_DISP_SLEW_MS : 0U);
            snap->holdover_s = 0U;
            memcpy(snap->refid, "GPS ", 4);
            break;

        case TS_SYNCING:
            snap->stratum    = 2U;
            snap->li         = 0U;
            snap->disp_ms    = TS_DISP_HOLDOVER_MS;
            snap->holdover_s = 0U;
            memcpy(snap->refid, "RTC ", 4);
            break;

        case TS_HOLDOVER:
        {
            uint32_t hold = (HAL_GetTick() - s_last_sync_ms) / 1000U;

            snap->holdover_s = hold;
            snap->stratum    = (hold < 300U) ? 2U : ((hold < 3600U) ? 3U : 4U);
            snap->li         = 0U;
            /* LSE 约 20 ppm ≈ 0.02 ms/s，用 hold/50 做整数近似 */
            snap->disp_ms    = TS_DISP_HOLDOVER_MS + (hold / 50U);
            memcpy(snap->refid, "RTC ", 4);
            break;
        }

        case TS_BOOT:
        case TS_WAIT_GNSS:
        case TS_FAULT:
        default:
            snap->stratum    = 16U;
            snap->li         = 3U;
            snap->disp_ms    = TS_DISP_FAULT_MS;
            snap->holdover_s = 0U;
            memcpy(snap->refid, "INIT", 4);
            break;
    }
}

/**
 * @brief       读取当前状态（LCD/日志用，轻量）
 * @param       无
 * @retval      当前状态
 */
ts_state_t ts_get_state(void)
{
    return s_state;
}

/**
 * @brief       是否正在 slewing（此时 PPS 中断不做相位跳变）
 * @param       无
 * @retval      1=正在渐进校准
 */
uint8_t ts_slew_active(void)
{
    return (uint8_t)(s_slew_dir != 0);
}
