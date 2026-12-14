/**
 ****************************************************************************************************
 * @file        gnss_port.c
 * @brief       GNSS 接收端口（BSP 硬件层）：整帧读取（架构优化 阶段 6 起由 uart_router 承载）
 * @note        具体接在 USART3 还是 USART6 由 App/uart_router.c 上电自动识别；
 *              本文件只保留"按角色取帧"的稳定接口，业务层无需感知端口。
 ****************************************************************************************************
 */

#include "gnss_port.h"
#include "uart_router.h"

/**
 * @brief       初始化 GNSS 端口
 * @note        兼容旧接口：波特率/硬件初始化已统一由 uart_router_init/detect 完成
 * @param       baud : 波特率（仅作记录，实际由 uart_router 管理）
 * @retval      无
 */
void gnss_port_init(uint32_t baud)
{
    (void)baud;
}

/**
 * @brief       读取一整帧 NMEA 数据（含 '\0' 结尾）
 * @param       buf      : 输出缓冲
 * @param       buf_size : 缓冲大小（含结尾 '\0'）
 * @retval      >0 : 帧长度（不含 '\0'）
 *              0  : 当前无完整帧
 */
uint16_t gnss_port_read_frame(char *buf, uint16_t buf_size)
{
    return uart_router_gnss_read_frame(buf, buf_size);
}
