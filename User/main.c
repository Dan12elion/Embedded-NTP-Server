#include "string.h"

#include "main.h"
#include "sys.h"
#include "./BSP/GPIO/gpio.h"
#include "./SYSTEM/usart/usart.h"
#include "./SYSTEM/delay/delay.h"

#include "./BSP/GPIO/gpio.h"
#include "./BSP/LED/led.h"
#include "./BSP/LCD/lcd.h"
#include "./BSP/KEY/key.h"
#include "./BSP/SRAM/sram.h"
#include "./MALLOC/malloc.h"

#include "rtc.h"
#include "time_service.h"
#include "gnss_port.h"
#include "lcd_ui.h"
#include "freertos_demo.h"
#include "app_config.h"
#include "app_main.h"


#if DIAG_BOOT
/* ======================= 启动诊断 v3（DIAG_BOOT=1） =======================
 * 现象约定：LED0（PF9，低电平点亮）按 1~9 次闪烁标记启动阶段；
 *   1 闪：内核已执行到 main（时钟未初始化，忙等延时）
 *   2 闪：sys_stm32_clock_init + delay_init 返回
 *   3 闪：usart1_init 返回（此后串口打印 [BOOT] 与复位原因）
 *   4 闪：GPIO_Init 返回（PPS 中断此时尚未使能）
 *   5 闪：MX_TIM2_Init 返回
 *   6 闪：fault_log_report/log_init/ts_init 返回
 *   7 闪：usart3_init + led_init 返回
 *   8 闪：lcd_init 返回（背光应亮）
 *   9 闪：key/sram/内存池初始化返回，即将启动 FreeRTOS
 * 停在第 N 次之后不再闪 = 卡在下一阶段。
 * 注意：v3 起 PPS 外部中断在「首次 GNSS 授时、RTC 初始化之后」才使能。
 * ====================================================================== */
#define DIAG_LED_ON()   do { GPIOF->BSRR = (1U << (9U + 16U)); } while (0)   /* PF9 低：点亮 */
#define DIAG_LED_OFF()  do { GPIOF->BSRR = (1U << 9U); } while (0)

static uint8_t s_diag_uart_ready = 0;

static void diag_delay_crude(uint32_t n)
{
    volatile uint32_t i;

    for (i = 0U; i < n; i++)
    {
        __NOP();
    }
}

static void diag_led_init(void)
{
    __HAL_RCC_GPIOF_CLK_ENABLE();
    GPIOF->MODER &= ~(3U << (9U * 2U));
    GPIOF->MODER |=  (1U << (9U * 2U));
    DIAG_LED_OFF();
}

static void diag_blink_crude(uint8_t n)
{
    uint8_t i;

    for (i = 0U; i < n; i++)
    {
        DIAG_LED_ON();
        diag_delay_crude(3000000U);
        DIAG_LED_OFF();
        diag_delay_crude(5000000U);
    }
    diag_delay_crude(3000000U);
}

static void diag_blink(uint8_t n)
{
    uint8_t i;

    for (i = 0U; i < n; i++)
    {
        DIAG_LED_ON();
        delay_ms(150);
        DIAG_LED_OFF();
        delay_ms(250);
    }
    delay_ms(600);
}

static void diag_putc(char c)
{
    if (s_diag_uart_ready == 0U)
    {
        return;
    }
    while ((USART1->SR & USART_SR_TXE) == 0U) { }
    USART1->DR = (uint8_t)c;
}

static void diag_puts(const char *s)
{
    while (*s != '\0')
    {
        diag_putc(*s++);
    }
}

static void diag_hex(uint32_t v)
{
    int i;

    for (i = 28; i >= 0; i -= 4)
    {
        uint8_t nib = (uint8_t)((v >> i) & 0x0FU);
        diag_putc((char)((nib < 10U) ? ('0' + nib) : ('A' + nib - 10U)));
    }
}

static void diag_reset_cause(void)
{
    uint32_t csr = RCC->CSR;

    diag_puts("[BOOT] RCC_CSR=");
    diag_hex(csr);
    diag_puts(" :");
    if ((csr & RCC_CSR_IWDGRSTF) != 0U) { diag_puts(" IWDG_RESET"); }
    if ((csr & RCC_CSR_WWDGRSTF) != 0U) { diag_puts(" WWDG_RESET"); }
    if ((csr & RCC_CSR_SFTRSTF)  != 0U) { diag_puts(" SOFT_RESET"); }
    if ((csr & RCC_CSR_PORRSTF)  != 0U) { diag_puts(" POWER_ON"); }
    if ((csr & RCC_CSR_PINRSTF)  != 0U) { diag_puts(" PIN_RESET"); }
    if ((csr & RCC_CSR_BORRSTF)  != 0U) { diag_puts(" BOR_RESET"); }
    if ((csr & RCC_CSR_LPWRRSTF) != 0U) { diag_puts(" LPWR_RESET"); }
    diag_puts("\r\n");
    RCC->CSR |= RCC_CSR_RMVF;

    diag_puts("[BOOT] RCC_CR=");
    diag_hex(RCC->CR);
    diag_puts(" RCC_CFGR=");
    diag_hex(RCC->CFGR);
    if ((RCC->CR & RCC_CR_HSERDY) != 0U) { diag_puts(" HSE_OK"); }
    else                                 { diag_puts(" HSE_FAIL"); }
    diag_puts("\r\n");
}
#endif


