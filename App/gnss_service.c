#include "./SYSTEM/usart/usart.h"
#include "gnss_service.h"

#include "stdio.h"
#include "string.h"
#include "stdint.h"
#include "stdbool.h"

char timestamp[21];
int UTC_time;
RMCdata Save_Data;
volatile time_struct g_time;  /* 跨上下文共享：RTC 1Hz ISR 递增 timeStamp，任务写日期字段（见 gnss_service.h） */
volatile uint32_t g_gnss_unix_sec = 0;        /* 最近一帧解析出的 GNSS Unix 秒(UTC)，#11 阶段 B */
volatile uint8_t  g_timebase_from_gnss = 1;   /* 1=首帧前用 GNSS 建立时基；锁定后时基由 RTC 1Hz 驱动 */
uint8_t rcv_time_flag;
volatile int sec_plus_flg = 0;      /* RTC 1Hz ISR 置位，sec_plus 任务清除 */

static int hex_char_to_int(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return -1;
}


static int parse_hex_checksum(const char *hex_str)
{
    int high = hex_char_to_int(hex_str[0]);
    int low = hex_char_to_int(hex_str[1]);
    
    if (high < 0 || low < 0)
        return -1;
    
    return (high << 4) | low;
}

/* 诊断开关：室内无卫星定位时，允许接受状态 V（时间字段仍有效）的 RMC，
 * 仅用于验证 解析 -> RTC -> 状态机 -> NTP 链路；验证后必须改回 0！ */
#define GNSS_ACCEPT_NOFIX_TEST   0

int isGNRMCValid(const char *message)
{
    if (message == NULL || message[0] != '$')
        return 0;

    if (strncmp(message, "$GNRMC", 6) != 0)
        return 0;

    const char *first = strchr(message, ',');           /* 1st comma: before the UTC time field */
    if (first == NULL || first[1] == ',' || first[1] == '\0')
        return 0;

    const char *second = strchr(first + 1, ',');        /* 2nd comma: before status A, i.e. $GNRMC,hhmmss.ss,A,... */
    if (second == NULL || second[2] != ',')
        return 0;

#if (GNSS_ACCEPT_NOFIX_TEST != 0)
    if ((second[1] != 'A') && (second[1] != 'V'))
        return 0;
    if (second[1] == 'V')
    {
        static uint8_t s_nofix_logged = 0;
        if (s_nofix_logged == 0U)
        {
            s_nofix_logged = 1U;
            log_printf("[DIAG] RMC status=V accepted (test mode)\r\n");
        }
    }
#else
    if (second[1] != 'A')
        return 0;
#endif

    const char *starPos = strchr(message, '*');
    if (starPos == NULL || starPos[1] == '\0' || starPos[2] == '\0')
        return 0;

    unsigned char calcChecksum = 0;
    const char *p = message + 1;
    while (p < starPos)
    {
        calcChecksum ^= *p++;
    }

    int recvChecksum = parse_hex_checksum(&starPos[1]);
    if (recvChecksum < 0 || calcChecksum != (unsigned char)recvChecksum)
        return 0;

    return 1;
}

void clear_struct(void)
{
    Save_Data.isGetData = false;
    Save_Data.isParseData = false;
    Save_Data.isUsefull = false;
    memset(Save_Data.GPS_Buffer, 0, GPS_BUFFER_LENGTH);
    memset(Save_Data.UTCTime, 0, UTC_TIME_LENGTH);
    memset(Save_Data.latitude, 0, LATITUDE_LENGTH);
    memset(Save_Data.N_S, 0, N_S_LENGTH);
    memset(Save_Data.longitude, 0, LONGITUDE_LENGTH);
    memset(Save_Data.E_W, 0, E_W_LENGTH);
    memset(Save_Data.Speed_over_ground, 0, SPEED_OVER_GROUND_LENGTH);
    memset(Save_Data.Heading, 0, HEADING_LENGTH);
    memset(Save_Data.UTCData, 0, UTC_DATA_LENGTH);
}

