/**
 ****************************************************************************************************
 * @file        wifi_service.c
 * @brief       WiFi 授时服务（App 层）：ESP-AT SoftAP + UDP 123 第二条授时通道
 * @note        1) 报文构造复用 ntp_server.c 的 ntp_build_reply()，与以太网通道语义完全一致；
 *               2) AT 模块异常时按 APP_WIFI_RETRY_MS 周期性重试，期间以太网授时不受影响；
 *               3) AT 收发全部由 wifi_port/usart3 中断环形缓冲完成，本任务只做解析与应答。
 ****************************************************************************************************
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "wifi_service.h"
#include "wifi_at.h"
#include "wifi_port.h"
#include "app_config.h"
#include "ntp_server.h"
#include "time_service.h"
#include "lcd_ui.h"
#include "./SYSTEM/usart/usart.h"          /* log_printf */

#include "FreeRTOS.h"
#include "task.h"

static wifi_info_t s_info;                  /* AT 模块信息（版本/AP IP/客户端数） */
static volatile uint8_t s_wifi_up = 0;      /* 1=SoftAP+UDP 通道就绪 */
static volatile uint16_t s_served = 0;      /* WiFi 通道已应答的 NTP 请求数 */
static char s_status[44] = "WIFI --";       /* 供 LCD 的状态行 */
static uint32_t s_last_status_tick = 0;

static void wifi_service_set_status(const char *text)
{
    if (text == 0)
    {
        return;
    }
    if (strncmp(s_status, text, sizeof(s_status) - 1) != 0)
    {
        strncpy(s_status, text, sizeof(s_status) - 1);
        s_status[sizeof(s_status) - 1] = '\0';
        lcd_ui_set_wifi_status(s_status);
    }
}

/* 初始化 ATK-MW8266D：探测波特率 → SoftAP → UDP 123（远端可变） */
static uint8_t wifi_service_start(void)
{
    char buf[44];

    log_printf("[WIFI] probing AT module on USART3...\r\n");
    if (wifi_at_probe(&s_info) == 0)
    {
        return 0;
    }
#if DIAG_BOOT
    log_printf("[WIFI] module ready, baud=%u, AT=%s\r\n",
               (unsigned int)s_info.baud, s_info.at_version);
#endif

    if (wifi_at_start_softap(&s_info) == 0)
    {
        return 0;
    }
    log_printf("[WIFI] SoftAP \"%s\" up, AP IP=%s\r\n", APP_WIFI_AP_SSID, s_info.ap_ip);

    if (wifi_at_open_udp(APP_WIFI_UDP_PORT) == 0)
    {
        return 0;
    }
    log_printf("[WIFI] UDP %u opened (remote-variable), waiting NTP clients\r\n",
               (unsigned int)APP_WIFI_UDP_PORT);

    s_wifi_up = 1;
    s_last_status_tick = HAL_GetTick();
    sprintf(buf, "AP %s cli 0", s_info.ap_ip);
    wifi_service_set_status(buf);
    return 1;
}

void wifi_service_task(void *pvParameters)
{
    uint8_t payload[APP_NTP_PACKET_SIZE];
    char buf[44];

    (void)pvParameters;

    for (;;)
    {
        if (wifi_service_start() == 0)
        {
            s_wifi_up = 0;
            wifi_service_set_status("WIFI init fail, retry");
            log_printf("[WIFI] AT init failed, retry in %u ms\r\n", (unsigned int)APP_WIFI_RETRY_MS);
            vTaskDelay(pdMS_TO_TICKS(APP_WIFI_RETRY_MS));
            continue;
        }

        /* 服务循环：+IPD 轮询 → NTP 应答 → 周期性刷新状态 */
        for (;;)
        {
            int len = wifi_at_poll(payload, (uint16_t)sizeof(payload));

            if (len > 0)
            {
                if (ntp_is_request(payload, len))
                {
                    ts_snapshot_t ts_rx, ts_tx;
                    uint8_t response[APP_NTP_PACKET_SIZE];

                    ts_get_snapshot(&ts_rx);
                    ntp_check_era1(&ts_rx);
                    ts_get_snapshot(&ts_tx);

                    ntp_build_reply(payload, &ts_rx, &ts_tx, response);

                    if (wifi_at_send_udp(response, APP_NTP_PACKET_SIZE) != 0)
                    {
                        s_served++;
                        sprintf(buf, "AP %s cli %u ntp %u",
                                s_info.ap_ip, (unsigned int)s_info.clients, (unsigned int)s_served);
                        wifi_service_set_status(buf);
                    }
                    else
                    {
                        log_printf("[WIFI] CIPSEND failed, drop reply\r\n");
                    }
                }
#if DIAG_BOOT
                else
                {
                    log_printf("[WIFI] RX %d bytes (not NTP mode3)\r\n", len);
                }
#endif
            }

            if ((HAL_GetTick() - s_last_status_tick) >= APP_WIFI_STATUS_PERIOD_MS)
            {
                s_last_status_tick = HAL_GetTick();

                /* 客户端数查询失败不致命（模块忙/无客户端），保留上次状态 */
                (void)wifi_at_query_clients(&s_info);
                sprintf(buf, "AP %s cli %u ntp %u",
                        s_info.ap_ip, (unsigned int)s_info.clients, (unsigned int)s_served);
                wifi_service_set_status(buf);
            }

            vTaskDelay(pdMS_TO_TICKS(APP_WIFI_POLL_MS));
        }
    }
}

uint8_t wifi_service_is_up(void)
{
    return s_wifi_up;
}

const char *wifi_service_status_text(void)
{
    return s_status;
}

uint16_t wifi_service_served_count(void)
{
    return s_served;
}
