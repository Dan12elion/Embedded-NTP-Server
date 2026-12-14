/**
 ****************************************************************************************************
 * @file        usart.c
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

#include "sys.h"
#include "./SYSTEM/usart/usart.h"
#include "stdarg.h"
#include "string.h"

#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"


/* 如果使用os,则包括下面的头文件即可 */
//#if SYS_SUPPORT_OS
//#include "os.h"                               /* os 使用 */
//#endif

/******************************************************************************************/
/* 加入以下代码, 支持printf函数, 而不需要选择use MicroLIB */

#if 1
#if (__ARMCC_VERSION >= 6010050)                    /* 使用AC6编译器时 */
__asm(".global __use_no_semihosting\n\t");          /* 声明不使用半主机模式 */
__asm(".global __ARM_use_no_argv \n\t");            /* AC6下需要声明main函数为无参数格式，否则部分例程可能出现半主机模式 */

#else
/* 使用AC5编译器时, 要在这里定义__FILE 和 不使用半主机模式 */
#pragma import(__use_no_semihosting)

struct __FILE
{
    int handle;
    /* Whatever you require here. If the only file you are using is */
    /* standard output using printf() for debugging, no file handling */
    /* is required. */
};

#endif

/* 不使用半主机模式，至少需要重定义_ttywrch\_sys_exit\_sys_command_string函数,以同时兼容AC6和AC5模式 */
int _ttywrch(int ch)
{
    ch = ch;
    return ch;
}

/* 定义_sys_exit()以避免使用半主机模式 */
void _sys_exit(int x)
{
    x = x;
}

char *_sys_command_string(char *cmd, int len)
{
    return NULL;
}

/* FILE 在 stdio.h里面定义. */
FILE __stdout;

/* 重定义fputc函数, printf函数最终会通过调用fputc输出字符串到串口 */
int fputc(int ch, FILE *f)
{
    while ((USART1->SR & 0X40) == 0);               /* 等待上一个字符发送完成 */

    USART1->DR = (uint8_t)ch;                       /* 将要发送的字符 ch 写入到DR寄存器 */
    return ch;
}
#endif
/***********************************************END*******************************************/
    
#if USART_EN_RX                                     /* 如果使能了接收 */

/* 接收缓冲, 最大USART_REC_LEN个字节. */
uint8_t g_usart1_rx_buf[USART_REC_LEN];

/*  接收状态
 *  bit15，      接收完成标志
 *  bit14，      接收到0x0d
 *  bit13~0，    接收到的有效字节数目
*/
uint16_t g_usart1_rx_sta = 0;

uint8_t g_usart1_rx_buffer[RXBUFFERSIZE];                  /* HAL库使用的串口接收缓冲 */
uint8_t g_usart6_rx_buffer[RXBUFFERSIZE];                  /* USART6 单字节接收缓冲(保留兼容) */

/* USART3 / USART6 通用 RX 环形缓冲：ISR 单生产者写 head、任务单消费者读 tail。
 * 每个 UART 的 ISR 只做"压入字节"，具体是 NMEA 还是 AT 响应由 App/uart_router.c 判断。 */
static uint8_t  s_at3_rx_byte;
static uint8_t  s_at6_rx_byte;
static uint8_t  s_rx_ring[UART_PORT_COUNT][UART_RX_RING_SIZE];
static volatile uint16_t s_rx_head[UART_PORT_COUNT] = {0U, 0U};
static volatile uint16_t s_rx_tail[UART_PORT_COUNT] = {0U, 0U};

/* ISR 内调用：单生产者压入一字节（缓冲满则丢弃最新字节） */
static void uart_rx_push(uint8_t port, uint8_t byte)
{
    uint16_t next;

    if (port >= (uint8_t)UART_PORT_COUNT)
    {
        return;
    }
    next = (uint16_t)((s_rx_head[port] + 1U) % UART_RX_RING_SIZE);
    if (next != s_rx_tail[port])
    {
        s_rx_ring[port][s_rx_head[port]] = byte;
        s_rx_head[port] = next;
    }
}

UART_HandleTypeDef g_uart1_handle;                  /* UART句柄 */
UART_HandleTypeDef g_uart3_handle;                  /* UART句柄 USART3: WiFi AT */
UART_HandleTypeDef g_uart6_handle;                  /* UART句柄 USART6: GNSS */

