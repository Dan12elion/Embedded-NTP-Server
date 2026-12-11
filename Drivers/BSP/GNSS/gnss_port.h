/**
 ****************************************************************************************************
 * @file        gnss_port.h
 * @brief       GNSS 接收端口（BSP 硬件层）：USART3 初始化与整帧读取
 * @note        只负责「串口 + 帧缓冲」，不做 NMEA 解析；解析在 App/gnss_service.c
 ****************************************************************************************************
 */

#ifndef __GNSS_PORT_H
#define __GNSS_PORT_H

#include "sys.h"

void     gnss_port_init(uint32_t baud);                                  /* 初始化 GNSS 串口 */
uint16_t gnss_port_read_frame(char *buf, uint16_t buf_size);             /* 读一整帧：>0 为长度，0 表示无新帧 */

#endif
