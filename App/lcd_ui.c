/**
 ****************************************************************************************************
 * @file        lcd_ui.c
 * @brief       LCD 仪表盘界面（480x800 竖屏）：网络 / 本地时间 / UTC / GNSS 与 PPS / NTP 客户端 / RX
 * @note        只负责显示，不参与授时/NTP 逻辑；全部字符串为 ASCII（AC5 限制）
 ****************************************************************************************************
 */

#include <stdio.h>
#include <string.h>

#include "lcd_ui.h"
#include "./BSP/LCD/lcd.h"
#include "./BSP/RTC/rtc.h"
#include "./BSP/GPIO/gpio.h"
#include "./BSP/ETHERNET/ethernet.h"
#include "./SYSTEM/sys/sys.h"
#include "time_service.h"
#include "lwip_comm.h"

#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

/* ---------------- 主题 ---------------- */
#define UI_BG           WHITE
#define UI_BAR          DARKBLUE
#define UI_BORDER       GRAYBLUE
#define UI_LABEL        BLUE
#define UI_BLUE         BLUE
#define UI_TEXT         BLACK
#define UI_GREEN        GREEN
#define UI_YELLOW       YELLOW
#define UI_RED          RED

/* ---------------- 布局（480x800） ---------------- */
#define UI_M            10                  /* 左右边距 */
#define UI_RW           (lcddev.width - 11)/* 右边界（含） */
#define UI_CARD_HDR     20                  /* 卡片标题栏高度 */

#define UI_C1_TOP       70
#define UI_C1_BOT       214
#define UI_C2_TOP       222
#define UI_C2_BOT       436
#define UI_C3_TOP       444
#define UI_C3_BOT       654
#define UI_C4_TOP       662
#define UI_C4_BOT       742

/* LCD 所有权约定（Top16 #10）：
 * - 所有 LCD 写操作都集中在 lcd_ui.c，通过 s_ui_mutex 串行化；
 * - 调度器启动后不允许其他模块直接调用 lcd_*（唯一例外是 main.c 在调度器前调用 lcd_init）；
 * - 互斥量在 boot_init/init 中按需创建，重复调用不会重建。 */
static SemaphoreHandle_t s_ui_mutex = NULL;
static volatile uint8_t s_main_ui_active = 0;   /* 0=启动屏，1=主界面（跨任务读） */
static char s_ntp_client[40] = {0};
static char s_wifi_line[44] = {0};
static char s_rx_line[72] = {0};

/* ---------------- 内部工具 ---------------- */
static void ui_lock(void)
{
    if (s_ui_mutex != NULL)
    {
        xSemaphoreTake(s_ui_mutex, portMAX_DELAY);
    }
}

static void ui_unlock(void)
{
    if (s_ui_mutex != NULL)
    {
        xSemaphoreGive(s_ui_mutex);
    }
}

/* 只创建一次互斥量；启动前/启动后都可以安全调用 */
static void ui_ensure_mutex(void)
{
    if (s_ui_mutex == NULL)
    {
        s_ui_mutex = xSemaphoreCreateMutex();
    }
}

/* 在指定背景色上写文字（lcd_show_char 的“非透明模式”使用全局 g_back_color） */
static void ui_text(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                    uint8_t size, const char *str, uint16_t fg, uint16_t bg)
{
    g_back_color = bg;
    lcd_show_string(x, y, w, h, size, (char *)str, fg);
    g_back_color = UI_BG;
}

/* 清除一块数值区域后写文字（防止新值比旧值短时残留） */
static void ui_value(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                     uint8_t size, const char *str, uint16_t color)
{
    lcd_fill(x, y, x + w - 1, y + h - 1, UI_BG);
    ui_text(x, y, w, h, size, str, color, UI_BG);
}

/* 卡片：灰蓝边框 + 深蓝标题栏 */
static void ui_card(uint16_t top, uint16_t bottom, const char *title)
{
    lcd_fill(UI_M, top, UI_RW, bottom, UI_BG);
    lcd_draw_rectangle(UI_M, top, UI_RW, bottom, UI_BORDER);
    lcd_fill(UI_M, top, UI_RW, top + UI_CARD_HDR, UI_BAR);
    ui_text(UI_M + 8, top + 2, UI_RW - UI_M - 16, UI_CARD_HDR, 16, title, WHITE, UI_BAR);
}

