/**
 ****************************************************************************************************
 * @file        dma.c
 * @author      正点原子团队(ALIENTEK)
 * @version     V1.0
 * @date        2021-10-20
 * @brief       DMA 驱动代码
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
 * V1.0 20211020
 * 第一次发布
 *
 ****************************************************************************************************
 */

#include "dma.h"
#include "./SYSTEM/delay/delay.h"


DMA_HandleTypeDef  hdma_usart1_tx;                  /* DMA句柄 */
DMA_HandleTypeDef  hdma_usart1_rx;

extern UART_HandleTypeDef huart1;         /* UART句柄 */

/**
 * @brief       串口TX DMA初始化函数
 *   @note      这里的传输形式是固定的, 这点要根据不同的情况来修改
 *              从存储器 -> 外设模式/8位数据宽度/存储器增量模式
 *
 * @param       dma_stream_handle : DMA数据流,DMA1_Stream0~7/DMA2_Stream0~7
 * @retval      无
 */
void dma_init(DMA_Stream_TypeDef *dma_stream_handle, uint32_t ch)
{ 
    if ((uint32_t)dma_stream_handle > (uint32_t)DMA2)       /* 得到当前stream是属于DMA2还是DMA1 */
    {
        __HAL_RCC_DMA2_CLK_ENABLE();                        /* DMA2时钟使能 */
    }
    else
    {
        __HAL_RCC_DMA1_CLK_ENABLE();                        /* DMA1时钟使能 */
    }

    __HAL_LINKDMA(&huart1, hdmatx, hdma_usart1_tx);   /* 将DMA与USART1联系起来(发送DMA) */

    /* Tx DMA配置 */
    hdma_usart1_tx.Instance = dma_stream_handle;                    /* 数据流选择 */
    hdma_usart1_tx.Init.Channel = ch;                               /* DMA通道选择 */
    hdma_usart1_tx.Init.Direction = DMA_MEMORY_TO_PERIPH;           /* 存储器到外设 */
    hdma_usart1_tx.Init.PeriphInc = DMA_PINC_DISABLE;               /* 外设非增量模式 */
    hdma_usart1_tx.Init.MemInc = DMA_MINC_ENABLE;                   /* 存储器增量模式 */
    hdma_usart1_tx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;  /* 外设数据长度:8位 */
    hdma_usart1_tx.Init.MemDataAlignment = DMA_MDATAALIGN_BYTE;     /* 存储器数据长度:8位 */
    hdma_usart1_tx.Init.Mode = DMA_NORMAL;                          /* 外设流控模式 */
    hdma_usart1_tx.Init.Priority = DMA_PRIORITY_MEDIUM;             /* 中等优先级 */
    hdma_usart1_tx.Init.FIFOMode = DMA_FIFOMODE_DISABLE;            /* 关闭FIFO模式 */
    hdma_usart1_tx.Init.FIFOThreshold = DMA_FIFO_THRESHOLD_FULL;    /* FIFO阈值配置 */
    hdma_usart1_tx.Init.MemBurst = DMA_MBURST_SINGLE;               /* 存储器突发单次传输 */
    hdma_usart1_tx.Init.PeriphBurst = DMA_PBURST_SINGLE;            /* 外设突发单次传输 */

    HAL_DMA_DeInit(&hdma_usart1_tx);
    HAL_DMA_Init(&hdma_usart1_tx);
}


