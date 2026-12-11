/**
 ****************************************************************************************************
 * @file        ntp_server.h
 * @brief       NTP 服务（App 层）：UDP 123 应答 RFC 5905 短格式报文
 * @note        时间数据统一取自 time_service 一致性快照；客户端信息/非 NTP 数据通过回调上送，
 *              本模块不直接依赖 LCD/队列（由调用方注册）
 ****************************************************************************************************
 */

#ifndef __NTP_SERVER_H
#define __NTP_SERVER_H

#include <stdint.h>

typedef void (*ntp_client_cb_t)(const char *text);                  /* NTP 客户端信息（IP:port） */
typedef void (*ntp_rx_cb_t)(const uint8_t *data, uint16_t len);     /* 非 NTP 数据（原样上送） */

void ntp_server_run(void);                                          /* 阻塞运行 NTP 服务循环 */
void ntp_server_set_client_cb(ntp_client_cb_t cb);                  /* 注册客户端信息回调 */
void ntp_server_set_rx_cb(ntp_rx_cb_t cb);                          /* 注册非 NTP 数据回调 */

#endif
