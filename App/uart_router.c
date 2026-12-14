/**
 ****************************************************************************************************
 * @file        uart_router.c
 * @brief       UART 路由层：串口角色自动识别 + 收发解耦（架构优化 阶段 6）
 * @note        设计要点：
 *              1) 角色：USART3/USART6 上电后自动探测是 GNSS 还是 WiFi-AT 模块；
 *              2) 缓存：探测结果写入 BKP7R/BKP8R，下次启动快速校验（约 1.2s），失败才全量探测；
 *              3) 分发：任务每 10ms 排空 usart.c 的环形缓冲，AT 角色原样透传，GNSS 角色做
 *                 NMEA 行组装+校验和验证后整帧交付；
 *              4) 热切换：非 GNSS 端口若持续收到合法 NMEA（NONE 立即 / AT 连续 3 帧），
 *                 自动改为 GNSS 端口，实现"插哪都能用"。
 ****************************************************************************************************
 */

#include "uart_router.h"
#include "app_config.h"
#include "FreeRTOS.h"
#include "task.h"
#include <string.h>

/* ================================ 内部参数 ================================ */
#define UART_ROUTER_AT_RING_SIZE        1024U
#define UART_ROUTER_LINE_SIZE           128U
#define UART_ROUTER_FRAME_SIZE          256U

#define UART_ROUTER_CACHE_MAGIC         0x55524F4CU     /* "UROL" */
#define UART_ROUTER_ROLE_MASK           0x000000FFU
#define UART_ROUTER_CACHE_INVALID       0xFFFFFFFFU

/* ================================ 内部状态 ================================ */
static uint8_t  s_role[UART_PORT_COUNT];        /* 每个端口的角色 */
static uint32_t s_baud[UART_PORT_COUNT];        /* 每个端口当前波特率 */

/* 临时诊断（定位 PC7 注入无数据问题，问题解决后删除） */

static char     s_line[UART_PORT_COUNT][UART_ROUTER_LINE_SIZE];
static uint16_t s_line_len[UART_PORT_COUNT];

static char             s_gnss_frame[UART_ROUTER_FRAME_SIZE];
static volatile uint16_t s_gnss_frame_len;

static uint8_t          s_at_ring[UART_ROUTER_AT_RING_SIZE];
static volatile uint16_t s_at_head;
static volatile uint16_t s_at_tail;

static uint8_t  s_nmea_hits[UART_PORT_COUNT];   /* AT 端口连续收到 NMEA 的计数（热切换用） */
static uint8_t  s_present[UART_PORT_COUNT];     /* 探测时是否真的收到模块应答（阶段7日志口选择用） */

/* 日志控制台口（阶段 7）：被抑制 AT 发送的端口 */
static uint8_t  s_at_port_muted;

/* ================================ 前向声明 ================================ */
static void uart_router_on_line(uint8_t port, const char *line, uint16_t len);
static void uart_router_promote_gnss(uint8_t port);
static void uart_router_log_mask_clear_port(uint8_t port);

/* ================================ 基础工具 ================================ */
const char *uart_router_port_name(uint8_t port)
{
    if (port == UART_PORT_6)
    {
        return "USART6";
    }
    if (port == UART_PORT_3)
    {
        return "USART3";
    }
    return "?";
}

const char *uart_router_role_name(int role)
{
    if (role == UART_ROLE_GNSS)
    {
        return "GNSS";
    }
    if (role == UART_ROLE_AT)
    {
        return "AT";
    }
    return "NONE";
}

int uart_router_role(uint8_t port)
{
    return (port < UART_PORT_COUNT) ? (int)s_role[port] : (int)UART_ROLE_NONE;
}

int uart_router_port_of_role(int role)
{
    uint8_t port;

    for (port = 0U; port < UART_PORT_COUNT; port++)
    {
        if (s_role[port] == (uint8_t)role)
        {
            return (int)port;
        }
    }
    return -1;
}