/**
 * @brief       串口X初始化函数
 * @param       baudrate: 波特率, 根据自己需要设置波特率值
 * @note        注意: 必须设置正确的时钟源, 否则串口波特率就会设置异常.
 *              这里的USART的时钟源在sys_stm32_clock_init()函数中已经设置过了.
 * @retval      无
 */
void usart1_init(uint32_t baudrate)
{
    g_uart1_handle.Instance = USART_UX;                         /* USART1 */
    g_uart1_handle.Init.BaudRate = baudrate;                    /* 波特率 */
    g_uart1_handle.Init.WordLength = UART_WORDLENGTH_8B;        /* 字长为8位数据格式 */
    g_uart1_handle.Init.StopBits = UART_STOPBITS_1;             /* 一个停止位 */
    g_uart1_handle.Init.Parity = UART_PARITY_NONE;              /* 无奇偶校验位 */
    g_uart1_handle.Init.HwFlowCtl = UART_HWCONTROL_NONE;        /* 无硬件流控 */
    g_uart1_handle.Init.Mode = UART_MODE_TX_RX;                 /* 收发模式 */
    HAL_UART_Init(&g_uart1_handle);                             /* HAL_UART1_Init()会使能UART1 */
    
    /* 该函数会开启接收中断：标志位UART_IT_RXNE，并且设置接收缓冲以及接收缓冲接收最大数据量 */
    HAL_UART_Receive_IT(&g_uart1_handle, (uint8_t *)g_usart1_rx_buffer, RXBUFFERSIZE);
}

void usart3_init(uint32_t baudrate)
{
    g_uart3_handle.Instance = USART3;                         /* USART3: WiFi AT 通道 */
    g_uart3_handle.Init.BaudRate = baudrate;                    /* 波特率 */
    g_uart3_handle.Init.WordLength = UART_WORDLENGTH_8B;        /* 字长为8位数据格式 */
    g_uart3_handle.Init.StopBits = UART_STOPBITS_1;             /* 一个停止位 */
    g_uart3_handle.Init.Parity = UART_PARITY_NONE;              /* 无奇偶校验位 */
    g_uart3_handle.Init.HwFlowCtl = UART_HWCONTROL_NONE;        /* 无硬件流控 */
    g_uart3_handle.Init.Mode = UART_MODE_TX_RX;                 /* 收发模式 */
    HAL_UART_Init(&g_uart3_handle);                             /* HAL_UART3_Init()会使能UART3 */

    /* 允许重复初始化（uart_router 会按探测结果重设波特率）：
     * HAL_UART_Init() 会重写 CR1，必须把 RxState 复位为 READY 并重新挂接收中断，
     * 否则 Receive_IT 返回 HAL_BUSY、RXNEIE 不再使能，接收会静默失效。 */
    __HAL_UART_DISABLE_IT(&g_uart3_handle, UART_IT_RXNE);
    g_uart3_handle.RxState = HAL_UART_STATE_READY;
    HAL_UART_Receive_IT(&g_uart3_handle, &s_at3_rx_byte, RXBUFFERSIZE);
}

void usart6_init(uint32_t baudrate)
{
    g_uart6_handle.Instance = USART6;                         /* USART6: GNSS */
    g_uart6_handle.Init.BaudRate = baudrate;                    /* 波特率 */
    g_uart6_handle.Init.WordLength = UART_WORDLENGTH_8B;        /* 字长为8位数据格式 */
    g_uart6_handle.Init.StopBits = UART_STOPBITS_1;             /* 一个停止位 */
    g_uart6_handle.Init.Parity = UART_PARITY_NONE;              /* 无奇偶校验位 */
    g_uart6_handle.Init.HwFlowCtl = UART_HWCONTROL_NONE;        /* 无硬件流控 */
    g_uart6_handle.Init.Mode = UART_MODE_TX_RX;                 /* 收发模式 */
    HAL_UART_Init(&g_uart6_handle);

    /* 同 USART3：允许重复初始化，复位 RxState 后重新挂接收中断 */
    __HAL_UART_DISABLE_IT(&g_uart6_handle, UART_IT_RXNE);
    g_uart6_handle.RxState = HAL_UART_STATE_READY;
    HAL_UART_Receive_IT(&g_uart6_handle, &s_at6_rx_byte, RXBUFFERSIZE);
}
/**
 * @brief       UART底层初始化函数
 * @param       huart: UART句柄类型指针
 * @note        此函数会被HAL_UART_Init()调用
 *              完成时钟使能，引脚配置，中断配置
 * @retval      无
 */