static uint8_t ui_month_days(uint16_t year, uint8_t month)
{
    static const uint8_t days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};

    if (month < 1 || month > 12)
    {
        return 31;
    }
    if ((month == 2) &&
        (((year % 4) == 0 && (year % 100) != 0) || ((year % 400) == 0)))
    {
        return 29;
    }
    return days[month - 1];
}

/* 本地时间(UTC+8) → UTC 时间/日期 */
static void ui_local_to_utc(uint16_t *year, uint8_t *month, uint8_t *day,
                            uint8_t *hour, uint8_t *minute, uint8_t *second)
{
    int16_t h = (int16_t)(*hour) - 8;

    if (h >= 0)
    {
        *hour = (uint8_t)h;
        return;
    }

    *hour = (uint8_t)(h + 24);
    if (*day > 1)
    {
        (*day)--;
        return;
    }

    /* 跨月/跨年 */
    if (*month > 1)
    {
        (*month)--;
    }
    else
    {
        *month = 12;
        if (*year > 2000)
        {
            (*year)--;
        }
    }
    *day = ui_month_days(*year, *month);
}

static const char *ui_week_name(uint8_t week)
{
    static const char *names[8] = {"?", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};

    return (week <= 7) ? names[week] : names[0];
}

static uint16_t ui_state_color(ts_state_t st)
{
    if (st == TS_SYNCED)
    {
        return UI_GREEN;
    }
    if ((st == TS_SYNCING) || (st == TS_HOLDOVER))
    {
        return UI_YELLOW;
    }
    return UI_RED;
}

/* ---------------- 对外接口 ---------------- */

/* ---------------- 启动进度屏 ---------------- */
static void ui_boot_frame(void)
{
    lcd_clear(UI_BG);
    lcd_fill(0, 0, lcddev.width - 1, 62, UI_BAR);
    ui_text(14, 10, 320, 32, 32, "GNSS NTP SERVER", WHITE, UI_BAR);
    ui_text(lcddev.width - 170, 14, 160, 24, 24, "STM32F407", WHITE, UI_BAR);

    ui_text(40, 250, 400, 34, 32, "SYSTEM BOOTING...", UI_TEXT, UI_BG);
    lcd_draw_rectangle(40, 360, 440, 386, UI_BORDER);
    lcd_fill(42, 362, 438, 384, UI_BG);
    ui_text(40, 400, 340, 18, 16, "Loading...", UI_LABEL, UI_BG);
    ui_text(390, 400, 60, 18, 16, "0 %", UI_TEXT, UI_BG);
    ui_text(40, 440, 400, 18, 16, "Starting...", UI_TEXT, UI_BG);
    ui_text(40, 740, 200, 18, 16, "ATOM@ALIENTEK", GRAY, UI_BG);
}

void lcd_ui_boot_init(void)
{
    ui_ensure_mutex();

    ui_lock();
    s_main_ui_active = 0;
    ui_boot_frame();
    ui_unlock();
}

void lcd_ui_boot_step(uint8_t percent, const char *status)
{
    uint16_t w;
    char buf[24];

    if (percent > 100U)
    {
        percent = 100U;
    }

    ui_lock();
    s_main_ui_active = 0;

    lcd_fill(42, 362, 438, 384, UI_BG);
    w = (uint16_t)((396UL * percent) / 100UL);
    if (w > 0U)
    {
        lcd_fill(42, 362, (uint16_t)(42U + w - 1U), 384, UI_GREEN);
    }

    sprintf(buf, "%u %%", (unsigned int)percent);
    ui_value(390, 400, 60, 18, 16, buf, UI_TEXT);

    if (status != NULL)
    {
        ui_value(40, 440, 400, 18, 16, status, UI_TEXT);
    }
    ui_unlock();
}

void lcd_ui_boot_status(const char *status, uint16_t color)
{
    if (status == NULL)
    {
        return;
    }

    ui_lock();
    s_main_ui_active = 0;
    ui_value(40, 440, 400, 18, 16, status, color);
    ui_unlock();
}

