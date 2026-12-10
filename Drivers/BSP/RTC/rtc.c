


#include "main.h"


#include "./BSP/LED/led.h"
#include "./SYSTEM/usart/usart.h"
#include "./SYSTEM/delay/delay.h"
#include "./BSP/LCD/lcd.h"

#include "rtc.h"
#include "app_config.h"

RTC_HandleTypeDef g_rtc_handle;  /* RTC句柄 */
volatile uint8_t g_rtc_time_valid = 0;      /* RTC 是否已按 GNSS 授时配置完成 */

/* 1 Hz(秒) 回调：由时间服务注册，避免 BSP 反向依赖上层业务（评审 §3.2 / 阶段 2） */
static void (*s_1hz_callback)(void) = 0;

void rtc_set_1hz_callback(void (*cb)(void))
{
    s_1hz_callback = cb;
}

/**
 * @brief       RTC写入后备区域SRAM
 * @param       bkrx : 后备区寄存器编号,范围:0~31
 *                     对应 RTC_BKP_DR0~RTC_BKP_DR31
 * @param       data : 要写入的数据,32位长度
 * @retval      无
 */
void rtc_write_bkr(uint32_t bkrx, uint32_t data)
{
    HAL_PWR_EnableBkUpAccess();     /* 取消备份区写保护 */
    HAL_RTCEx_BKUPWrite(&g_rtc_handle, bkrx, data);
}

/**
 * @brief       RTC读取后备区域SRAM
 * @param       bkrx : 后备区寄存器编号,范围:0~31
 * @retval      读取到的值
 */
uint32_t rtc_read_bkr(uint32_t bkrx)
{
    uint32_t temp = 0;
    temp = HAL_RTCEx_BKUPRead(&g_rtc_handle, bkrx);
    return temp; /* 返回读取到的值 */
}

/**
 * @brief       RTC时间设置
 * @param       hour,min,sec: 小时,分钟,秒钟
 * @param       ampm        : AM/PM, 0=AM/24H; 1=PM/12H
 * @retval      0,成功
 *              其他,异常状态
 */
HAL_StatusTypeDef rtc_set_time(uint8_t hour, uint8_t min, uint8_t sec, uint8_t ampm)
{
    RTC_TimeTypeDef rtc_time_handle;

    rtc_time_handle.Hours = hour;
    rtc_time_handle.Minutes = min;
    rtc_time_handle.Seconds = sec;
    rtc_time_handle.TimeFormat = ampm;
    rtc_time_handle.DayLightSaving = RTC_DAYLIGHTSAVING_NONE;
    rtc_time_handle.StoreOperation = RTC_STOREOPERATION_RESET;
    return HAL_RTC_SetTime(&g_rtc_handle, &rtc_time_handle, RTC_FORMAT_BIN);
}

/**
 * @brief       RTC日期设置
 * @param       year,month,date : 年(0~99),月(1~12),日(0~31)
 * @param       week            : 星期(1~7,0,非法!)
 * @retval      0,成功
 *              其他,异常状态
 */
HAL_StatusTypeDef rtc_set_date(uint8_t year, uint8_t month, uint8_t date, uint8_t week)
{
    RTC_DateTypeDef rtc_date_handle;

    rtc_date_handle.Date = date;
    rtc_date_handle.Month = month;
    rtc_date_handle.WeekDay = week;
    rtc_date_handle.Year = year;
    return HAL_RTC_SetDate(&g_rtc_handle, &rtc_date_handle, RTC_FORMAT_BIN);
}

/**
 * @brief       获取RTC时间
 * @param       *hour,*min,*sec : 小时,分钟,秒钟
 * @param       *ampm           : AM/PM,0=AM/24H,1=PM/12H.
 * @retval      无
 */
void rtc_get_time(uint8_t *hour, uint8_t *min, uint8_t *sec, uint8_t *ampm)
{
    
    RTC_TimeTypeDef rtc_time_handle;

    HAL_RTC_GetTime(&g_rtc_handle, &rtc_time_handle, RTC_FORMAT_BIN);

    *hour = rtc_time_handle.Hours;
    *min = rtc_time_handle.Minutes;
    *sec = rtc_time_handle.Seconds;
    *ampm = rtc_time_handle.TimeFormat;
}

/**
 * @brief       获取RTC时间
 * @param       *subsec : 毫秒
 * @retval      无
 */