uint32_t uart_router_baud(uint8_t port)
{
    return (port < UART_PORT_COUNT) ? s_baud[port] : 0U;
}

int uart_router_port_present(uint8_t port)
{
    return (port < UART_PORT_COUNT) ? (int)s_present[port] : 0;
}

/* ================================ NMEA 解析 ================================ */
static int uart_router_hex_val(char c)
{
    if ((c >= '0') && (c <= '9'))
    {
        return (int)(c - '0');
    }
    if ((c >= 'A') && (c <= 'F'))
    {
        return (int)(c - 'A') + 10;
    }
    if ((c >= 'a') && (c <= 'f'))
    {
        return (int)(c - 'a') + 10;
    }
    return -1;
}

/* 校验 $....*hh 的 XOR 校验和；合法返回 1 */
static int uart_router_nmea_valid(const char *line)
{
    const char *star;
    const char *p;
    uint8_t calc = 0U;
    int hi;
    int lo;

    if ((line == NULL) || (line[0] != '$'))
    {
        return 0;
    }
    star = strrchr(line, '*');
    if ((star == NULL) || ((star - line) < 3))
    {
        return 0;
    }
    hi = uart_router_hex_val(star[1]);
    lo = uart_router_hex_val(star[2]);
    if ((hi < 0) || (lo < 0))
    {
        return 0;
    }
    for (p = line + 1; p < star; p++)
    {
        calc ^= (uint8_t)(*p);
    }
    return (calc == (uint8_t)((hi << 4) | lo)) ? 1 : 0;
}

/* 行组装：以 \r/\n 结束一行；合法 NMEA 帧按角色分发 */
static void uart_router_feed_line(uint8_t port, uint8_t byte)
{
    uint16_t n = s_line_len[port];

    if ((byte == '\r') || (byte == '\n'))
    {
        if (n > 6U)
        {
            s_line[port][n] = '\0';
            uart_router_on_line(port, s_line[port], n);
        }
        s_line_len[port] = 0U;
        return;
    }

    if (n < (UART_ROUTER_LINE_SIZE - 1U))
    {
        s_line[port][n] = (char)byte;
        s_line_len[port] = (uint16_t)(n + 1U);
    }
    else
    {
        s_line_len[port] = 0U;      /* 超长行丢弃，等待下一个行首 */
    }
}

static void uart_router_on_line(uint8_t port, const char *line, uint16_t len)
{
    if (!uart_router_nmea_valid(line))
    {
        return;
    }

    if (s_role[port] == UART_ROLE_GNSS)
    {
        /* parser_task 只消费 RMC（时间源）：GGA/GSA/GSV 等同样通过校验，
         * 若一并交付会覆盖 RMC 帧槽，表现为周期性 "GNRMC Invalid!"。此处只收 RMC。 */
        if ((line[1] == '\0') || (strncmp(&line[3], "RMC", 3) != 0))
        {
            return;
        }

        /* 整帧交付：只保留最新一帧，parser_task 取走后清空 */
        taskENTER_CRITICAL();
        if (len < UART_ROUTER_FRAME_SIZE)
        {
            memcpy(s_gnss_frame, line, len);
            s_gnss_frame[len] = '\0';
            s_gnss_frame_len = len;
        }
        taskEXIT_CRITICAL();
        return;
    }

    /* 非 GNSS 角色：热切换识别 */
    if (s_role[port] == UART_ROLE_NONE)
    {
        uart_router_promote_gnss(port);
    }
    else if (s_role[port] == UART_ROLE_AT)
    {
        s_nmea_hits[port]++;
        if (s_nmea_hits[port] >= 3U)
        {
            uart_router_promote_gnss(port);
        }
    }
}

static void uart_router_promote_gnss(uint8_t port)
{
    if (s_role[port] == UART_ROLE_GNSS)
    {
        return;
    }
    log_printf("[UART] %s switched to GNSS (auto)\r\n", uart_router_port_name(port));
    uart_router_reinit_port(port, APP_GNSS_BAUD);
    s_role[port] = UART_ROLE_GNSS;
    s_nmea_hits[port] = 0U;
    s_gnss_frame_len = 0U;
    uart_router_log_mask_clear_port(port);   /* 该口已有模块，不再输出日志 */
    if (port == UART_PORT_3)
    {
        uart_router_at_flush();
    }
}

