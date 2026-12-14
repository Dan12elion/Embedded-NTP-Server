/**
 ****************************************************************************************************
 * @file        gnss_port.h
 * @brief       GNSS 接收端口（BSP 硬件层）：整帧读取
 * @note        实际串口（USART3/USART6）由 App/uart_router.c 自动识别；本层不做 NMEA 解析
 ****************************************************************************************************
 */

#ifndef __GNSS_PORT_H
#define __GNSS_PORT_H

#include "sys.h"

void     gnss_port_init(uint32_t baud);                                  /* 兼容接口：端口由 uart_router 初始化 */
uint16_t gnss_port_read_frame(char *buf, uint16_t buf_size);             /* 读一整帧：>0 为长度，0 表示无新帧 */

#endif
