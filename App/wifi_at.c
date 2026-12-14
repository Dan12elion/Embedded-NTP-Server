/**
 ****************************************************************************************************
 * @file        wifi_at.c
 * @brief       WiFi AT 引擎：SoftAP + UDP(123) 授时通道（移植自 WIFI-test AT 引擎，适配 NTP 工程）
 * @note        - 本文件不启动任务，只提供阻塞式 AT 命令与 +IPD 非阻塞解析；
 *              - 由 App/wifi_service.c（P3）在 wifi_task 中调用；
 *              - 日志走 log_printf（任务上下文）。
 ****************************************************************************************************
 */

#include "wifi_at.h"
#include "app_config.h"
#include "wifi_port.h"
#include "./SYSTEM/usart/usart.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIFI_AT_RESP_MAX        512
#define WIFI_AT_PROBE_TRIES     2

static char    s_resp[WIFI_AT_RESP_MAX];
static uint8_t s_station_connected = 0U;

uint8_t wifi_at_station_connected(void)
{
    return s_station_connected;
}

/* ---------------- 基础 AT 收发 ---------------- */

static int at_read(uint32_t total_ms, uint32_t idle_ms)
{
    uint32_t start = HAL_GetTick();
    uint32_t last  = start;
    int      idx   = 0;
    uint8_t  ch;

    while ((HAL_GetTick() - start) < total_ms)
    {
        if (wifi_port_read_byte(&ch))
        {
            if (idx < (WIFI_AT_RESP_MAX - 1))
            {
                s_resp[idx++] = (char)ch;
            }
            last = HAL_GetTick();
        }
        else
        {
            if ((idx > 0) && ((HAL_GetTick() - last) >= idle_ms))
            {
                break;
            }
            wifi_port_delay_ms(1);
        }
    }
    s_resp[idx] = '\0';
    return idx;
}

static int at_cmd(const char *cmd, uint32_t total_ms, uint32_t idle_ms)
{
    wifi_port_flush();
    wifi_port_send_str(cmd);
    wifi_port_send_str("\r\n");
    return at_read(total_ms, idle_ms);
}

static int at_has(const char *s)
{
    return (strstr(s_resp, s) != NULL) ? 1 : 0;
}

static int at_ok_retry(const char *cmd, int tries, uint32_t total_ms, uint32_t idle_ms)
{
    int i;

    for (i = 0; i < tries; i++)
    {
        int n = at_cmd(cmd, total_ms, idle_ms);
        if ((n > 0) && at_has("OK"))
        {
            return 1;
        }
        wifi_port_delay_ms(300);
    }
    return 0;
}

static void extract_line_value(const char *key, char *out, int max)
{
    const char *p = strstr(s_resp, key);
    int i = 0;

    out[0] = '\0';
    if (p == NULL)
    {
        return;
    }
    p += strlen(key);
    while ((*p == ':') || (*p == ' ') || (*p == '\t'))
    {
        p++;
    }
    while ((*p != '\0') && (*p != '\r') && (*p != '\n') && (i < (max - 1)))
    {
        out[i++] = *p++;
    }
    out[i] = '\0';
}

static void extract_quoted_value(const char *key, char *out, int max)
{
    const char *p = strstr(s_resp, key);
    int i = 0;

    out[0] = '\0';
    if (p == NULL)
    {
        return;
    }
    p = strchr(p, '"');
    if (p == NULL)
    {
        return;
    }
    p++;
    while ((*p != '\0') && (*p != '"') && (i < (max - 1)))
    {
        out[i++] = *p++;
    }
    out[i] = '\0';
}

/* ---------------- 探测 / SoftAP ---------------- */