/* ================================ AT 环形缓冲 ================================ */
static void uart_router_at_push(uint8_t byte)
{
    uint16_t next = (uint16_t)((s_at_head + 1U) % UART_ROUTER_AT_RING_SIZE);

    if (next != s_at_tail)
    {
        s_at_ring[s_at_head] = byte;
        s_at_head = next;
    }
    /* 满则丢弃新字节：AT 协议有超时重试，丢字节可恢复 */
}

int uart_router_at_read_byte(uint8_t *byte)
{
    if ((byte == NULL) || (s_at_tail == s_at_head))
    {
        return 0;
    }
    *byte = s_at_ring[s_at_tail];
    s_at_tail = (uint16_t)((s_at_tail + 1U) % UART_ROUTER_AT_RING_SIZE);
    return 1;
}

void uart_router_at_flush(void)
{
    s_at_tail = s_at_head;
}

/* ================================ 端口操作 ================================ */
void uart_router_reinit_port(uint8_t port, uint32_t baud)
{
    if (port >= UART_PORT_COUNT)
    {
        return;
    }
    if (port == UART_PORT_6)
    {
        usart6_init(baud);
    }
    else
    {
        usart3_init(baud);
    }
    usart_rx_flush(port);
    s_line_len[port] = 0U;
    s_baud[port] = baud;
}

void uart_router_port_send(uint8_t port, const uint8_t *data, uint16_t len)
{
    if ((data == NULL) || (len == 0U))
    {
        return;
    }
    if (port == UART_PORT_6)
    {
        HAL_UART_Transmit(&g_uart6_handle, (uint8_t *)data, len, 1000U);
    }
    else if (port == UART_PORT_3)
    {
        HAL_UART_Transmit(&g_uart3_handle, (uint8_t *)data, len, 1000U);
    }
}

/* ---------------- AT sink ---------------- */
void uart_router_at_send(const uint8_t *data, uint16_t len)
{
    int port = uart_router_port_of_role(UART_ROLE_AT);

    if (port < 0)
    {
        return;
    }
    if (s_at_port_muted != 0U)
    {
        /* 该 AT 口没有模块在位，且被选作日志控制台：不发 AT，避免命令字节混入日志 */
        return;
    }
    uart_router_port_send((uint8_t)port, data, len);
}

void uart_router_at_send_str(const char *s)
{
    if (s != NULL)
    {
        uart_router_at_send((const uint8_t *)s, (uint16_t)strlen(s));
    }
}

void uart_router_at_set_baud(uint32_t baud)
{
    int port = uart_router_port_of_role(UART_ROLE_AT);

    if (port >= 0)
    {
        uart_router_reinit_port((uint8_t)port, baud);
    }
}

/* ---------------- GNSS sink ---------------- */
uint16_t uart_router_gnss_read_frame(char *buf, uint16_t size)
{
    uint16_t len = 0U;

    if ((buf == NULL) || (size < 2U))
    {
        return 0U;
    }

    taskENTER_CRITICAL();
    len = s_gnss_frame_len;
    if (len > 0U)
    {
        if (len > (uint16_t)(size - 1U))
        {
            len = (uint16_t)(size - 1U);
        }
        memcpy(buf, s_gnss_frame, len);
        buf[len] = '\0';
        s_gnss_frame_len = 0U;
    }
    taskEXIT_CRITICAL();

    return len;
}

void uart_router_gnss_flush(void)
{
    taskENTER_CRITICAL();
    s_gnss_frame_len = 0U;
    taskEXIT_CRITICAL();
}