void lcd_ui_init(void)
{
    char buf[48];

    ui_ensure_mutex();

    ui_lock();

    lcd_clear(UI_BG);

    /* 顶部标题栏 */
    lcd_fill(0, 0, lcddev.width - 1, 62, UI_BAR);
    ui_text(14, 10, 320, 32, 32, "GNSS NTP SERVER", WHITE, UI_BAR);
    ui_text(lcddev.width - 170, 14, 160, 24, 24, "STM32F407", WHITE, UI_BAR);

    /* 卡片 1：网络 */
    ui_card(UI_C1_TOP, UI_C1_BOT, "NETWORK");
    ui_text(UI_M + 10, 98, 44, 18, 16, "IP", UI_LABEL, UI_BG);
    ui_value(UI_M + 54, 94, UI_RW - (UI_M + 54) - 8, 30, 24, "0.0.0.0", UI_TEXT);
    ui_text(UI_M + 10, 132, 56, 18, 16, "MASK", UI_LABEL, UI_BG);
    ui_value(UI_M + 62, 130, UI_RW - (UI_M + 62) - 8, 18, 16, "0.0.0.0", UI_TEXT);
    ui_text(UI_M + 10, 156, 32, 18, 16, "GW", UI_LABEL, UI_BG);
    ui_value(UI_M + 62, 154, UI_RW - (UI_M + 62) - 8, 18, 16, "0.0.0.0", UI_TEXT);
    ui_text(UI_M + 10, 182, 48, 18, 16, "LINK", UI_LABEL, UI_BG);
    ui_value(UI_M + 62, 180, UI_RW - (UI_M + 62) - 8, 18, 16, "NO LINK", UI_RED);

    /* 卡片 2：时间 */
    ui_card(UI_C2_TOP, UI_C2_BOT, "TIME");
    ui_text(UI_M + 10, 248, 200, 18, 16, "LOCAL (UTC+8)", UI_LABEL, UI_BG);
    ui_value(UI_M + 10, 268, 320, 34, 32, "--:--:--", UI_TEXT);
    ui_value(UI_M + 10, 310, 380, 28, 24, "---- -- --  ---", UI_TEXT);
    lcd_draw_hline(UI_M + 10, 346, UI_RW - UI_M - 20, UI_BORDER);
    ui_text(UI_M + 10, 354, 44, 18, 16, "UTC", UI_LABEL, UI_BG);
    ui_value(UI_M + 52, 350, 280, 26, 24, "--:--:--", UI_TEXT);
    ui_value(UI_M + 10, 384, 320, 18, 16, "---- -- --", UI_TEXT);

    /* 卡片 3：GNSS / PPS */
    ui_card(UI_C3_TOP, UI_C3_BOT, "GNSS / PPS STATUS");
    lcd_fill_circle(UI_M + 18, 481, 6, UI_RED);
    ui_value(UI_M + 36, 470, 380, 34, 32, "WAIT_GNSS", UI_RED);
    ui_text(UI_M + 10, 520, 32, 18, 16, "PPS", UI_LABEL, UI_BG);
    ui_value(UI_M + 52, 518, 120, 18, 16, "LOST", UI_RED);
    ui_text(UI_M + 10, 544, 64, 18, 16, "STRATUM", UI_LABEL, UI_BG);
    ui_value(UI_M + 92, 542, 80, 18, 16, "16", UI_TEXT);
    ui_text(UI_M + 230, 544, 48, 18, 16, "REFID", UI_LABEL, UI_BG);
    ui_value(UI_M + 292, 542, 100, 18, 16, "INIT", UI_TEXT);
    ui_text(UI_M + 10, 568, 40, 18, 16, "DISP", UI_LABEL, UI_BG);
    ui_value(UI_M + 68, 566, 120, 18, 16, "500 ms", UI_TEXT);
    ui_text(UI_M + 230, 568, 48, 18, 16, "DELAY", UI_LABEL, UI_BG);
    ui_value(UI_M + 292, 566, 100, 18, 16, "1 ms", UI_TEXT);
    ui_text(UI_M + 10, 592, 72, 18, 16, "HOLDOVER", UI_LABEL, UI_BG);
    ui_value(UI_M + 92, 590, 140, 18, 16, "0 s", UI_TEXT);

    /* 卡片 4：NTP 客户端（以太网）+ WiFi 授时通道状态 */
    ui_card(UI_C4_TOP, UI_C4_BOT, "NTP CLIENT");
    ui_value(UI_M + 10, 686, UI_RW - UI_M - 20, 18, 16, "waiting...", UI_TEXT);
    ui_value(UI_M + 10, 714, UI_RW - UI_M - 20, 18, 16, "WIFI --", UI_TEXT);

    /* 页脚：RX 单行 + 品牌 */
    ui_text(UI_M, 752, 20, 14, 12, "RX", UI_LABEL, UI_BG);
    ui_value(UI_M + 26, 750, UI_RW - UI_M - 36, 14, 12, "", UI_TEXT);
    ui_text(UI_M, 780, 120, 14, 12, "ATOM@ALIENTEK", GRAY, UI_BG);
    sprintf(buf, "NTP UDP %u", 123U);
    ui_text(UI_RW - 92, 780, 92, 14, 12, buf, GRAY, UI_BG);

    ui_unlock();
    s_main_ui_active = 1;                   /* 切到主界面 */
}

