/**
 ****************************************************************************************************
 * @file        wifi_service.h
 * @brief       WiFi 授时服务（App 层）：ESP-AT SoftAP + UDP 123，与以太网通道共用报文构造
 * @note        1) 由 wifi_task 独占运行：初始化 AT 模块 → 启动 SoftAP → 打开 UDP 123 → 循环收包；
 *               2) 收到 48B mode=3 请求时调用 ntp_build_reply()（与 lwIP 同一实现）；
 *               3) 状态通过 wifi_service_status_text() 供 LCD 显示，不直接操作 LCD。
 ****************************************************************************************************
 */

#ifndef __WIFI_SERVICE_H
#define __WIFI_SERVICE_H

#include <stdint.h>

void wifi_service_task(void *pvParameters);         /* WiFi 授时任务（阻塞，不返回） */
uint8_t wifi_service_is_up(void);                   /* 1=SoftAP+UDP 已就绪 */
const char *wifi_service_status_text(void);         /* 供 LCD 的单行状态文本 */
uint16_t wifi_service_served_count(void);           /* 已应答的 NTP 请求数（WiFi 通道） */

#endif
