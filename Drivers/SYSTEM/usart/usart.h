/**
 ****************************************************************************************************
 * @file        usart.h
 * @author      正点原子团队(ALIENTEK)
 * @version     V1.1
 * @date        2023-06-05
 * @brief       串口初始化代码(一般是串口1)，支持printf
 * @license     Copyright (c) 2020-2032, 广州市星翼电子科技有限公司
 ****************************************************************************************************
 * @attention
 *
 * 实验平台:正点原子 探索者 F407开发板
 * 在线视频:www.yuanzige.com
 * 技术论坛:www.openedv.com
 * 公司网址:www.alientek.com
 * 购买地址:openedv.taobao.com
 *
 * 修改说明
 * V1.0 20211014
 * 第一次发布
 * V1.1 20230605
 * 删除USART_UX_IRQHandler()函数的超时处理和修改HAL_UART_RxCpltCallback()
 ****************************************************************************************************
 */

#ifndef _USART_H
#define _USART_H

#include "stdio.h"
#include "./SYSTEM/sys/sys.h"


/*******************************************************************************************************/
/* 引脚 和 串口 定义 
 * 默认是针对USART1的.
 * 注意: 通过修改这12个宏定义,可以支持USART1~UART7任意一个串口.
 */

/* USART1 */
#define USART1_TX_GPIO_PORT              GPIOA
#define USART1_TX_GPIO_PIN               GPIO_PIN_9
#define USART1_TX_GPIO_AF                GPIO_AF7_USART1
#define USART1_TX_GPIO_CLK_ENABLE()      do{ __HAL_RCC_GPIOA_CLK_ENABLE(); }while(0)   /* 发送引脚时钟使能 */

#define USART1_RX_GPIO_PORT              GPIOA
#define USART1_RX_GPIO_PIN               GPIO_PIN_10
#define USART1_RX_GPIO_AF                GPIO_AF7_USART1
#define USART1_RX_GPIO_CLK_ENABLE()      do{ __HAL_RCC_GPIOA_CLK_ENABLE(); }while(0)   /* 接收引脚时钟使能 */

#define USART_UX                         USART1
#define USART_UX_IRQn                    USART1_IRQn
#define USART_UX_IRQHandler              USART1_IRQHandler
#define USART_UX_CLK_ENABLE()            do{ __HAL_RCC_USART1_CLK_ENABLE(); }while(0)  /* USART1 时钟使能 */

/* USART3 */
#define USART3_TX_GPIO_PORT              GPIOB
#define USART3_TX_GPIO_PIN               GPIO_PIN_10
#define USART3_TX_GPIO_AF                GPIO_AF7_USART3
#define USART3_TX_GPIO_CLK_ENABLE()      do{ __HAL_RCC_GPIOB_CLK_ENABLE(); }while(0)   /* 发送引脚时钟使能 */

#define USART3_RX_GPIO_PORT              GPIOB
#define USART3_RX_GPIO_PIN               GPIO_PIN_11
#define USART3_RX_GPIO_AF                GPIO_AF7_USART3
#define USART3_RX_GPIO_CLK_ENABLE()      do{ __HAL_RCC_GPIOB_CLK_ENABLE(); }while(0)   /* 接收引脚时钟使能 */

#define USART3_CLK_ENABLE()           	 do{ __HAL_RCC_USART3_CLK_ENABLE(); }while(0)  /* USART1 时钟使能 */

/* USART6（GNSS 专用：原 USART3 让给 WiFi/ATK MODULE AT 通道） */
#define USART6_TX_GPIO_PORT              GPIOC
#define USART6_TX_GPIO_PIN               GPIO_PIN_6
#define USART6_TX_GPIO_AF                GPIO_AF8_USART6
#define USART6_TX_GPIO_CLK_ENABLE()      do{ __HAL_RCC_GPIOC_CLK_ENABLE(); }while(0)   /* 发送引脚时钟使能 */

#define USART6_RX_GPIO_PORT              GPIOC
#define USART6_RX_GPIO_PIN               GPIO_PIN_7
#define USART6_RX_GPIO_AF                GPIO_AF8_USART6
#define USART6_RX_GPIO_CLK_ENABLE()      do{ __HAL_RCC_GPIOC_CLK_ENABLE(); }while(0)   /* 接收引脚时钟使能 */