/* ================================ 初始化 ================================ */
void uart_router_init(void)
{
    uint8_t port;

    for (port = 0U; port < UART_PORT_COUNT; port++)
    {
        s_role[port] = UART_ROLE_NONE;
        s_line_len[port] = 0U;
        s_line[port][0] = '\0';
        s_nmea_hits[port] = 0U;
        s_baud[port] = (port == UART_PORT_6) ? APP_GNSS_BAUD : APP_WIFI_BAUD;
    }
    s_gnss_frame_len = 0U;
    s_at_head = 0U;
    s_at_tail = 0U;

    /* 默认绑定：与旧版一致（GNSS=USART6，AT=USART3） */
    s_role[APP_UART_DEFAULT_GNSS_PORT] = UART_ROLE_GNSS;
    s_role[APP_UART_DEFAULT_AT_PORT] = UART_ROLE_AT;

    usart6_init(APP_GNSS_BAUD);
    usart3_init(APP_WIFI_BAUD);

    log_printf("[UART] init: %s=%s %s=%s (default)\r\n",
               uart_router_port_name(UART_PORT_3), uart_router_role_name(uart_router_role(UART_PORT_3)),
               uart_router_port_name(UART_PORT_6), uart_router_role_name(uart_router_role(UART_PORT_6)));
}

