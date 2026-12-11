/**
 ****************************************************************************************************
 * @file        gnss_port.c
 * @brief       GNSS 接收端口（BSP 硬件层）：USART3 初始化与整帧读取
 * @note        USART3 的 ISR 在 ./SYSTEM/usart/usart.c；
 *              本文件在临界区内完成「读标志 + 拷贝 + 清标志」，供 parser_task 调用
 ****************************************************************************************************
 */

#include "gnss_port.h"
#include "./SYSTEM/usart/usart.h"

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

/**
 * @brief       初始化 GNSS 串口（USART3）
 * @param       baud : 波特率（模块实测 38400）
 * @retval      无
 */
void gnss_port_init(uint32_t baud)
{
    usart3_init(baud);
}

/**
 * @brief       读取一整帧 NMEA 数据（含 '\0' 结尾）
 * @note        临界区内完成「读标志 + 拷贝 + 清标志」，消除与 USART3 ISR 的写竞争(Top16 #9)
 * @param       buf      : 输出缓冲
 * @param       buf_size : 缓冲大小（含结尾 '\0'）
 * @retval      >0 : 帧长度（不含 '\0'）
 *              0  : 当前无完整帧
 */
uint16_t gnss_port_read_frame(char *buf, uint16_t buf_size)
{
    uint16_t sta;
    uint16_t len = 0;

    if ((buf == 0) || (buf_size < 2U))
    {
        return 0;
    }

    taskENTER_CRITICAL();
    sta = g_usart3_rx_sta;
    if ((sta & 0x8000U) != 0U)
    {
        len = (uint16_t)(sta & 0x3FFFU);
        if (len > (uint16_t)(buf_size - 1U))
        {
            len = (uint16_t)(buf_size - 1U);
        }
        memcpy(buf, g_usart3_rx_buf, len);
        buf[len] = '\0';
        g_usart3_rx_sta = 0;
    }
    taskEXIT_CRITICAL();

    return len;
}
