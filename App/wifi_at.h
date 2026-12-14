/**
 ****************************************************************************************************
 * @file        wifi_at.h
 * @brief       WiFi AT 引擎（应用层）：通过 ATK-MW8266D 的 AT 固件提供 SoftAP + UDP 授时通道
 * @note        只依赖 Drivers/BSP/WIFI/wifi_port.c（硬件）与 App/app_config.h（参数）；
 *              协议层只负责「AT 命令 / +IPD 解析」，NTP 报文构造由 App/ntp_server 提供。
 ****************************************************************************************************
 */

#ifndef __WIFI_AT_H
#define __WIFI_AT_H

#include <stdint.h>

#define WIFI_AT_AP_SSID_DEFAULT     "GNSS_NTP"
#define WIFI_AT_AP_PWD_DEFAULT      "12345678"

typedef struct
{
    uint8_t  found;                 /* 1 = AT 模块响应正常 */
    uint32_t baud;                  /* 实际 AT 波特率 */
    char     at_version[48];
    char     sdk_version[48];
    char     ap_ip[24];             /* SoftAP 的 IP，通常 192.168.4.1 */
    uint8_t  softap;                /* 1 = SoftAP 已启动 */
    int8_t   clients;               /* SoftAP 下的 station 数（查询得到） */
} wifi_info_t;

/* 复位模块、探测 AT 波特率、关闭回显并读取版本信息。返回 1=成功 */
int  wifi_at_probe(wifi_info_t *info);

/* 切换 CWMODE=2 并启动 SoftAP（SSID/PWD/信道 5/加密 3） */
int  wifi_at_start_softap(wifi_info_t *info);

/* 建立 UDP 通道：本地端口 local_port，远端可变（ESP-AT mode 2）。
 * 注意：CIPSTART 需要一个占位远端地址，首个来包会把远端更新为真实客户端 */
int  wifi_at_open_udp(uint16_t local_port);

/* 通过已建立的 UDP 通道发送一包（AT+CIPSEND） */
int  wifi_at_send_udp(const uint8_t *data, uint16_t len);

/* 非阻塞轮询：解析 +IPD 数据。返回本次收到的 payload 长度（>0），0=暂无。
 * payload 超过 max 时截断但仍完整消费该包 */
int  wifi_at_poll(uint8_t *payload, uint16_t max);

/* 查询 SoftAP 已连接 station 数（AT+CWLIF），同时刷新 info->clients */
int  wifi_at_query_clients(wifi_info_t *info);

/* 最近一次 URC 状态：1=有 station 连上（WIFI CONNECTED/GOT IP 或 0,CONNECT） */
uint8_t wifi_at_station_connected(void);

/* 清空接收缓冲与解析状态 */
void wifi_at_flush(void);

#endif /* __WIFI_AT_H */
