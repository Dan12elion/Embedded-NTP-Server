/**
 ****************************************************************************************************
 * @file        uart_router.h
 * @brief       UART 路由层：串口角色自动识别 + 收发解耦（架构优化 阶段 6/7）
 * @note        目标：GNSS / WiFi-AT 模块插在 USART3 或 USART6 任意一口都能自动识别，
 *              上层只按"角色"收发，不再关心具体是哪个 USART。
 *              - 业务层：gnss_service / wifi_at / time_service 完全不用改；
 *              - 硬件层：usart.c 只把字节压入环形缓冲（见 usart_rx_read_byte）；
 *              - 本层：启动探测角色、任务内按角色分发字节、缓存探测结果。
 ****************************************************************************************************
 */

#ifndef __UART_ROUTER_H
#define __UART_ROUTER_H

#include <stdint.h>
#include "./SYSTEM/usart/usart.h"

/* 角色定义 */
#define UART_ROLE_NONE      0
#define UART_ROLE_GNSS      1
#define UART_ROLE_AT        2

/* 初始化：清空环形缓冲，按 app_config.h 的默认值分配角色并初始化硬件。
 * 必须在调度器启动之前调用（drivers_init 内）。 */
void uart_router_init(void);

/* 阻塞式自动识别（可在 start_task 中调用，调度器已运行）：
 *   1) 若备份寄存器中的缓存有效且快速校验通过 -> 直接采用（<1s）；
 *   2) 否则全量探测：先被动听 NMEA（38400），再主动发 AT（115200）；
 *   3) 都探测不到时回退到默认静态绑定，保证系统仍可运行。
 * @retval 1=识别成功/采用缓存；0=全量探测无结果，已回退默认。 */
int uart_router_detect(void);

/* 创建路由任务（调度器运行后调用，须在 detect 之后） */
void uart_router_start(void);

/* 角色/端口查询 */
int uart_router_role(uint8_t port);
int uart_router_port_of_role(int role);          /* -1=未分配 */
uint32_t uart_router_baud(uint8_t port);
const char *uart_router_port_name(uint8_t port);
const char *uart_router_role_name(int role);
int uart_router_port_present(uint8_t port);      /* 1=该口探测到模块在位（日志口选择需要） */

/* ---------------- 日志控制台口自动选择（阶段 7） ----------------
 * 在 uart_router_detect() 之后调用：USART1 恒为基准口；USART3/USART6 中"没有模块在位"
 * （探测不到应答）的口也加入日志输出位图，日志会同时输出到这些口，
 * 实现"USB-TTL 插哪口都能看日志"（只接 RXD 一根线也可以）。
 * 模块在位的口不会输出日志；被选作日志口且模块缺席的口会抑制 AT 发送。 */
void uart_router_log_select(void);

/* 端口重初始化（切换波特率/角色时使用） */
void uart_router_reinit_port(uint8_t port, uint32_t baud);
void uart_router_port_send(uint8_t port, const uint8_t *data, uint16_t len);

/* ---------------- AT 通道 sink（WiFi 端口层调用，字节原样透传） ---------------- */
int  uart_router_at_read_byte(uint8_t *byte);
void uart_router_at_flush(void);
void uart_router_at_send(const uint8_t *data, uint16_t len);
void uart_router_at_send_str(const char *s);
void uart_router_at_set_baud(uint32_t baud);     /* 兼容 wifi_at 的波特率探测 */

/* ---------------- GNSS sink（GNSS 端口层调用，按 NMEA 帧交付） ---------------- */
uint16_t uart_router_gnss_read_frame(char *buf, uint16_t size);
void uart_router_gnss_flush(void);

/* 路由任务入口（由 uart_router_start 创建） */
void uart_router_task(void *arg);

#endif /* __UART_ROUTER_H */