static int char_to_int(const char *str, int length)
{
    if (str == NULL || length <= 0)
        return 0;
    
    int result = 0;
    for (int i = 0; i < length && str[i] >= '0' && str[i] <= '9'; i++)
    {
        result = result * 10 + (str[i] - '0');
    }
    return result;
}

void parseGpsBuffer(void)
{
    if (!Save_Data.isGetData)
        return;

    char *fields[15] = {0};
    char *p = Save_Data.GPS_Buffer;
    int field_count = 0;
    
    while (*p && field_count < 15)
    {
        if (*p == ',')
        {
            *p = '\0';
            fields[field_count++] = p + 1;
        }
        p++;
    }
    
    if (field_count < 10)
    {
        rcv_time_flag = 0;
        return;
    }
    
    if (strlen(fields[0]) < 6 || strlen(fields[8]) < 6)     /* time/date field must be complete, else later math overruns */
    {
        rcv_time_flag = 0;
        return;
    }

    memcpy(Save_Data.UTCTime, fields[0], strlen(fields[0]) < UTC_TIME_LENGTH - 1 ? strlen(fields[0]) : UTC_TIME_LENGTH - 1);
    memcpy(Save_Data.UTCData, fields[8], strlen(fields[8]) < UTC_DATA_LENGTH - 1 ? strlen(fields[8]) : UTC_DATA_LENGTH - 1);
    
    int y = char_to_int(&Save_Data.UTCData[4], 2);
    int mo = char_to_int(&Save_Data.UTCData[2], 2);
    int d = char_to_int(&Save_Data.UTCData[0], 2);
    int h = char_to_int(&Save_Data.UTCTime[0], 2);
    int mi = char_to_int(&Save_Data.UTCTime[2], 2);
    int s = char_to_int(&Save_Data.UTCTime[4], 2);
    int ss = char_to_int(&Save_Data.UTCTime[7], 3);
    
    g_time.year = y;
    g_time.month = mo;
    g_time.day = d;
    g_time.hour = h;
    g_time.minute = mi;
    g_time.second = s;
    g_time.microsecond = ss;
    g_time.isLeapYear = is_leap_year(y);
    
    UTC_time = get_NTP_timestamp(y, mo, d, h, mi, s, ss);
    g_gnss_unix_sec = UTC_time - NTP_TIMESTAMP_DELTA;      /* 本帧 GNSS Unix 秒，供时基/重同步使用 */
    if (g_timebase_from_gnss != 0)                          /* 首次锁定前：直接用 GNSS 建立时基 */
    {
        g_time.timeStamp = g_gnss_unix_sec;
        g_time.timeStamp_ref = g_gnss_unix_sec;
    }
    
    sprintf(timestamp, "%u", g_time.timeStamp);
    Save_Data.isParseData = true;
}

void printGpsBuffer(void)
{
    if (!Save_Data.isParseData)
        return;
    
    if (Save_Data.isUsefull)
    {
        log_printf("UTCTime = %s\r\n", Save_Data.UTCTime);
        log_printf("UTCdata = %s\r\n", Save_Data.UTCData);
        log_printf("ntp_timestamp = %s\r\n", timestamp);
    }
    else
    {
        log_printf("GPS DATA is not usefull!\r\n");
    }
}

bool is_leap_year(int year)
{
    if (year % 4 != 0)
        return false;
    if (year % 100 != 0)
        return true;
    return (year % 400 == 0);
}

unsigned long compute_total_days(int year, int month, int day)
{
    static const int month_days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    unsigned long days = 0;
    
    for (int y = 1900; y < year; ++y)
    {
        days += is_leap_year(y) ? 366 : 365;
    }
    
    for (int m = 1; m < month; ++m)
    {
        int days_in_month = month_days[m - 1];
        if (m == 2 && is_leap_year(year))
        {
            days_in_month = 29;
        }
        days += days_in_month;
    }
    
    days += day - 1;
    
    return days;
}

unsigned long get_NTP_timestamp(int year, int month, int day, int hour, int minute, int second, int milliseconds)
{
    unsigned long total_days = compute_total_days(year + 2000, month, day);
    unsigned long total_seconds = total_days * 86400UL + hour * 3600UL + minute * 60UL + second;
    
    return total_seconds;
}
