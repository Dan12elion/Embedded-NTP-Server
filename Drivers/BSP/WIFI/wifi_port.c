/**
 ****************************************************************************************************
 * @file        wifi_port.c
 * @brief       WiFi 端口层：ATK-MODULE 座（ATK-MW8266D）控制脚 + AT 通道封装
 * @note        串口角色（USART3/USART6）由 App/uart_router.c 自动识别，收发全部走 uart_router 的
 *              AT sink；本文件只负责 PF6(RST)/PC0(IO_0) 与调度器感知延时。
 ****************************************************************************************************
 */

#include "wifi_port.h"
#include "uart_router.h"
#include "stm32f4xx_hal.h"
#include "FreeRTOS.h"
#include "task.h"

#define WIFI_RST_PORT       GPIOF
#define WIFI_RST_PIN        GPIO_PIN_6
#define WIFI_IO0_PORT       GPIOC
#define WIFI_IO0_PIN        GPIO_PIN_0

static void wifi_ctrl_gpio_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOF_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();

    /* IO_0 先拉高，确保退出 UART 下载模式、进入运行模式 */
    HAL_GPIO_WritePin(WIFI_IO0_PORT, WIFI_IO0_PIN, GPIO_PIN_SET);
    gpio.Pin   = WIFI_IO0_PIN;
    gpio.Mode  = GPIO_MODE_OUTPUT_PP;
    gpio.Pull  = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(WIFI_IO0_PORT, &gpio);

    /* RST 默认高（不复位） */
    HAL_GPIO_WritePin(WIFI_RST_PORT, WIFI_RST_PIN, GPIO_PIN_SET);
    gpio.Pin = WIFI_RST_PIN;
    HAL_GPIO_Init(WIFI_RST_PORT, &gpio);
}

/* 调度器运行中必须用 vTaskDelay，否则忙等会饿死低优先级的喂狗任务导致 IWDG 复位 */
void wifi_port_delay_ms(uint32_t ms)
{
    if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING)
    {
        vTaskDelay(pdMS_TO_TICKS(ms));
    }
    else
    {
        HAL_Delay(ms);
    }
}

void wifi_port_init(uint32_t baud)
{
    (void)baud;                 /* 串口由 uart_router_init/detect 初始化 */
    wifi_ctrl_gpio_init();
    uart_router_at_flush();
}

void wifi_port_set_baud(uint32_t baud)
{
    uart_router_at_set_baud(baud);
}

void wifi_port_reset_module(void)
{
    HAL_GPIO_WritePin(WIFI_IO0_PORT, WIFI_IO0_PIN, GPIO_PIN_SET);
    HAL_GPIO_WritePin(WIFI_RST_PORT, WIFI_RST_PIN, GPIO_PIN_RESET);
    wifi_port_delay_ms(100U);
    HAL_GPIO_WritePin(WIFI_RST_PORT, WIFI_RST_PIN, GPIO_PIN_SET);

    /* ESP8266 启动日志在 74880，不要在此期间发 AT；等 AT 固件 ready */
    wifi_port_delay_ms(1000U);
    uart_router_at_flush();
}

void wifi_port_send(const uint8_t *data, uint16_t len)
{
    uart_router_at_send(data, len);
}

void wifi_port_send_str(const char *s)
{
    uart_router_at_send_str(s);
}

int wifi_port_read_byte(uint8_t *byte)
{
    return uart_router_at_read_byte(byte);
}

void wifi_port_flush(void)
{
    uart_router_at_flush();
}