/* ================================ 探测 ================================ */
/* 在指定端口被动监听合法 NMEA 帧 */
static int uart_router_probe_nmea(uint8_t port, uint32_t timeout_ms)
{
    uint32_t start;
    uint8_t byte;
    uint16_t n = 0U;
    char line[UART_ROUTER_LINE_SIZE];

    uart_router_reinit_port(port, APP_GNSS_BAUD);
    start = HAL_GetTick();

    while ((HAL_GetTick() - start) < timeout_ms)
    {
        while (usart_rx_read_byte(port, &byte))
        {
            if ((byte == '\r') || (byte == '\n'))
            {
                if (n > 6U)
                {
                    line[n] = '\0';
                    if (uart_router_nmea_valid(line))
                    {
                        s_present[port] = 1U;
                        return 1;
                    }
                }
                n = 0U;
            }
            else if (n < (UART_ROUTER_LINE_SIZE - 1U))
            {
                line[n++] = (char)byte;
            }
            else
            {
                n = 0U;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return 0;
}

/* 在指定端口主动发 AT，等待 OK */
static int uart_router_probe_at(uint8_t port)
{
    static const uint8_t at_cmd[4] = {'A', 'T', '\r', '\n'};
    uint8_t attempt;
    uint16_t idx;
    uint32_t start;
    uint8_t byte;
    char resp[64];

    for (attempt = 0U; attempt < 2U; attempt++)
    {
        uart_router_reinit_port(port, APP_WIFI_BAUD);
        uart_router_port_send(port, at_cmd, 4U);

        idx = 0U;
        resp[0] = '\0';
        start = HAL_GetTick();
        while ((HAL_GetTick() - start) < APP_UART_AT_PROBE_MS)
        {
            while (usart_rx_read_byte(port, &byte))
            {
                if (idx < (uint16_t)(sizeof(resp) - 1U))
                {
                    resp[idx++] = (char)byte;
                }
            }
            vTaskDelay(pdMS_TO_TICKS(5));
        }
        resp[idx] = '\0';
        if (strstr(resp, "OK") != NULL)
        {
            s_present[port] = 1U;
            return 1;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    return 0;
}

/* ---------------- 探测结果缓存：BKP7R=magic, BKP8R=roles ---------------- */
static void uart_router_cache_enable(void)
{
    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_RCC_RTC_ENABLE();
}

static uint32_t uart_router_cache_read(void)
{
    uart_router_cache_enable();
    if (RTC->BKP7R != UART_ROUTER_CACHE_MAGIC)
    {
        return UART_ROUTER_CACHE_INVALID;
    }
    return RTC->BKP8R;
}

static void uart_router_cache_write(void)
{
    uint32_t roles = (uint32_t)s_role[UART_PORT_3] | ((uint32_t)s_role[UART_PORT_6] << 8);

    uart_router_cache_enable();
    HAL_PWR_EnableBkUpAccess();
    RTC->BKP8R = roles;
    RTC->BKP7R = UART_ROUTER_CACHE_MAGIC;    /* 最后写 magic，避免记录不完整 */
}

/* 快速校验缓存：两个角色都必须已知，且各自端口探测通过 */
static int uart_router_try_cache(void)
{
    uint32_t roles = uart_router_cache_read();
    uint8_t r3;
    uint8_t r6;

    if (roles == UART_ROUTER_CACHE_INVALID)
    {
        return 0;
    }
    r3 = (uint8_t)(roles & UART_ROUTER_ROLE_MASK);
    r6 = (uint8_t)((roles >> 8) & UART_ROUTER_ROLE_MASK);
    if ((r3 == UART_ROLE_NONE) || (r6 == UART_ROLE_NONE) || (r3 == r6))
    {
        return 0;
    }

    if (r3 == UART_ROLE_GNSS)
    {
        if (!uart_router_probe_nmea(UART_PORT_3, APP_UART_FAST_VERIFY_MS))
        {
            return 0;
        }
    }
    else if (!uart_router_probe_at(UART_PORT_3))
    {
        return 0;
    }

    if (r6 == UART_ROLE_GNSS)
    {
        if (!uart_router_probe_nmea(UART_PORT_6, APP_UART_FAST_VERIFY_MS))
        {
            return 0;
        }
    }
    else if (!uart_router_probe_at(UART_PORT_6))
    {
        return 0;
    }

    s_role[UART_PORT_3] = r3;
    s_role[UART_PORT_6] = r6;
    s_baud[UART_PORT_3] = (r3 == UART_ROLE_GNSS) ? APP_GNSS_BAUD : APP_WIFI_BAUD;
    s_baud[UART_PORT_6] = (r6 == UART_ROLE_GNSS) ? APP_GNSS_BAUD : APP_WIFI_BAUD;
    log_printf("[UART] cache hit: USART3=%s USART6=%s\r\n",
               uart_router_role_name(r3), uart_router_role_name(r6));
    return 1;
}

/* 给某个角色分配一个空闲端口（优先 preferred） */
static uint8_t uart_router_pick_port(uint8_t preferred, uint8_t role)
{
    uint8_t port;

    if (s_role[preferred] == UART_ROLE_NONE)
    {
        s_role[preferred] = role;
        return preferred;
    }
    for (port = 0U; port < UART_PORT_COUNT; port++)
    {
        if (s_role[port] == UART_ROLE_NONE)
        {
            s_role[port] = role;
            return port;
        }
    }
    return preferred;
}

int uart_router_detect(void)
{
#if (APP_UART_AUTODETECT == 0U)
    /* 静态绑定：不探测，保持旧版行为 */
    log_printf("[UART] static bind (autodetect off)\r\n");
    return 1;
#else
    uint8_t port;
    int8_t gnss_port = -1;
    int8_t at_port = -1;

    log_printf("[UART] auto detect start...\r\n");

    for (port = 0U; port < UART_PORT_COUNT; port++)
    {
        s_present[port] = 0U;
    }

    if (uart_router_try_cache())
    {
        return 1;
    }

    /* 1) 先被动听 NMEA：GNSS 模块 1Hz 输出，先到先得 */
    for (port = 0U; port < UART_PORT_COUNT; port++)
    {
        if (uart_router_probe_nmea(port, APP_UART_GNSS_PROBE_MS))
        {
            gnss_port = (int8_t)port;
            break;
        }
    }

    /* 2) 剩余端口主动发 AT，找 WiFi 模块 */
    for (port = 0U; port < UART_PORT_COUNT; port++)
    {
        if ((int8_t)port == gnss_port)
        {
            continue;
        }
        if (uart_router_probe_at(port))
        {
            at_port = (int8_t)port;
            break;
        }
    }

    /* 3) 清空角色，按探测结果分配；未找到的角色回退默认端口 */
    for (port = 0U; port < UART_PORT_COUNT; port++)
    {
        s_role[port] = UART_ROLE_NONE;
    }
    if (gnss_port >= 0)
    {
        s_role[gnss_port] = UART_ROLE_GNSS;
    }
    if (at_port >= 0)
    {
        s_role[at_port] = UART_ROLE_AT;
    }
    if (gnss_port < 0)
    {
        uart_router_pick_port(APP_UART_DEFAULT_GNSS_PORT, UART_ROLE_GNSS);
    }
    if (at_port < 0)
    {
        uart_router_pick_port(APP_UART_DEFAULT_AT_PORT, UART_ROLE_AT);
    }

    /* 4) 按角色重设波特率并重新初始化硬件 */
    for (port = 0U; port < UART_PORT_COUNT; port++)
    {
        s_baud[port] = (s_role[port] == UART_ROLE_GNSS) ? APP_GNSS_BAUD : APP_WIFI_BAUD;
        uart_router_reinit_port(port, s_baud[port]);
    }

    log_printf("[UART] detect: USART3=%s USART6=%s (%s)\r\n",
               uart_router_role_name(s_role[UART_PORT_3]),
               uart_router_role_name(s_role[UART_PORT_6]),
               ((gnss_port >= 0) || (at_port >= 0)) ? "auto" : "default fallback");

    uart_router_cache_write();
    return ((gnss_port >= 0) || (at_port >= 0)) ? 1 : 0;
#endif
}

/* ================================ 日志控制台口自动选择（阶段 7） ================================ */
/* 把 RX 引脚临时切成「输入 + 下拉」读电平：外部 USB-TTL 的 TX 接着时，UART 空闲为高电平，
 * 引脚被驱动为高；没有设备时被下拉为低。读完立即恢复为 UART 复用功能并清掉探测期间误收的字节。 */
static void uart_router_rx_pin_has_device(uint8_t port, int *has_device)
{
    GPIO_InitTypeDef gi;
    GPIO_TypeDef *bank;
    uint16_t pin;
    uint32_t af;

    *has_device = 0;
    if (port == UART_PORT_3)
    {
        bank = USART3_RX_GPIO_PORT;
        pin = USART3_RX_GPIO_PIN;
        af = USART3_RX_GPIO_AF;
    }
    else if (port == UART_PORT_6)
    {
        bank = USART6_RX_GPIO_PORT;
        pin = USART6_RX_GPIO_PIN;
        af = USART6_RX_GPIO_AF;
    }
    else
    {
        return;
    }

    gi.Pin = pin;
    gi.Mode = GPIO_MODE_INPUT;
    gi.Pull = GPIO_PULLDOWN;
    gi.Speed = GPIO_SPEED_FREQ_LOW;
    gi.Alternate = 0U;
    HAL_GPIO_Init(bank, &gi);
    vTaskDelay(pdMS_TO_TICKS(5));
    if (HAL_GPIO_ReadPin(bank, pin) == GPIO_PIN_SET)
    {
        *has_device = 1;
    }

    gi.Mode = GPIO_MODE_AF_PP;
    gi.Pull = GPIO_PULLUP;
    gi.Speed = GPIO_SPEED_FREQ_HIGH;
    gi.Alternate = af;
    HAL_GPIO_Init(bank, &gi);
    usart_rx_flush(port);
}

/* 某端口被识别为模块口后，从日志输出位图中摘除（避免日志灌进模块） */
static void uart_router_log_mask_clear_port(uint8_t port)
{
    uint8_t mask = usart_log_get_ports();

    if (port == UART_PORT_3)
    {
        mask &= (uint8_t)(~USART_LOG_BIT(USART_LOG_USART3));
    }
    else if (port == UART_PORT_6)
    {
        mask &= (uint8_t)(~USART_LOG_BIT(USART_LOG_USART6));
    }
    mask |= USART_LOG_BIT(USART_LOG_USART1);
    usart_log_set_ports(mask);
}

void uart_router_log_select(void)
{
    uint8_t mask = USART_LOG_BIT(USART_LOG_USART1);     /* USART1 是基准控制台，始终输出 */
    int has3 = 0;
    int has6 = 0;
    int at_port;

    /* 没有模块在位的口全部纳入日志输出（不依赖外部适配器是否接了 TX：
     * 很多人看日志只接 RXD 一根线，若按 RX 电平判断就会漏掉这种接法）。
     * 有模块在位（探测到应答）的口必须排除，日志不能灌进 GNSS/AT 模块。 */
    if (!uart_router_port_present(UART_PORT_3))
    {
        uart_router_rx_pin_has_device(UART_PORT_3, &has3);
        mask |= USART_LOG_BIT(USART_LOG_USART3);
    }
    if (!uart_router_port_present(UART_PORT_6))
    {
        uart_router_rx_pin_has_device(UART_PORT_6, &has6);
        mask |= USART_LOG_BIT(USART_LOG_USART6);
    }

    /* 日志口统一按 APP_LOG_BAUD 输出：这些口没有模块在位，改波特率不影响模块；
     * 代价是若模块实际确实接在该口但本次探测漏检，热切换嗅探会因波特率不符而失效，
     * 此时重新上电即可恢复（探测优先）。 */
    if ((mask & USART_LOG_BIT(USART_LOG_USART3)) != 0U)
    {
        s_baud[UART_PORT_3] = APP_LOG_BAUD;
        uart_router_reinit_port(UART_PORT_3, APP_LOG_BAUD);
    }
    if ((mask & USART_LOG_BIT(USART_LOG_USART6)) != 0U)
    {
        s_baud[UART_PORT_6] = APP_LOG_BAUD;
        uart_router_reinit_port(UART_PORT_6, APP_LOG_BAUD);
    }

    /* AT 角色口没有模块、又被选作日志口时，抑制 AT 发送，避免 AT 命令字节混入日志 */
    s_at_port_muted = 0U;
    at_port = uart_router_port_of_role(UART_ROLE_AT);
    if ((at_port == (int)UART_PORT_3) && ((mask & USART_LOG_BIT(USART_LOG_USART3)) != 0U))
    {
        s_at_port_muted = 1U;
    }
    if ((at_port == (int)UART_PORT_6) && ((mask & USART_LOG_BIT(USART_LOG_USART6)) != 0U))
    {
        s_at_port_muted = 1U;
    }

    usart_log_set_ports(mask);

    log_printf("\r\n[LOG] console: USART1@%lu%s%s%s\r\n",
               (unsigned long)APP_LOG_BAUD,
               ((mask & USART_LOG_BIT(USART_LOG_USART3)) != 0U) ? " + USART3@115200" : "",
               ((mask & USART_LOG_BIT(USART_LOG_USART6)) != 0U) ? " + USART6@115200" : "",
               (s_at_port_muted != 0U) ? " (AT port muted)" : "");
}

/* ================================ 路由任务 ================================ */
void uart_router_task(void *arg)
{
    uint8_t port;
    uint8_t byte;

    (void)arg;

    log_printf("[UART] router task started\r\n");

    for (;;)
    {
        for (port = 0U; port < UART_PORT_COUNT; port++)
        {
            while (usart_rx_read_byte(port, &byte))
            {
                if (s_role[port] == UART_ROLE_AT)
                {
                    uart_router_at_push(byte);      /* AT：原样透传（+IPD 内可能是二进制） */
                }
                uart_router_feed_line(port, byte);   /* 同时做 NMEA 嗅探（热切换） */
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void uart_router_start(void)
{
    BaseType_t ret;

    ret = xTaskCreate(uart_router_task, "uart_router", UART_ROUTER_STK_SIZE, NULL,
                      UART_ROUTER_TASK_PRIO, NULL);
    if (ret != pdPASS)
    {
        log_printf("[UART] router task create failed\r\n");
    }
}