void lcd_ui_update(void)
{
    char buf[48];
    uint16_t color;
    uint16_t year;
    uint8_t hour, min, sec, ampm, month, day, week;
    uint8_t speed;
    ts_snapshot_t snap;
    ts_state_t st;

    if ((lcddev.width < 320) || (lcddev.height < 480) || (s_main_ui_active == 0U))
    {
        return;
    }

    ui_lock();

    /* -------- 网络 -------- */
    sprintf(buf, "%d.%d.%d.%d", g_lwipdev.ip[0], g_lwipdev.ip[1], g_lwipdev.ip[2], g_lwipdev.ip[3]);
    ui_value(UI_M + 54, 94, UI_RW - (UI_M + 54) - 8, 30, 24, buf, UI_TEXT);

    sprintf(buf, "%d.%d.%d.%d", g_lwipdev.netmask[0], g_lwipdev.netmask[1], g_lwipdev.netmask[2], g_lwipdev.netmask[3]);
    ui_value(UI_M + 62, 130, UI_RW - (UI_M + 62) - 8, 18, 16, buf, UI_TEXT);

    sprintf(buf, "%d.%d.%d.%d", g_lwipdev.gateway[0], g_lwipdev.gateway[1], g_lwipdev.gateway[2], g_lwipdev.gateway[3]);
    ui_value(UI_M + 62, 154, UI_RW - (UI_M + 62) - 8, 18, 16, buf, UI_TEXT);

    speed = ethernet_chip_get_speed();
    if (g_lwipdev.link_status == LWIP_LINK_OFF)
    {
        sprintf(buf, "LINK DOWN");
        color = UI_RED;
    }
    else if (g_lwipdev.dhcpstatus == 2)
    {
        sprintf(buf, "DHCP OK   %s", (speed != 0) ? "100M Full" : "10M");
        color = UI_GREEN;
    }
    else if (g_lwipdev.dhcpstatus == 0xFF)
    {
        sprintf(buf, "STATIC    %s", (speed != 0) ? "100M Full" : "10M");
        color = UI_BLUE;
    }
    else
    {
        sprintf(buf, "DHCP...   %s", (speed != 0) ? "100M Full" : "10M");
        color = UI_YELLOW;
    }
    ui_value(UI_M + 62, 180, UI_RW - (UI_M + 62) - 8, 18, 16, buf, color);

    /* -------- 时间（RTC 初始化后才刷新） -------- */
    if (g_rtc_time_valid != 0U)
    {
        uint16_t uyear;
        uint8_t umonth, uday, uhour, umin, usec;
        uint8_t y2, mo2, d2, w2;

        rtc_get_time(&hour, &min, &sec, &ampm);
        rtc_get_date(&y2, &mo2, &d2, &w2);      /* rtc_get_date 只接受 uint8_t* */
        year = (uint16_t)(2000 + y2);
        month = mo2;
        day = d2;
        week = w2;

        sprintf(buf, "%02d:%02d:%02d", (int)hour, (int)min, (int)sec);
        ui_value(UI_M + 10, 268, 320, 34, 32, buf, UI_TEXT);

        sprintf(buf, "%04d-%02d-%02d  %s", (int)year, (int)month, (int)day, ui_week_name(week));
        ui_value(UI_M + 10, 310, 380, 28, 24, buf, UI_TEXT);

        uyear = year;
        umonth = month;
        uday = day;
        uhour = hour;
        umin = min;
        usec = sec;
        ui_local_to_utc(&uyear, &umonth, &uday, &uhour, &umin, &usec);

        sprintf(buf, "%02d:%02d:%02d", (int)uhour, (int)umin, (int)usec);
        ui_value(UI_M + 52, 350, 280, 26, 24, buf, UI_TEXT);

        sprintf(buf, "%04d-%02d-%02d", (int)uyear, (int)umonth, (int)uday);
        ui_value(UI_M + 10, 384, 320, 18, 16, buf, UI_TEXT);
    }

    /* -------- GNSS / PPS / NTP 状态 -------- */
    st = ts_get_state();
    ts_get_snapshot(&snap);
    color = ui_state_color(st);

    lcd_fill(UI_M + 10, 472, UI_M + 28, 490, UI_BG);
    lcd_fill_circle(UI_M + 18, 481, 6, color);
    ui_value(UI_M + 36, 470, 380, 34, 32,
             (st == TS_BOOT) ? "WAIT_GNSS" : ts_state_name(st), color);

    ui_value(UI_M + 52, 518, 140, 18, 16,
             (pps_is_locked(2000U) != 0) ? "LOCKED" : "LOST",
             (pps_is_locked(2000U) != 0) ? UI_GREEN : UI_RED);

    sprintf(buf, "%u", (unsigned int)snap.stratum);
    ui_value(UI_M + 92, 542, 80, 18, 16, buf, UI_TEXT);

    sprintf(buf, "%c%c%c%c", snap.refid[0], snap.refid[1], snap.refid[2], snap.refid[3]);
    ui_value(UI_M + 292, 542, 100, 18, 16, buf, UI_TEXT);

    sprintf(buf, "%u ms", (unsigned int)snap.disp_ms);
    ui_value(UI_M + 68, 566, 120, 18, 16, buf, UI_TEXT);

    ui_value(UI_M + 292, 566, 100, 18, 16, "1 ms", UI_TEXT);

    sprintf(buf, "%u s", (unsigned int)snap.holdover_s);
    ui_value(UI_M + 92, 590, 140, 18, 16, buf, UI_TEXT);

    /* -------- NTP 客户端 / WiFi 通道 -------- */
    ui_value(UI_M + 10, 686, UI_RW - UI_M - 20, 18, 16,
             (s_ntp_client[0] != '\0') ? s_ntp_client : "waiting...", UI_TEXT);
    ui_value(UI_M + 10, 714, UI_RW - UI_M - 20, 18, 16,
             (s_wifi_line[0] != '\0') ? s_wifi_line : "WIFI --", UI_TEXT);

    ui_unlock();
}