void rtc_get_subsec(uint32_t *subsectik)
{
    
    RTC_TimeTypeDef rtc_time_handle;

    HAL_RTC_GetTime(&g_rtc_handle, &rtc_time_handle, RTC_FORMAT_BIN);

    *subsectik = rtc_time_handle.SubSeconds;
}

/**
 * @brief       获取RTC日期
 * @param       *year,*mon,*date: 年,月,日
 * @param       *week           : 星期
 * @retval      无
 */
void rtc_get_date(uint8_t *year, uint8_t *month, uint8_t *date, uint8_t *week)
{
    RTC_DateTypeDef rtc_date_handle;

    HAL_RTC_GetDate(&g_rtc_handle, &rtc_date_handle, RTC_FORMAT_BIN);

    *year = rtc_date_handle.Year;
    *month = rtc_date_handle.Month;
    *date = rtc_date_handle.Date;
    *week = rtc_date_handle.WeekDay;
}

/* 月修正数据表 */
uint8_t const table_week[12] = {0, 3, 3, 6, 1, 4, 6, 2, 5, 0, 3, 5};

/**
 * @breif       获得现在是星期几, 输入公历日期得到星期(只允许1901-2099年)
 * @param       year,month,day : 公历年月日
 * @retval      星期号(1~7,代表周1~周日)
 */
uint8_t rtc_get_week(uint16_t year, uint8_t month, uint8_t day)
{
    uint16_t temp;
    uint8_t yearH, yearL;

    yearH = year / 100;
    yearL = year % 100;

    /*  如果为21世纪,年份数加100 */
    if (yearH > 19)
    {
        yearL += 100;
    }

    /*  所过闰年数只算1900年之后的 */
    temp = yearL + yearL / 4;
    temp = temp % 7;
    temp = temp + day + table_week[month - 1];

    if (yearL % 4 == 0 && month < 3)
    {
        temp--;
    }

    temp %= 7;

    if (temp == 0)
    {
        temp = 7;
    }

    return temp;
}

/**
 * @brief       判断闰年
 * @param       year : 完整公历年(如 2024)
 * @retval      1,闰年; 0,平年
 */
static uint8_t rtc_is_leap_year(uint16_t year)
{
    return ((((year % 4) == 0) && ((year % 100) != 0)) || ((year % 400) == 0)) ? 1 : 0;
}

/**
 * @brief       获取某月的天数
 * @param       year : 完整公历年(如 2024)
 * @param       month: 月份(1~12)
 * @retval      该月天数
 */
static uint8_t rtc_days_in_month(uint16_t year, uint8_t month)
{
    static const uint8_t days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};

    if ((month < 1) || (month > 12))
    {
        return 31;
    }
    if ((month == 2) && rtc_is_leap_year(year))
    {
        return 29;
    }
    return days[month - 1];
}

/**
 * @brief       UTC 时间换算为东八区本地时间(含跨日/跨月/跨年进位)
 * @note        year 为 2 位年份(0~99)，与 rtc_set_date 的约定一致；
 *              跨日时星期顺延一天(1~7,1=周一)
 * @param       *year,*month,*day,*hour : 输入 UTC 时间，输出本地时间
 * @param       *week                   : 输入 UTC 当天星期，输出当地星期(可为 NULL)
 * @retval      无
 */
void rtc_utc_to_local8(uint16_t *year, uint8_t *month, uint8_t *day,
                       uint8_t *hour, uint8_t *week)
{
    uint16_t full_year;

    if ((year == NULL) || (month == NULL) || (day == NULL) || (hour == NULL))
    {
        return;
    }

    *hour += APP_TZ_OFFSET_HOURS;                                         /* 东八区: UTC+8 */
    if (*hour < 24)
    {
        return;                                         /* 未跨日, 日期不变 */
    }

    *hour -= 24;                                        /* 跨日 */
    if (week != NULL)
    {
        *week = (*week >= 7) ? 1 : (uint8_t)(*week + 1);
    }

    (*day)++;
    full_year = (uint16_t)(2000 + *year);
    if (*day > rtc_days_in_month(full_year, *month))    /* 跨月 */
    {
        *day = 1;
        (*month)++;
        if (*month > 12)                                /* 跨年 */
        {
            *month = 1;
            *year = (uint16_t)((*year + 1) % 100);
        }
    }
}

/**
 * @brief       RTC初始化
 *   @note
 *              默认尝试使用LSE,当LSE启动失败后,切换为LSI.
 *              通过BKP寄存器0的值,可以判断RTC使用的是LSE/LSI:
 *              当BKP0==0x5050时,使用的是LSE
 *              当BKP0==0x5051时,
 *              注意:切换LSI/LSE将导致时间/日期丢失,切换后需重新设置.
 *
 * @param       无
 * @retval      0,成功
 *              1,进入初始化模式失败
 */
