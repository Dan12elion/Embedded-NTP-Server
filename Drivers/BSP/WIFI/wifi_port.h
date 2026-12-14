/**
 ****************************************************************************************************
 * @file        wifi_port.h
 * @brief       WiFi 端口层：ATK-MODULE 座（ATK-MW8266D）的串口/复位脚硬件封装
 * @note        实际串口（USART3/USART6）由 App/uart_router.c 自动识别；PF6=模块 RST(低有效)，
 *              PC0=IO_0(高=运行模式)。上层 App/wifi_at.c 只调用本文件，不直接碰寄存器。
 ****************************************************************************************************
 */

#ifndef __WIFI_PORT_H
#define __WIFI_PORT_H

#include <stdint.h>

/* 初始化模块控制脚（串口由 uart_router 初始化，baud 仅作记录） */
void wifi_port_init(uint32_t baud);
void wifi_port_delay_ms(uint32_t ms);        /* 调度器感知延时（任务内不阻塞喂狗） */

/* 切换 AT 端口波特率（wifi_at 的波特率探测使用） */
void wifi_port_set_baud(uint32_t baud);

/* 硬复位模块（RST 低脉冲 100ms -> 释放），并等待 AT 固件启动 */
void wifi_port_reset_module(void);

/* 发送原始字节 / 字符串（阻塞，超时 1s） */
void wifi_port_send(const uint8_t *data, uint16_t len);
void wifi_port_send_str(const char *s);

/* 从环形缓冲读一字节：1=读到，0=空 */
int wifi_port_read_byte(uint8_t *byte);

/* 清空接收缓冲 */
void wifi_port_flush(void);

#endif /* __WIFI_PORT_H */