void HAL_UART_MspInit(UART_HandleTypeDef *huart)
{
    GPIO_InitTypeDef gpio_init_struct;
    if(huart->Instance == USART_UX)                             /* 如果是串口1，进行串口1 MSP初始化 */
    {
        USART_UX_CLK_ENABLE();                                  /* USART1 时钟使能 */
        USART1_TX_GPIO_CLK_ENABLE();                             /* 发送引脚时钟使能 */
        USART1_RX_GPIO_CLK_ENABLE();                             /* 接收引脚时钟使能 */

        gpio_init_struct.Pin = USART1_TX_GPIO_PIN;               /* TX引脚 */
        gpio_init_struct.Mode = GPIO_MODE_AF_PP;                /* 复用推挽 */
        gpio_init_struct.Pull = GPIO_PULLUP;                    /* 上拉 */
        gpio_init_struct.Speed = GPIO_SPEED_FREQ_HIGH;          /* 高速 */
        gpio_init_struct.Alternate = USART1_TX_GPIO_AF;          /* 复用为USART1 */
        HAL_GPIO_Init(USART1_TX_GPIO_PORT, &gpio_init_struct);   /* 初始化发送引脚 */

        gpio_init_struct.Pin = USART1_RX_GPIO_PIN;               /* RX引脚 */
        gpio_init_struct.Alternate = USART1_RX_GPIO_AF;          /* 复用为USART1 */
        HAL_GPIO_Init(USART1_RX_GPIO_PORT, &gpio_init_struct);   /* 初始化接收引脚 */
	}
	if(huart->Instance == USART3)                             /* 如果是串口3，进行串口3 MSP初始化 */
    {
        USART3_CLK_ENABLE();                                  /* USART3 时钟使能 */
        USART3_TX_GPIO_CLK_ENABLE();                             /* 发送引脚时钟使能 */
        USART3_RX_GPIO_CLK_ENABLE();                             /* 接收引脚时钟使能 */

        gpio_init_struct.Pin = USART3_TX_GPIO_PIN;               /* TX引脚 */
        gpio_init_struct.Mode = GPIO_MODE_AF_PP;                /* 复用推挽 */
        gpio_init_struct.Pull = GPIO_PULLUP;                    /* 上拉 */
        gpio_init_struct.Speed = GPIO_SPEED_FREQ_HIGH;          /* 高速 */
        gpio_init_struct.Alternate = USART3_TX_GPIO_AF;          /* 复用为USART3 */
        HAL_GPIO_Init(USART3_TX_GPIO_PORT, &gpio_init_struct);   /* 初始化发送引脚(PB10) */

        gpio_init_struct.Pin = USART3_RX_GPIO_PIN;               /* RX引脚 */
        gpio_init_struct.Alternate = USART3_RX_GPIO_AF;          /* 复用为USART3 */
        HAL_GPIO_Init(USART3_RX_GPIO_PORT, &gpio_init_struct);   /* 初始化接收引脚 */
	}
	if(huart->Instance == USART6)                             /* USART6: GNSS */
    {
        USART6_CLK_ENABLE();
        USART6_TX_GPIO_CLK_ENABLE();
        USART6_RX_GPIO_CLK_ENABLE();

        gpio_init_struct.Pin = USART6_TX_GPIO_PIN;               /* TX: PC6 */
        gpio_init_struct.Mode = GPIO_MODE_AF_PP;
        gpio_init_struct.Pull = GPIO_PULLUP;
        gpio_init_struct.Speed = GPIO_SPEED_FREQ_HIGH;
        gpio_init_struct.Alternate = USART6_TX_GPIO_AF;
        HAL_GPIO_Init(USART6_TX_GPIO_PORT, &gpio_init_struct);

        gpio_init_struct.Pin = USART6_RX_GPIO_PIN;               /* RX: PC7 */
        gpio_init_struct.Alternate = USART6_RX_GPIO_AF;
        HAL_GPIO_Init(USART6_RX_GPIO_PORT, &gpio_init_struct);
	}
#if USART_EN_RX
        HAL_NVIC_EnableIRQ(USART_UX_IRQn);                      /* 使能USART1中断通道 */
        HAL_NVIC_SetPriority(USART_UX_IRQn, 3, 3);              /* 抢占优先级3，子优先级3 */
		HAL_NVIC_EnableIRQ(USART3_IRQn);                      /* 使能USART3中断通道 */
        HAL_NVIC_SetPriority(USART3_IRQn, 3, 4);              /* 抢占优先级3，子优先级4 */
		HAL_NVIC_EnableIRQ(USART6_IRQn);                      /* 使能USART6(GNSS)中断通道 */
        HAL_NVIC_SetPriority(USART6_IRQn, 3, 5);              /* 抢占优先级3，子优先级5 */
#endif
    
}