uint8_t rtc_init(void)
{
//    uint16_t bkpflag = 0;
    
    __HAL_RCC_RTC_ENABLE();     /* RTC使能 */
    HAL_PWR_EnableBkUpAccess(); /* 取消备份区域写保护 */
    __HAL_RCC_PWR_CLK_ENABLE(); /* 使能电源时钟PWR */
    
    g_rtc_handle.Instance 			 = RTC;
    g_rtc_handle.Init.HourFormat     = RTC_HOURFORMAT_24;   		/* RTC设置为24小时格式 */
    g_rtc_handle.Init.AsynchPrediv   = 0x1F;              			/* RTC异步分频系数(1~0x7F) */
    g_rtc_handle.Init.SynchPrediv 	 = 0x3FF;               		/* RTC同步分频系数(0~0x7FFF) */
    g_rtc_handle.Init.OutPut 		 = RTC_OUTPUT_WAKEUP;
    g_rtc_handle.Init.OutPutPolarity = RTC_OUTPUT_POLARITY_HIGH;
    g_rtc_handle.Init.OutPutType 	 = RTC_OUTPUT_TYPE_OPENDRAIN;

    /* 检查是不是第一次配置时钟 */
//    bkpflag = rtc_read_bkr(0);                /* 读取BKP0的值 */

    if (HAL_RTC_Init(&g_rtc_handle) != HAL_OK)
    {
        return 1;
    }

    /* 时间写入由调用方（时间服务）通过 rtc_set_utc_unix() 完成：
     * 本函数只负责 RTC 硬件初始化，不再引用 gnss.h 的 Save_Data/g_time（阶段 2 解耦）。
     * 首次授时：parser_task 在 rtc_init() 后调用 rtc_set_utc_unix(g_gnss_unix_sec)。 */
    return 0;
}

/**
 * @brief       RTC底层驱动, 时钟配置
 * @param       hrtc : RTC句柄
 * @note        此函数会被HAL_RTC_Init()调用
 * @retval      无
 */
void HAL_RTC_MspInit(RTC_HandleTypeDef* hrtc)
{
    uint16_t retry = 200;

    RCC_OscInitTypeDef rcc_osc_init_handle;
    RCC_PeriphCLKInitTypeDef rcc_periphclk_init_handle;

    __HAL_RCC_RTC_ENABLE();     /* RTC使能 */
    HAL_PWR_EnableBkUpAccess(); /* 取消备份区域写保护 */
    __HAL_RCC_PWR_CLK_ENABLE(); /* 使能电源时钟PWR */
    __HAL_RCC_RTC_ENABLE();     /* RTC使能 */

    /* 使用寄存器的方式去检测LSE是否可以正常工作 */
    RCC->BDCR |= 1 << 0;        /* 尝试开启LSE */

    while (retry && ((RCC->BDCR & 0x02) == 0))  /* 等待LSE准备好 */
    {
        retry--;
        delay_ms(5);
    }
    
    if (retry == 0)     /* LSE起振失败 使用LSI */
    {
        rcc_osc_init_handle.OscillatorType = RCC_OSCILLATORTYPE_LSI;  /* 选择要配置的振荡器 */
        rcc_osc_init_handle.LSIState = RCC_LSI_ON;                    /* LSI状态：开启 */
        rcc_osc_init_handle.PLL.PLLState = RCC_PLL_NONE;              /* PLL无配置 */
        HAL_RCC_OscConfig(&rcc_osc_init_handle);                      /* 配置设置的rcc_oscinitstruct */

        rcc_periphclk_init_handle.PeriphClockSelection = RCC_PERIPHCLK_RTC; /* 选择要配置外设 RTC */
        rcc_periphclk_init_handle.RTCClockSelection = RCC_RTCCLKSOURCE_LSI; /* RTC时钟源选择LSI */
        HAL_RCCEx_PeriphCLKConfig(&rcc_periphclk_init_handle);              /* 配置设置的rcc_periphclkinitstruct */
        rtc_write_bkr(0, 0x5051);
    }
    else
    {
        rcc_osc_init_handle.OscillatorType = RCC_OSCILLATORTYPE_LSE;        /* 选择要配置的振荡器 */
        rcc_osc_init_handle.PLL.PLLState = RCC_PLL_NONE;                    /* PLL不配置 */
        rcc_osc_init_handle.LSEState = RCC_LSE_ON;                          /* LSE状态:开启 */
        HAL_RCC_OscConfig(&rcc_osc_init_handle);                            /* 配置设置的rcc_oscinitstruct */

        rcc_periphclk_init_handle.PeriphClockSelection = RCC_PERIPHCLK_RTC; /* 选择要配置外设RTC */
        rcc_periphclk_init_handle.RTCClockSelection = RCC_RTCCLKSOURCE_LSE; /* RTC时钟源选择LSE */
        HAL_RCCEx_PeriphCLKConfig(&rcc_periphclk_init_handle);              /* 配置设置的rcc_periphclkinitstruct */
        rtc_write_bkr(0, 0x5050);
    }
}

