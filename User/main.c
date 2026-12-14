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
#include "wifi_port.h"
#include "uart_router.h"
#include "lcd_ui.h"
#include "freertos_demo.h"
#include "app_config.h"
#include "app_main.h"

/* ===================== WiFi P0 可行性测试：USB UART 桥接固件 =====================
 * TEST_WIFI_UART_BRIDGE=1 时，本固件不启动 FreeRTOS：
 *   - USART1（CH340, COM8, 115200）↔ USART3（ATK MODULE, PB10/PB11, 115200）原始字节互转
 *   - 驱动 PF6=模块 RST（低有效，上电低 100ms 再拉高）、PC0=IO_0 高（运行模式）
 * 用途：PC 通过 USB UART 直接向 ATK-MW8266D 发 AT 命令（PC 扮演 MCU），
 *       PC 的 WiFi 连模块 SoftAP 后收发 UDP，验证 ESP-AT 的 UDP 收包能力。
 * 测完把本宏改回 0 重新编译，即恢复正式 NTP 固件。
 * ============================================================================== */
#ifndef TEST_WIFI_UART_BRIDGE
#define TEST_WIFI_UART_BRIDGE 0        /* P0 已通过；需要复测桥接时改 1 */
#endif

#if TEST_WIFI_UART_BRIDGE
static void test_wifi_bridge_gpio(void)
{
    GPIO_InitTypeDef gi;

    __HAL_RCC_GPIOF_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();

    memset(&gi, 0, sizeof(gi));
    gi.Mode  = GPIO_MODE_OUTPUT_PP;
    gi.Pull  = GPIO_PULLUP;
    gi.Speed = GPIO_SPEED_FREQ_HIGH;

    gi.Pin = GPIO_PIN_6;                /* PF6 -> 模块 RST（低有效） */
    HAL_GPIO_WritePin(GPIOF, GPIO_PIN_6, GPIO_PIN_SET);
    HAL_GPIO_Init(GPIOF, &gi);

    gi.Pin = GPIO_PIN_0;                /* PC0 -> 模块 IO_0（高=运行模式） */
    HAL_GPIO_WritePin(GPIOC, GPIO_PIN_0, GPIO_PIN_SET);
    HAL_GPIO_Init(GPIOC, &gi);

    HAL_GPIO_WritePin(GPIOF, GPIO_PIN_6, GPIO_PIN_SET);
    HAL_GPIO_WritePin(GPIOC, GPIO_PIN_0, GPIO_PIN_SET);
}

static void br_putc(char c);
static void br_puts(const char *s);
static void br_putu(uint32_t v);
static void br_puthex(uint8_t v);

/* 释放复位后立刻以 74880 采样模块启动日志（ESP8266 boot log），验证 TX 是否接上 */
static void test_wifi_reset_and_capture_bootlog(void)
{
    char win[200];
    uint32_t got = 0U;
    uint32_t start;

    HAL_GPIO_WritePin(GPIOF, GPIO_PIN_6, GPIO_PIN_RESET);   /* 拉低复位 */
    delay_ms(150);
    usart3_init(74880);
    HAL_NVIC_DisableIRQ(USART3_IRQn);
    __HAL_UART_DISABLE_IT(&g_uart3_handle, UART_IT_RXNE);
    while ((USART3->SR & USART_SR_RXNE) != 0U) { (void)USART3->DR; }

    HAL_GPIO_WritePin(GPIOF, GPIO_PIN_6, GPIO_PIN_SET);     /* 释放复位 */
    start = HAL_GetTick();
    while (((HAL_GetTick() - start) < 1500U) && (got < (uint32_t)sizeof(win)))
    {
        if ((USART3->SR & USART_SR_RXNE) != 0U)
        {
            win[got++] = (char)(USART3->DR & 0xFFU);
        }
    }

    br_puts("[BRIDGE] bootlog@74880 bytes=");
    br_putu(got);
    br_puts(":");
    {
        uint32_t k;
        for (k = 0U; (k < got) && (k < 48U); k++)
        {
            br_putc(' ');
            br_puthex((uint8_t)win[k]);
        }
        br_puts("\r\n[BRIDGE] bootlog ascii: ");
        for (k = 0U; (k < got) && (k < 60U); k++)
        {
            char c = win[k];
            br_putc(((c >= 32) && (c < 127)) ? c : '.');
        }
        br_puts("\r\n");
    }
}