#define USART6_CLK_ENABLE()              do{ __HAL_RCC_USART6_CLK_ENABLE(); }while(0)  /* USART6 时钟使能 */
/*******************************************************************************************************/

#define USART_REC_LEN   200                     /* 定义最大接收字节数 200 */
#define USART_EN_RX     1                       /* 使能（1）/禁止（0）串口1接收 */
#define RXBUFFERSIZE    1                       /* 缓存大小 */

extern UART_HandleTypeDef g_uart1_handle;       /* UART句柄 USART1(调试) */
extern UART_HandleTypeDef g_uart3_handle;       /* UART句柄 USART3(WiFi ATK-MW8266D AT 通道) */
extern UART_HandleTypeDef g_uart6_handle;       /* UART句柄 USART6(GNSS) */

extern uint8_t  g_usart1_rx_buf[USART_REC_LEN];  /* 接收缓冲,最大USART_REC_LEN个字节.末字节为换行符 */
extern uint16_t g_usart1_rx_sta;                 /* 接收状态标记 */
extern uint8_t  g_usart1_rx_buffer[RXBUFFERSIZE];       /* HAL库USART接收Buffer */

extern uint8_t  g_usart6_rx_buffer[RXBUFFERSIZE];

void usart1_init(uint32_t baudrate);             /* 串口初始化函数 */
void usart3_init(uint32_t baudrate);             /* USART3: WiFi AT 通道初始化 */
void usart6_init(uint32_t baudrate);             /* USART6: GNSS 初始化 */

/* ---------------- 通用 UART RX 环形缓冲（App/uart_router.c 使用） ----------------
 * USART3/USART6 的 ISR 只把收到的字节压入环形缓冲；角色识别、协议嗅探与分发
 * 全部在 uart_router 任务中完成，因此"哪个口接哪种模块"不再写死在硬件层。
 * 单生产者(ISR)写 head、单消费者(任务)读 tail，16 位索引在 Cortex-M4 上原子。
 */
#define UART_RX_RING_SIZE               1024U
#define UART_PORT_3                     0U        /* USART3(PB10/PB11): ATK-MODULE 座 */
#define UART_PORT_6                     1U        /* USART6(PC6/PC7)  */
#define UART_PORT_COUNT                 2U

int      usart_rx_read_byte(uint8_t port, uint8_t *byte);  /* 1=读到一字节，0=缓冲空 */
uint16_t usart_rx_available(uint8_t port);                 /* 可读字节数 */
void     usart_rx_flush(uint8_t port);                     /* 清空接收缓冲 */

/* 兼容旧接口：USART3 AT 通道（等价于 UART_PORT_3） */
void usart3_at_send(const uint8_t *data, uint16_t len);   /* 阻塞发送 */
void usart3_at_send_str(const char *s);                   /* 发送字符串 */
int  usart3_at_read_byte(uint8_t *byte);                  /* 1=读到一字节，0=缓冲空 */
void usart3_at_flush(void);                               /* 清空接收缓冲 */
/* ---------------- 线程安全日志（P2-8 / 架构优化 阶段 7） ---------------- */
/* 日志输出端口不再写死 USART1：usart_log_set_ports() 可按位图同时输出到多个"控制台"端口。
 * 端口选择由 App/uart_router.c 的 uart_router_log_select() 在启动时探测（见阶段 7）。 */
#define USART_LOG_USART1            0
#define USART_LOG_USART3            1
#define USART_LOG_USART6            2
#define USART_LOG_PORT_COUNT        3
#define USART_LOG_BIT(p)            ((uint8_t)(1U << (p)))
#define USART_LOG_MASK_DEFAULT      USART_LOG_BIT(USART_LOG_USART1)

void log_init(void);                        /* 创建日志互斥量：需在调度器启动前调用 */
int  log_printf(const char *fmt, ...);      /* 任务上下文日志：整条消息加锁输出，避免多任务字符交错 */
void usart_log_set_ports(uint8_t mask);     /* 设置日志输出端口位图（bit0=USART1, bit1=USART3, bit2=USART6） */
uint8_t usart_log_get_ports(void);          /* 读取当前日志端口位图 */

#endif