/**
 * @brief       Rx传输回调函数
 * @param       huart: UART句柄类型指针
 * @retval      无
 */
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if(huart->Instance == USART_UX)             /* 如果是串口1 */
    {
        if((g_usart1_rx_sta & 0x8000) == 0)      /* 接收未完成 */
        {
            if(g_usart1_rx_sta & 0x4000)         /* 接收到了0x0d */
            {
                if(g_usart1_rx_buffer[0] != 0x0a) 
                {
                    g_usart1_rx_sta = 0;         /* 接收错误,重新开始 */
                }
                else 
                {
                    g_usart1_rx_sta |= 0x8000;   /* 接收完成了 */
                }
            }
            else                                /* 还没收到0X0D */
            {
                if(g_usart1_rx_buffer[0] == 0x0d)
                {
                    g_usart1_rx_sta |= 0x4000;
                }
                else
                {
                    g_usart1_rx_buf[g_usart1_rx_sta & 0X3FFF] = g_usart1_rx_buffer[0] ;
                    g_usart1_rx_sta++;
                    if(g_usart1_rx_sta > (USART_REC_LEN - 1))
                    {
                        g_usart1_rx_sta = 0;     /* 接收数据错误,重新开始接收 */
                    }
                }
            }
        }
        
        HAL_UART_Receive_IT(&g_uart1_handle, (uint8_t *)g_usart1_rx_buffer, RXBUFFERSIZE);
    }
	
	if(huart->Instance == USART3)             /* USART3: 原始字节压入通用环形缓冲 */
    {
        uart_rx_push(UART_PORT_3, s_at3_rx_byte);
        HAL_UART_Receive_IT(&g_uart3_handle, &s_at3_rx_byte, RXBUFFERSIZE);
    }

	if(huart->Instance == USART6)             /* USART6: 原始字节压入通用环形缓冲 */
    {
        uart_rx_push(UART_PORT_6, s_at6_rx_byte);
        HAL_UART_Receive_IT(&g_uart6_handle, &s_at6_rx_byte, RXBUFFERSIZE);
    }
}

/**
 * @brief       串口1中断服务函数
 * @param       无
 * @retval      无
 */
void USART_UX_IRQHandler(void)
{ 
//#if SYS_SUPPORT_OS                              /* 使用OS */
//    OSIntEnter();    
//#endif

    HAL_UART_IRQHandler(&g_uart1_handle);       /* 调用HAL库中断处理公用函数 */

//#if SYS_SUPPORT_OS                              /* 使用OS */
//    OSIntExit();
//#endif
}

void USART3_IRQHandler(void)
{ 
//#if SYS_SUPPORT_OS                              /* 使用OS */
//    OSIntEnter();    
//#endif

    HAL_UART_IRQHandler(&g_uart3_handle);       /* 调用HAL库中断处理公用函数 */

//#if SYS_SUPPORT_OS                              /* 使用OS */
//    OSIntExit();
//#endif
}

void USART6_IRQHandler(void)
{
    HAL_UART_IRQHandler(&g_uart6_handle);       /* GNSS 串口中断 */
}
#endif

/* ================= 通用 UART RX 环形缓冲读取（App/uart_router.c 使用） ================= */
/* 单生产者(ISR)/单消费者(任务)：head/tail 为 16 位，读写在 Cortex-M4 上原子；
 * 数据字节先写、后更新 head，因此任务侧看到非空时数据已就绪。 */
int usart_rx_read_byte(uint8_t port, uint8_t *byte)
{
    if ((port >= (uint8_t)UART_PORT_COUNT) || (byte == NULL) ||
        (s_rx_tail[port] == s_rx_head[port]))
    {
        return 0;
    }
    *byte = s_rx_ring[port][s_rx_tail[port]];
    s_rx_tail[port] = (uint16_t)((s_rx_tail[port] + 1U) % UART_RX_RING_SIZE);
    return 1;
}

uint16_t usart_rx_available(uint8_t port)
{
    uint16_t head;
    uint16_t tail;

    if (port >= (uint8_t)UART_PORT_COUNT)
    {
        return 0U;
    }
    head = s_rx_head[port];
    tail = s_rx_tail[port];
    if (head >= tail)
    {
        return (uint16_t)(head - tail);
    }
    return (uint16_t)(UART_RX_RING_SIZE - tail + head);
}