int wifi_at_probe(wifi_info_t *info)
{
    static const uint32_t bauds[] = { 115200U, 9600U, 74880U, 57600U, 38400U, 230400U };
    uint32_t i;

    if (info == NULL)
    {
        return 0;
    }
    memset(info, 0, sizeof(*info));
    s_station_connected = 0U;

    wifi_port_reset_module();

    for (i = 0U; i < (uint32_t)(sizeof(bauds) / sizeof(bauds[0])); i++)
    {
        int n;

        wifi_port_set_baud(bauds[i]);
        wifi_port_delay_ms(50);
        wifi_port_flush();

        n = at_cmd("AT", 700U, 120U);
        if ((n == 0) || !at_has("OK"))
        {
            /* 上电后首个 AT 偶发 ERROR/无响应，重试一次 */
            n = at_cmd("AT", 700U, 120U);
        }
        if ((n > 0) && at_has("OK"))
        {
            info->found = 1U;
            info->baud  = bauds[i];
            break;
        }
    }

    if (info->found == 0U)
    {
        log_printf("[WIFI] no AT response (check ATK MODULE/P2 jumpers/3.3V)\r\n");
        return 0;
    }

    (void)at_cmd("ATE0", 500U, 100U);
    (void)at_cmd("AT+GMR", 1500U, 250U);
    extract_line_value("AT version", info->at_version, (int)sizeof(info->at_version));
    extract_line_value("SDK version", info->sdk_version, (int)sizeof(info->sdk_version));
    log_printf("[WIFI] AT ok @%lu, AT=%s\r\n",
               (unsigned long)info->baud, info->at_version);
    return 1;
}

int wifi_at_start_softap(wifi_info_t *info)
{
    char cmd[96];

    if (info == NULL)
    {
        return 0;
    }

    if (!at_ok_retry("AT+CWMODE=2", 3, 1200U, 200U))
    {
        log_printf("[WIFI] CWMODE=2 failed\r\n");
        return 0;
    }
    wifi_port_delay_ms(1200);            /* 模式切换会重启 WiFi，等 ready */

    (void)snprintf(cmd, sizeof(cmd), "AT+CWSAP=\"%s\",\"%s\",5,3",
                   WIFI_AT_AP_SSID_DEFAULT, WIFI_AT_AP_PWD_DEFAULT);
    if (!at_ok_retry(cmd, 3, 1800U, 250U))
    {
        log_printf("[WIFI] CWSAP failed\r\n");
        return 0;
    }
    wifi_port_delay_ms(400);

    (void)at_cmd("AT+CIPAP?", 600U, 120U);
    extract_quoted_value("APIP", info->ap_ip, (int)sizeof(info->ap_ip));
    if (info->ap_ip[0] == '\0')
    {
        (void)strncpy(info->ap_ip, "192.168.4.1", sizeof(info->ap_ip) - 1U);
    }

    (void)at_ok_retry("AT+CIPMUX=0", 2, 800U, 150U);

    info->softap = 1U;
    log_printf("[WIFI] SoftAP %s up, ip=%s\r\n", WIFI_AT_AP_SSID_DEFAULT, info->ap_ip);
    return 1;
}

/* ---------------- UDP 授时通道 ---------------- */

int wifi_at_open_udp(uint16_t local_port)
{
    char cmd[96];

    (void)at_ok_retry("AT+CIPMUX=0", 2, 800U, 150U);

    (void)snprintf(cmd, sizeof(cmd), "AT+CIPSTART=\"UDP\",\"%s\",%u,%u,2",
                   APP_WIFI_UDP_PEER_PLACEHOLDER, (unsigned)local_port, (unsigned)local_port);
    if (!at_ok_retry(cmd, 3, 1500U, 250U))
    {
        log_printf("[WIFI] CIPSTART UDP:%u failed\r\n", (unsigned)local_port);
        return 0;
    }
    return 1;
}

int wifi_at_send_udp(const uint8_t *data, uint16_t len)
{
    char     cmd[32];
    uint32_t t0;
    uint8_t  ch;
    int      prompt = 0;
    int      ok     = 0;
    char     line[24];
    int      ln = 0;

    if ((data == NULL) || (len == 0U))
    {
        return 0;
    }

    (void)snprintf(cmd, sizeof(cmd), "AT+CIPSEND=%u\r\n", (unsigned)len);
    wifi_port_send_str(cmd);

    t0 = HAL_GetTick();
    while ((HAL_GetTick() - t0) < 1000U)
    {
        int got_any = 0;
        while (wifi_port_read_byte(&ch))
        {
            got_any = 1;
            if (ch == (uint8_t)'>')
            {
                prompt = 1;
            }
        }
        if (prompt)
        {
            break;
        }
        if (!got_any)
        {
            wifi_port_delay_ms(1);
        }
    }
    if (!prompt)
    {
        return 0;
    }

    wifi_port_send(data, len);

    t0 = HAL_GetTick();
    while ((HAL_GetTick() - t0) < 1000U)
    {
        if (!wifi_port_read_byte(&ch))
        {
            wifi_port_delay_ms(1);
            continue;
        }
        if (ch == (uint8_t)'\n')
        {
            line[ln] = '\0';
            if (strstr(line, "SEND OK") != NULL)
            {
                ok = 1;
                break;
            }
            ln = 0;
        }
        else if ((ch != (uint8_t)'\r') && (ln < (int)sizeof(line) - 1))
        {
            line[ln++] = (char)ch;
        }
    }
    wifi_port_delay_ms(20);
    return ok;
}

