#include "usart.h"
#include "gnss.h"

#include "stdio.h"
#include "string.h"
#include "stdint.h"
#include "stdbool.h"

char timestamp[21];
char rmc_buffer[256];
int ntp_timestamp;
int UTC_time;
RMCdata Save_Data;
time_struct LocalTime;
static const int monthday[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
static const int monthday_leapyear[] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
uint8_t rcv_time_flag;
int ntpd_status_stratum = 16;
int msg_flg = 0;
int sec_plus_flg = 0;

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

int isGNRMCValid(const char *message)
{
    if (message == NULL || message[0] != '$')
        return 0;

    if (strncmp(message, "$GNRMC", 6) != 0)
        return 0;

    const char *status = strstr(message, ",");
    if (status == NULL || status[1] != 'A' || status[2] != ',')
        return 0;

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

    const char *time_field = strchr(message, ',');
    if (time_field == NULL || time_field[1] == ',' || time_field[1] == '\0')
        return 0;

    return 1;
}

static void time_to_char(char *dest, char *a, int h, int m, int s, int ms, int y, int mo, int d)
{
    if (dest == NULL || a == NULL)
        return;

    dest[0] = (h / 10) + '0';
    dest[1] = (h % 10) + '0';
    dest[2] = (m / 10) + '0';
    dest[3] = (m % 10) + '0';
    dest[4] = (s / 10) + '0';
    dest[5] = (s % 10) + '0';
    dest[6] = '.';
    dest[7] = (ms / 100) + '0';
    dest[8] = ((ms % 100) / 10) + '0';
    dest[9] = (ms % 10) + '0';
    dest[10] = '\0';
    
    a[0] = (d / 10) + '0';
    a[1] = (d % 10) + '0';
    a[2] = (mo / 10) + '0';
    a[3] = (mo % 10) + '0';
    a[4] = (y / 10) + '0';
    a[5] = (y % 10) + '0';
    a[6] = '\0';
}

void generate_rmc(char *buffer, int buffer_size, const time_struct *time, const RMCdata *data)
{
    if (buffer == NULL || time == NULL || buffer_size < 50)
        return;

    char temp[256];
    char tim[12], dat[7];
    
    time_to_char(tim, dat, time->hour, time->minute, time->second, 
                 time->microsecond, time->year, time->month, time->day);
    
    snprintf(temp, sizeof(temp), "GNRMC,%s,,,,,,,,%s,,,A", tim, dat);
    
    unsigned char checksum = 0;
    for (int i = 0; temp[i] != '\0'; i++)
    {
        checksum ^= temp[i];
    }
    
    snprintf(buffer, buffer_size, "$%s*%02X\n", temp, checksum);
    printf("%s", buffer);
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
    
    LocalTime.isGetGNSS = false;
    LocalTime.year = 25;
    LocalTime.month = 5;
    LocalTime.day = 20;
    LocalTime.hour = 8;
    LocalTime.minute = 0;
    LocalTime.second = 0;
    LocalTime.microsecond = 0;
}

static int get_days_in_month(int month, bool is_leap)
{
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    
    if (month < 1 || month > 12)
        return 0;
    
    if (month == 2 && is_leap)
        return 29;
    
    return days[month - 1];
}

void time_flow(void)
{
    LocalTime.microsecond++;
    
    if (LocalTime.microsecond > 999)
    {
        LocalTime.microsecond = 0;
        LocalTime.second++;
        
        generate_rmc(rmc_buffer, sizeof(rmc_buffer), &g_time, &Save_Data);
        
        if (LocalTime.second > 59)
        {
            LocalTime.second = 0;
            LocalTime.minute++;
            
            if (LocalTime.minute > 59)
            {
                LocalTime.minute = 0;
                LocalTime.hour++;
                
                if (LocalTime.hour > 23)
                {
                    LocalTime.hour = 0;
                    LocalTime.day++;    
                    rcv_time_flag = 0;
                    
                    int max_days = get_days_in_month(LocalTime.month, LocalTime.isLeapYear);
                    if (LocalTime.day > max_days)
                    {
                        LocalTime.day = 1;
                        LocalTime.month++;
                        
                        if (LocalTime.month > 12)
                        {
                            LocalTime.month = 1;
                            LocalTime.year++;
                            LocalTime.isLeapYear = is_leap_year(LocalTime.year);
                        }
                    }
                }
            }
        }
    }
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
    
    memcpy(Save_Data.UTCTime, fields[1], strlen(fields[1]) < UTC_TIME_LENGTH - 1 ? strlen(fields[1]) : UTC_TIME_LENGTH - 1);
    memcpy(Save_Data.UTCData, fields[9], strlen(fields[9]) < UTC_DATA_LENGTH - 1 ? strlen(fields[9]) : UTC_DATA_LENGTH - 1);
    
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
    g_time.timeStamp = UTC_time - NTP_TIMESTAMP_DELTA;
    g_time.timeStamp_ref = g_time.timeStamp;
    
    sprintf(timestamp, "%u", g_time.timeStamp);
    Save_Data.isParseData = true;
}

void printGpsBuffer(void)
{
    if (!Save_Data.isParseData)
        return;
    
    if (Save_Data.isUsefull)
    {
        printf("UTCTime = %s\r\n", Save_Data.UTCTime);
        printf("UTCdata = %s\r\n", Save_Data.UTCData);
        printf("ntp_timestamp = %s\r\n", timestamp);
    }
    else
    {
        printf("GPS DATA is not usefull!\r\n");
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
