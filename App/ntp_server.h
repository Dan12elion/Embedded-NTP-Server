/**
 ****************************************************************************************************
 * @file        ntp_server.h
 * @brief       NTP 服务（App 层）：UDP 123 应答 RFC 5905 短格式报文
 * @note        1) 时间数据统一取自 time_service 一致性快照；
 *               2) 报文构造抽成纯函数 ntp_build_reply()，以太网(lwIP)与 WiFi(ESP-AT) 两条
 *                  授时通道共用同一实现，保证 LI/stratum/refid/dispersion 语义一致；
 *               3) 客户端信息/非 NTP 数据通过回调上送，本模块不直接依赖 LCD/队列。
 ****************************************************************************************************
 */

#ifndef __NTP_SERVER_H
#define __NTP_SERVER_H

#include <stdint.h>

#include "app_config.h"
#include "time_service.h"

typedef void (*ntp_client_cb_t)(const char *text);                  /* NTP 客户端信息（IP:port） */
typedef void (*ntp_rx_cb_t)(const uint8_t *data, uint16_t len);     /* 非 NTP 数据（原样上送） */

/* 是否为 NTP 客户端请求：长度 48 且 mode=3 */
int  ntp_is_request(const uint8_t *data, int len);

/* 纯函数：由请求 + 收/发时刻快照构造 48 字节响应（lwIP 与 WiFi 共用，无阻塞、无全局状态） */
void ntp_build_reply(const uint8_t req[APP_NTP_PACKET_SIZE],
                     const ts_snapshot_t *ts_rx,
                     const ts_snapshot_t *ts_tx,
                     uint8_t out[APP_NTP_PACKET_SIZE]);

/* 32 位秒进入 NTP Era 1（2036 回绕）时打印一次提示；两条通道共用 */
void ntp_check_era1(const ts_snapshot_t *ts);

void ntp_server_run(void);                                          /* 阻塞运行 NTP 服务循环 */
void ntp_server_set_client_cb(ntp_client_cb_t cb);                  /* 注册客户端信息回调 */
void ntp_server_set_rx_cb(ntp_rx_cb_t cb);                          /* 注册非 NTP 数据回调 */

#endif