void lcd_ui_update_rx(const char *text)
{
    if (text == NULL)
    {
        return;
    }

    ui_lock();
    strncpy(s_rx_line, text, sizeof(s_rx_line) - 1);
    s_rx_line[sizeof(s_rx_line) - 1] = '\0';
    ui_value(UI_M + 26, 750, UI_RW - UI_M - 36, 14, 12, s_rx_line, UI_RED);
    ui_unlock();
}

void lcd_ui_set_ntp_client(const char *text)
{
    if (text == NULL)
    {
        return;
    }

    ui_lock();
    strncpy(s_ntp_client, text, sizeof(s_ntp_client) - 1);
    s_ntp_client[sizeof(s_ntp_client) - 1] = '\0';
    ui_value(UI_M + 10, 686, UI_RW - UI_M - 20, 18, 16, s_ntp_client, UI_TEXT);
    ui_unlock();
}

void lcd_ui_set_wifi_status(const char *text)
{
    if (text == NULL)
    {
        return;
    }

    ui_lock();
    strncpy(s_wifi_line, text, sizeof(s_wifi_line) - 1);
    s_wifi_line[sizeof(s_wifi_line) - 1] = '\0';
    ui_value(UI_M + 10, 714, UI_RW - UI_M - 20, 18, 16, s_wifi_line, UI_TEXT);
    ui_unlock();
}

void lcd_ui_set_net_status(const char *text, uint16_t color)
{
    if (text == NULL)
    {
        return;
    }

    ui_lock();
    ui_value(UI_M + 62, 180, UI_RW - (UI_M + 62) - 8, 18, 16, text, color);
    ui_unlock();
}

void lcd_ui_net_refresh(uint8_t mode)
{
    uint8_t active;

    (void)mode;

    ui_lock();
    active = s_main_ui_active;
    ui_unlock();

    if (active != 0U)
    {
        lcd_ui_update();
    }
}