/* ---------------- +IPD / URC 非阻塞解析 ---------------- */

#define IPD_STAGE_IDLE   0
#define IPD_STAGE_HEADER 1
#define IPD_STAGE_DATA   2

int wifi_at_poll(uint8_t *payload, uint16_t max)
{
    static uint8_t  stage = IPD_STAGE_IDLE;
    static char     hdr[32];
    static uint16_t hn;
    static char     line[64];
    static uint16_t ln;
    static uint16_t need;
    static uint16_t got;
    static uint8_t  win[5];
    static uint8_t  wn;
    uint8_t         ch;

    if ((payload == NULL) || (max == 0U))
    {
        return 0;
    }

    while (wifi_port_read_byte(&ch))
    {
        char c = (char)ch;

        if (stage == IPD_STAGE_IDLE)
        {
            /* 用 5 字节滑动窗口匹配 "+IPD," */
            if (wn < 5U)
            {
                win[wn++] = ch;
            }
            else
            {
                memmove(win, win + 1, 4U);
                win[4] = ch;
            }
            if ((wn == 5U) && (memcmp(win, "+IPD,", 5U) == 0))
            {
                wn    = 0U;
                hn    = 0U;
                got   = 0U;
                stage = IPD_STAGE_HEADER;
                continue;
            }

            /* 非 IPD 字节按行识别 URC */
            if (c == '\n')
            {
                line[ln] = '\0';
                if (strstr(line, "WIFI CONNECTED") != NULL)
                {
                    s_station_connected = 1U;
                }
                else if (strstr(line, "WIFI GOT IP") != NULL)
                {
                    s_station_connected = 1U;
                }
                else if (strstr(line, "WIFI DISCONNECT") != NULL)
                {
                    s_station_connected = 0U;
                }
                ln = 0U;
            }
            else if ((c != '\r') && (ln < (uint16_t)(sizeof(line) - 1U)))
            {
                line[ln++] = c;
            }
            continue;
        }

        if (stage == IPD_STAGE_HEADER)
        {
            if (c == ':')
            {
                int a = 0;
                int b = 0;
                hdr[hn] = '\0';
                if (sscanf(hdr, "%d,%d", &a, &b) == 2)
                {
                    need = (uint16_t)((b > 0) ? b : 0);          /* CIPMUX=1: <link>,<len> */
                }
                else if (sscanf(hdr, "%d", &a) == 1)
                {
                    need = (uint16_t)((a > 0) ? a : 0);          /* CIPMUX=0: <len> */
                }
                else
                {
                    need = 0U;
                }

                if (need == 0U)
                {
                    stage = IPD_STAGE_IDLE;
                }
                else
                {
                    hn  = 0U;
                    got = 0U;
                    stage = IPD_STAGE_DATA;
                }
                continue;
            }
            if (hn < (uint16_t)(sizeof(hdr) - 1U))
            {
                hdr[hn++] = c;
            }
            else
            {
                stage = IPD_STAGE_IDLE;
                hn = 0U;
            }
            continue;
        }

        /* IPD_STAGE_DATA */
        if (got < max)
        {
            payload[got] = ch;
        }
        got++;
        if (got >= need)
        {
            uint16_t n = (got < max) ? got : max;
            stage = IPD_STAGE_IDLE;
            return (int)n;
        }
    }
    return 0;
}

int wifi_at_query_clients(wifi_info_t *info)
{
    const char *p;
    int cnt = 0;

    (void)at_cmd("AT+CWLIF", 800U, 150U);
    p = s_resp;
    while ((p = strstr(p, "+CWLIF:")) != NULL)
    {
        cnt++;
        p += 7;
    }
    if (info != NULL)
    {
        info->clients = (int8_t)cnt;
    }
    return cnt;
}

void wifi_at_flush(void)
{
    wifi_port_flush();
}