/* 释放复位后立刻以 74880 采样模块启动日志（ESP8266 boot log），验证 TX 是否接上 */
static uint8_t s_bridge_started = 0U;
static uint8_t s_module_ok = 0U;

static void test_wifi_bridge_loop(void)
{
    USART_TypeDef *u1 = g_uart1_handle.Instance;
    USART_TypeDef *u3 = g_uart3_handle.Instance;
    uint32_t last_ready = HAL_GetTick();

    HAL_NVIC_DisableIRQ(USART1_IRQn);
    HAL_NVIC_DisableIRQ(USART3_IRQn);
    __HAL_UART_DISABLE_IT(&g_uart1_handle, UART_IT_RXNE);
    __HAL_UART_DISABLE_IT(&g_uart3_handle, UART_IT_RXNE);

    while (1)
    {
        if (s_bridge_started == 0U)
        {
            if ((HAL_GetTick() - last_ready) >= 2000U)
            {
                last_ready = HAL_GetTick();
                if (s_module_ok != 0U)
                {
                    br_puts("[BRIDGE] READY (module AT OK), waiting first host byte\r\n");
                }
                else
                {
                    br_puts("[BRIDGE] READY but module NO RESPONSE, waiting first host byte\r\n");
                }
            }
        }

        if ((u1->SR & USART_SR_RXNE) != 0U)
        {
            uint8_t b = (uint8_t)(u1->DR & 0xFFU);
            s_bridge_started = 1U;
            while ((u3->SR & USART_SR_TXE) == 0U) { }
            u3->DR = b;
        }
        if ((u3->SR & USART_SR_RXNE) != 0U)
        {
            uint8_t b = (uint8_t)(u3->DR & 0xFFU);
            while ((u1->SR & USART_SR_TXE) == 0U) { }
            u1->DR = b;
        }
        if ((u1->SR & USART_SR_ORE) != 0U) { (void)u1->SR; (void)u1->DR; }
        if ((u3->SR & USART_SR_ORE) != 0U) { (void)u3->SR; (void)u3->DR; }
    }
}

static void br_putc(char c)
{
    while ((USART1->SR & USART_SR_TXE) == 0U) { }
    USART1->DR = (uint8_t)c;
}

static void br_puts(const char *s)
{
    while (*s != '\0') { br_putc(*s++); }
}

static void br_putu(uint32_t v)
{
    char b[12];
    int i = 0;
    if (v == 0U) { br_putc('0'); return; }
    while ((v > 0U) && (i < 11)) { b[i++] = (char)('0' + (v % 10U)); v /= 10U; }
    while (i > 0) { br_putc(b[--i]); }
}

static void u3_send_byte(uint8_t b)
{
    while ((USART3->SR & USART_SR_TXE) == 0U) { }
    USART3->DR = b;
}

static int u3_wait_text(const char *needle, uint32_t time_ms)
{
    char win[32];
    uint32_t got = 0U;
    uint32_t start = HAL_GetTick();

    while ((HAL_GetTick() - start) < time_ms)
    {
        if ((USART3->SR & USART_SR_RXNE) != 0U)
        {
            char c = (char)(USART3->DR & 0xFFU);
            if (got < (uint32_t)sizeof(win)) { win[got++] = c; }
            else
            {
                memmove(win, win + 1, sizeof(win) - 1U);
                win[sizeof(win) - 1U] = c;
            }
            win[got < (uint32_t)sizeof(win) ? got : sizeof(win) - 1U] = '\0';
            if (strstr(win, needle) != 0) { return 1; }
        }
    }
    return 0;
}

static void br_puthex(uint8_t v)
{
    static const char h[] = "0123456789ABCDEF";
    br_putc(h[(v >> 4) & 0x0FU]);
    br_putc(h[v & 0x0FU]);
}