/* ======================= 四段式启动（架构优化 阶段 1 骨架） =======================
 * board_init()    : HAL / 时钟 / 延时 / 调试串口 / GPIO / TIM2
 * services_init() : 故障日志 + 日志互斥量 + 时间服务（调度器启动前完成）
 * drivers_init()  : GNSS 串口 / LED / LCD 启动屏 / 按键 / SRAM / 内存池
 * app_start()     : 应用入口（创建任务并启动调度器，见 App/app_main.c）
 * 说明：本阶段仅建立调用分层，函数体暂留此文件；后续阶段逐步迁入 App/。
 * ====================================================================== */
static void board_init(void)
{
    HAL_Init();                         /* 初始化HAL库 */

#if DIAG_BOOT
    diag_led_init();
    diag_blink_crude(1);                /* 1 闪：内核已执行到 main */
#endif

    sys_stm32_clock_init(336, 8, 2, 7); /* 设置时钟,168Mhz */
    delay_init(168);                    /* 延时初始化 */

#if DIAG_BOOT
    diag_blink(2);                      /* 2 闪：时钟初始化返回 */
#endif

    usart1_init(115200);                /* 先初始化串口，便于捕获后续异常日志 */

#if DIAG_BOOT
    s_diag_uart_ready = 1;
    diag_reset_cause();
    diag_puts("[BOOT] step3: USART1 OK\r\n");
    diag_blink(3);                      /* 3 闪：串口可输出 */
#endif

    GPIO_Init();                        /* 注意：v3 起这里不再使能 PPS 中断 */

#if DIAG_BOOT
    diag_puts("[BOOT] step4: GPIO init OK (PPS IRQ not enabled yet)\r\n");
    diag_blink(4);                      /* 4 闪 */
#endif

    MX_TIM2_Init();

#if DIAG_BOOT
    diag_puts("[BOOT] step5: TIM2 init OK\r\n");
    diag_blink(5);                      /* 5 闪 */
#endif
}

static void services_init(void)
{
    fault_log_report();                 /* 若上次是 HardFault 复位，打印故障现场(P1/P2-9) */
    log_init();                         /* 创建日志互斥量(P2-8)，需在调度器启动前 */
    ts_init();                          /* 时间服务状态机初始化(#11 阶段 A) */

#if DIAG_BOOT
    diag_puts("[BOOT] step6: fault_log/log/ts OK\r\n");
    diag_blink(6);                      /* 6 闪 */
#endif
}

static void drivers_init(void)
{
    gnss_port_init(APP_GNSS_BAUD);      /* GNSS 串口（端口层）：模块实测波特率 38400 */
    led_init();                         /* 初始化LED */

#if DIAG_BOOT
    diag_puts("[BOOT] step7: USART3/LED OK\r\n");
    diag_blink(7);                      /* 7 闪 */
#endif

    lcd_init();                         /* 初始化LCD */
    lcd_ui_boot_init();                 /* 尽早显示启动进度屏 */
    lcd_ui_boot_step(10, "LCD init OK");

#if DIAG_BOOT
    diag_puts("[BOOT] step8: LCD init done (backlight ON)\r\n");
    diag_blink(8);                      /* 8 闪：背光应亮 */
#endif

    key_init();                         /* 初始化按键 */
    sram_init();                        /* SRAM初始化 */
    my_mem_init(SRAMIN);                /* 初始化内部SRAM内存池 */
    my_mem_init(SRAMEX);                /* 初始化外部SRAM内存池 */
    my_mem_init(SRAMCCM);               /* 初始化内部CCM内存池 */
    iwdg_feed();                        /* 若看门狗从上一次运行残留，先喂一次 */
    lcd_ui_boot_step(20, "Peripherals ready, starting OS...");

#if DIAG_BOOT
    diag_puts("[BOOT] step9: KEY/SRAM/MEM OK, start FreeRTOS\r\n");
    diag_blink(9);                      /* 9 闪：即将启动调度器 */
#endif
}

int main(void)
{
    board_init();
    services_init();
    drivers_init();

    app_start();                        /* 创建任务并启动调度器 */

    while (1)                           /* 正常不会到这里：走到这里说明调度器启动失败 */
    {
    }
}