/**
 * @breif       设置闹钟时间(按星期闹铃,24小时制)
 * @param       week        : 星期几(1~7) 
 * @param       hour,min,sec: 小时,分钟,秒钟
 * @retval      无
 */
void rtc_set_alarma(uint8_t week, uint8_t hour, uint8_t min, uint8_t sec)
{
    RTC_AlarmTypeDef rtc_alarm_handle;
    
    rtc_alarm_handle.AlarmTime.Hours = hour;                                /* 小时 */
    rtc_alarm_handle.AlarmTime.Minutes = min;                               /* 分钟 */
    rtc_alarm_handle.AlarmTime.Seconds = sec;                               /* 秒 */
    rtc_alarm_handle.AlarmTime.SubSeconds = 0;
    rtc_alarm_handle.AlarmTime.TimeFormat = RTC_HOURFORMAT12_AM;
    
    rtc_alarm_handle.AlarmMask = RTC_ALARMMASK_NONE;                        /* 精确匹配星期, 时分秒 */
    rtc_alarm_handle.AlarmSubSecondMask = RTC_ALARMSUBSECONDMASK_NONE;
    rtc_alarm_handle.AlarmDateWeekDaySel = RTC_ALARMDATEWEEKDAYSEL_WEEKDAY; /* 按星期 */
    rtc_alarm_handle.AlarmDateWeekDay = week;                               /* 星期 */
    rtc_alarm_handle.Alarm = RTC_ALARM_A;                                   /* 闹钟A */
    HAL_RTC_SetAlarm_IT(&g_rtc_handle, &rtc_alarm_handle, RTC_FORMAT_BIN);
    
    HAL_NVIC_SetPriority(RTC_Alarm_IRQn, 1, 2);   /* 抢占优先级1,子优先级2 */
    HAL_NVIC_EnableIRQ(RTC_Alarm_IRQn);
}

/**
 * @breif       周期性唤醒定时器设置
 * @param       wksel
 *   @arg       RTC_WAKEUPCLOCK_RTCCLK_DIV16        ((uint32_t)0x00000000)
 *   @arg       RTC_WAKEUPCLOCK_RTCCLK_DIV8         ((uint32_t)0x00000001)
 *   @arg       RTC_WAKEUPCLOCK_RTCCLK_DIV4         ((uint32_t)0x00000002)
 *   @arg       RTC_WAKEUPCLOCK_RTCCLK_DIV2         ((uint32_t)0x00000003)
 *   @arg       RTC_WAKEUPCLOCK_CK_SPRE_16BITS      ((uint32_t)0x00000004)
 *   @arg       RTC_WAKEUPCLOCK_CK_SPRE_17BITS      ((uint32_t)0x00000006)
 * @note        000,RTC/16;001,RTC/8;010,RTC/4;011,RTC/2;
 * @note        注意:RTC就是RTC的时钟频率,即RTCCLK!
 * @param       cnt: 自动重装载值.减到0,产生中断.
 * @retval      无
 */
void rtc_set_wakeup(uint8_t wksel, uint16_t cnt)
{ 
    __HAL_RTC_WAKEUPTIMER_CLEAR_FLAG(&g_rtc_handle, RTC_FLAG_WUTF);  /* 清除RTC WAKE UP的标志 */

    HAL_RTCEx_SetWakeUpTimer_IT(&g_rtc_handle, cnt, wksel);          /* 设置重装载值和时钟 */

    HAL_NVIC_SetPriority(RTC_WKUP_IRQn, 2, 2);                       /* 抢占优先级2, 子优先级2 */
    HAL_NVIC_EnableIRQ(RTC_WKUP_IRQn);
}

/**
 * @breif       RTC闹钟中断服务函数
 * @param       无
 * @retval      无
 */