static uint32_t test_wifi_probe_baud(void)
{
    static const uint32_t cand[] = { 115200U, 9600U, 74880U, 57600U, 38400U, 230400U };
    uint32_t i;

    for (i = 0U; i < (uint32_t)(sizeof(cand) / sizeof(cand[0])); i++)
    {
        char win[32];
        uint32_t got = 0U;
        uint32_t start;

        usart3_init(cand[i]);
        HAL_NVIC_DisableIRQ(USART3_IRQn);
        __HAL_UART_DISABLE_IT(&g_uart3_handle, UART_IT_RXNE);
        delay_ms(20);
        while ((USART3->SR & USART_SR_RXNE) != 0U) { (void)USART3->DR; }   /* 清残留 */

        u3_send_byte('A'); u3_send_byte('T'); u3_send_byte('\r'); u3_send_byte('\n');
        start = HAL_GetTick();
        while ((HAL_GetTick() - start) < 400U)
        {
            if ((USART3->SR & USART_SR_RXNE) != 0U)
            {
                char c = (char)(USART3->DR & 0xFFU);
                if (got < (uint32_t)sizeof(win)) { win[got++] = c; }
                else
                {
                    memmove(win, win + 1, sizeof(win) - 1U);
                    win[sizeof(win) - 1U] = c;
                }
                win[got < (uint32_t)sizeof(win) ? got : sizeof(win) - 1U] = '\0';
                if (strstr(win, "OK") != 0) { return cand[i]; }
            }
        }
        if (got != 0U)
        {
            uint32_t k;
            br_puts("[BRIDGE] baud ");
            br_putu(cand[i]);
            br_puts(" rx bytes:");
            for (k = 0U; (k < got) && (k < 24U); k++) { br_putc(' '); br_puthex((uint8_t)win[k]); }
            br_puts("\r\n");
        }
    }
    return 0U;
}

static void test_wifi_bridge_run(void)
{
    uint32_t baud;

    HAL_Init();
    sys_stm32_clock_init(336, 8, 2, 7);
    delay_init(168);
    usart1_init(115200);
    usart3_init(115200);                /* 模块 AT 默认波特率 */
    test_wifi_bridge_gpio();

    br_puts("\r\n[BRIDGE] firmware alive; USART1=115200 <-> USART3; RST/IO_0 driven\r\n");
    br_puts("[BRIDGE] capturing module boot log ...\r\n");
    test_wifi_reset_and_capture_bootlog();
    delay_ms(300);
    br_puts("[BRIDGE] probing module AT baud ...\r\n");
    baud = test_wifi_probe_baud();
    if (baud == 0U)
    {
        br_puts("[BRIDGE] module: NO RESPONSE on 115200/9600/74880/57600/38400/230400\r\n");
        br_puts("[BRIDGE] check: ATK MODULE inserted? P2 jumpers PB10<->GBC_RX, PB11<->GBC_TX?\r\n");
        br_puts("[BRIDGE] falling back to 115200, continue bridging\r\n");
        usart3_init(115200);
        HAL_NVIC_DisableIRQ(USART3_IRQn);
        __HAL_UART_DISABLE_IT(&g_uart3_handle, UART_IT_RXNE);
    }
    else
    {
        s_module_ok = 1U;
        br_puts("[BRIDGE] module OK at ");
        br_putu(baud);
        br_puts(" baud\r\n");
    }
    br_puts("[BRIDGE] forwarding READY\r\n");
    test_wifi_bridge_loop();
}
#endif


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
    uart_router_init();                 /* 阶段6：GNSS/AT 端口角色默认绑定 + 硬件初始化 */
    gnss_port_init(APP_GNSS_BAUD);      /* 兼容接口：端口由 uart_router 承载 */
    wifi_port_init(APP_WIFI_BAUD);      /* 仅 PF6/PC0 控制脚；AT 串口走 uart_router */
    led_init();                         /* 初始化LED */

#if DIAG_BOOT
    diag_puts("[BOOT] step7: UART router/USART3/USART6/LED OK\r\n");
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
#if TEST_WIFI_UART_BRIDGE
    test_wifi_bridge_run();             /* WiFi P0 桥接测试固件：不启动 FreeRTOS */
#else
    board_init();
    services_init();
    drivers_init();

    app_start();                        /* 创建任务并启动调度器 */

    while (1)                           /* 正常不会到这里：走到这里说明调度器启动失败 */
    {
    }
#endif
}