void usart_rx_flush(uint8_t port)
{
    if (port < (uint8_t)UART_PORT_COUNT)
    {
        s_rx_tail[port] = s_rx_head[port];
    }
}

/* ================= USART3 AT 通道收发（兼容旧接口） ================= */
void usart3_at_send(const uint8_t *data, uint16_t len)
{
    if ((data == NULL) || (len == 0U))
    {
        return;
    }
    HAL_UART_Transmit(&g_uart3_handle, (uint8_t *)data, len, 1000U);
}

void usart3_at_send_str(const char *s)
{
    if (s != NULL)
    {
        usart3_at_send((const uint8_t *)s, (uint16_t)strlen(s));
    }
}

int usart3_at_read_byte(uint8_t *byte)
{
    return usart_rx_read_byte(UART_PORT_3, byte);
}

void usart3_at_flush(void)
{
    usart_rx_flush(UART_PORT_3);
}


 

 

/* ======================= 线程安全日志输出（P2-8） ======================= */
/*
 * 多任务（parser_task / lwip_comm / lwip_demo 等）都可能调用 printf，而 printf 最终走
 * fputc 的轮询发送、逐字符输出，任务切换会导致不同日志的字符互相穿插。
 * log_printf() 用互斥量把「格式化 + 整条发送」串行化：
 *   - 任务上下文  : 加锁输出，一条日志不会被其它任务打断；
 *   - 调度器未启动: 直接输出（如 main 早期、fault_log_report）；
 *   - 中断/异常    : 不要使用 log_printf；fatal 路径继续用 printf 直接输出。
 * 单条日志最长 199 字符，超长会被 vsnprintf 截断。
 */
static SemaphoreHandle_t s_log_mutex = NULL;
static char s_log_buf[200];
static uint8_t s_log_ports = USART_LOG_MASK_DEFAULT;    /* 日志输出端口位图（阶段7） */

/**
 * @brief       设置日志输出端口位图
 * @param       mask : bit0=USART1，bit1=USART3，bit2=USART6（0 视为仅 USART1）
 * @retval      无
 */
void usart_log_set_ports(uint8_t mask)
{
    s_log_ports = (mask == 0U) ? USART_LOG_MASK_DEFAULT : mask;
}

uint8_t usart_log_get_ports(void)
{
    return s_log_ports;
}

/* 按端口号取句柄；未初始化返回 NULL */
static UART_HandleTypeDef *usart_log_handle(uint8_t port)
{
    if (port == USART_LOG_USART3)
    {
        return &g_uart3_handle;
    }
    if (port == USART_LOG_USART6)
    {
        return &g_uart6_handle;
    }
    return &g_uart1_handle;
}

static void usart_log_write(const char *s, uint16_t len)
{
    uint8_t port;

    for (port = 0U; port < (uint8_t)USART_LOG_PORT_COUNT; port++)
    {
        if ((s_log_ports & USART_LOG_BIT(port)) != 0U)
        {
            HAL_UART_Transmit(usart_log_handle(port), (uint8_t *)s, len, 100U);
        }
    }
}

/**
 * @brief       初始化日志互斥量
 * @note        必须在调度器启动前调用（main.c 中 usart1_init() 之后）
 * @param       无
 * @retval      无
 */
void log_init(void)
{
    if (s_log_mutex == NULL)
    {
        s_log_mutex = xSemaphoreCreateMutex();
    }
}

/**
 * @brief       线程安全的日志输出（替代任务上下文里的 printf）
 * @param       fmt : 格式串，与 printf 相同
 * @retval      vsnprintf 的返回值（负数表示格式化失败）
 */
int log_printf(const char *fmt, ...)
{
    va_list ap;
    int n;

    if (fmt == NULL)
    {
        return -1;
    }

    va_start(ap, fmt);
    n = vsnprintf(s_log_buf, sizeof(s_log_buf), fmt, ap);
    va_end(ap);

    if (n < 0)
    {
        return n;
    }

    if ((s_log_mutex != NULL) && (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING))
    {
        if (xSemaphoreTake(s_log_mutex, portMAX_DELAY) == pdTRUE)
        {
            usart_log_write(s_log_buf, (uint16_t)strlen(s_log_buf));
            xSemaphoreGive(s_log_mutex);
            return n;
        }
    }

    usart_log_write(s_log_buf, (uint16_t)strlen(s_log_buf));
    return n;
}
