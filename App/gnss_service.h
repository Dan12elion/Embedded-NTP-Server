/**
 ****************************************************************************************************
 * @file        gnss_service.h
 * @brief       GNSS 服务（App 层）：NMEA 校验、RMC 解析与 UTC 时间提取
 * @note        只处理协议与数据；串口接收见 Drivers/BSP/GNSS/gnss_port.c
 ****************************************************************************************************
 */

#ifndef _GNSS_SERVICE_H

#define _GNSS_SERVICE_H
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>

#define NTP_TIMESTAMP_DELTA  2208988800UL

#define GPS_BUFFER_LENGTH           200
#define UTC_TIME_LENGTH             12
#define LATITUDE_LENGTH             11
#define N_S_LENGTH                  2
#define LONGITUDE_LENGTH            12  
#define E_W_LENGTH                  2 
#define SPEED_OVER_GROUND_LENGTH    6
#define HEADING_LENGTH              7
#define UTC_DATA_LENGTH             12
#define MAGNETIC_VARIATION_LENGTH   12

typedef struct  
{
    char GPS_Buffer[GPS_BUFFER_LENGTH];
    char isGetData;
    char isParseData;
    char UTCTime[UTC_TIME_LENGTH];
    char latitude[LATITUDE_LENGTH];
    char N_S[N_S_LENGTH];
    char longitude[LONGITUDE_LENGTH];
    char E_W[E_W_LENGTH];
    char Speed_over_ground[SPEED_OVER_GROUND_LENGTH];
    char Heading[HEADING_LENGTH];
    char UTCData[UTC_DATA_LENGTH];
    char isUsefull;
} RMCdata;

typedef struct  
{
    uint8_t isGetGNSS;
    uint8_t isLeapYear;
    uint16_t year;
    uint8_t month;
    uint8_t day;
    uint8_t week;
    uint8_t AMorPM;
    uint8_t hour;
    uint8_t minute;
    uint8_t second;
    uint16_t microsecond;
    uint32_t timeStamp;
    uint32_t timeStamp_ref;
} time_struct;

/* g_time 由 RTC 1Hz 中断写 timeStamp、由任务写日期/时间字段，属于跨上下文共享数据：
 * - 本对象整体 volatile，保证编译器每次都从内存读取；
 * - 需要「秒 + 亚秒」一致性快照时，仍必须用 taskENTER_CRITICAL() 包住（见 time_service.c 的 ts_get_snapshot）。 */
extern volatile time_struct g_time;
extern volatile uint32_t g_gnss_unix_sec;      /* 最近一帧 GNSS Unix 秒(UTC) */
extern volatile uint8_t  g_timebase_from_gnss; /* 时基来源：1=GNSS 建立，0=RTC 驱动 */
extern RMCdata Save_Data;
extern uint8_t rcv_time_flag;
extern volatile int sec_plus_flg;              /* RTC 1Hz ISR 置 1，sec_plus 任务清 0 */

int isGNRMCValid(const char *message);
void clear_struct(void);
void parseGpsBuffer(void);
void printGpsBuffer(void);
bool is_leap_year(int year);
unsigned long compute_total_days(int year, int month, int day); 
unsigned long get_NTP_timestamp(int year, int month, int day, int hour, int minute, int second, int milliseconds);

#endif