void RTC_Alarm_IRQHandler(void)
{
    HAL_RTC_AlarmIRQHandler(&g_rtc_handle);
}

/**
 * @breif       RTC闹钟A中断处理回调函数
 * @param       hrtc : RTC句柄
 * @retval      无
 */
void HAL_RTC_AlarmAEventCallback(RTC_HandleTypeDef *hrtc)
{
    /* 不在中断里 printf（P2-8）：闹钟功能未使用，保留空回调 */
}

/**
 * @breif       RTC WAKE UP中断服务函数
 * @param       无
 * @retval      无
 */
void RTC_WKUP_IRQHandler(void)
{
    HAL_RTCEx_WakeUpTimerIRQHandler(&g_rtc_handle); 
}

/**
 * @breif       RTC WAKE UP中断处理处理回调函数
 * @param       hrtc : RTC句柄
 * @retval      无
 */
void HAL_RTCEx_WakeUpTimerEventCallback(RTC_HandleTypeDef *hrtc)
{
    (void)hrtc;                          /* 未使用 */

    /* 中断内不做业务：1 Hz 事件转交时间服务注册的回调（P2-8 / 阶段 2 解耦） */
    if (s_1hz_callback != 0)
    {
        s_1hz_callback();
    }
}

/* ======================= #11 阶段 B：周期重同步支持 ======================= */
/**
 * @brief       把 Unix 秒(UTC) 换算成本地时间并写入 RTC（step 校时）
 * @note        RTC 保存 UTC+8 本地时间；日期换算用 civil_from_days 算法
 * @param       unix_sec : Unix 秒(UTC)
 * @retval      无
 */
void rtc_set_utc_unix(uint32_t unix_sec)
{
    int32_t  z, era, y;
    uint32_t days, sod, doe, yoe, doy, mp, d, m;
    uint8_t  hour, min, sec, month, day, week;
    uint16_t year;

    days = unix_sec / 86400U;
    sod  = unix_sec % 86400U;

    z   = (int32_t)days + 719468;                  /* 0000-03-01 起天数（Howard Hinnant 算法） */
    era = (z >= 0 ? z : z - 146096) / 146097;
    doe = (uint32_t)(z - era * 146097);
    yoe = (doe - doe / 1460U + doe / 36524U - doe / 146096U) / 365U;
    y   = (int32_t)yoe + era * 400;
    doy = doe - (365U * yoe + yoe / 4U - yoe / 100U);
    mp  = (5U * doy + 2U) / 153U;
    d   = doy - (153U * mp + 2U) / 5U + 1U;
    m   = mp + (mp < 10U ? 3U : (uint32_t)-9);
    if (m <= 2U)
    {
        y++;
    }

    hour  = (uint8_t)(sod / 3600U);
    min   = (uint8_t)((sod % 3600U) / 60U);
    sec   = (uint8_t)(sod % 60U);
    year  = (uint16_t)(y - 2000);
    month = (uint8_t)m;
    day   = (uint8_t)d;
    week  = rtc_get_week((uint16_t)y, month, day);

    rtc_utc_to_local8(&year, &month, &day, &hour, &week);

    rtc_set_time(hour, min, sec, RTC_HOURFORMAT12_AM);
    rtc_set_date((uint8_t)year, month, day, week);

    g_rtc_time_valid = 1;                      /* 时间已有效（lcd_ui 时间卡据此显示） */
}

/**
 * @brief       设置 RTC 平滑校准（slew）：±488ppm 慢速追平，避免时间阶跃
 * @note        32 s 校准周期；dir=+1 加速、-1 减速、0 关闭
 * @param       dir : 方向
 * @retval      无
 */
void rtc_slew_set(int8_t dir)
{
    if (dir > 0)
    {
        HAL_RTCEx_SetSmoothCalib(&g_rtc_handle, RTC_SMOOTHCALIB_PERIOD_32SEC,
                                 RTC_SMOOTHCALIB_PLUSPULSES_SET, 0U);
    }
    else if (dir < 0)
    {
        HAL_RTCEx_SetSmoothCalib(&g_rtc_handle, RTC_SMOOTHCALIB_PERIOD_32SEC,
                                 RTC_SMOOTHCALIB_PLUSPULSES_RESET, 511U);
    }
    else
    {
        HAL_RTCEx_SetSmoothCalib(&g_rtc_handle, RTC_SMOOTHCALIB_PERIOD_32SEC,
                                 RTC_SMOOTHCALIB_PLUSPULSES_RESET, 0U);
    }
}
