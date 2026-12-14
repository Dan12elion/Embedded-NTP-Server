/**
 ****************************************************************************************************
 * @file        lcd_ui.h
 * @brief       LCD 仪表盘界面（480x800 竖屏）
 * @note        只负责显示，不参与授时/NTP 逻辑；所有字符串为 ASCII（AC5 限制）
 ****************************************************************************************************
 */

#ifndef __LCD_UI_H
#define __LCD_UI_H

#include <stdint.h>

void lcd_ui_boot_init(void);                             /* 尽早绘制启动屏（进度条） */
void lcd_ui_boot_step(uint8_t percent, const char *status);   /* 更新启动进度与步骤文字 */
void lcd_ui_boot_status(const char *status, uint16_t color);  /* 只更新启动状态文字 */
void lcd_ui_init(void);                                  /* 绘制主界面骨架并创建/复用互斥量 */
void lcd_ui_update(void);                                /* 每秒刷新：网络/时间/GNSS/NTP 客户端 */
void lcd_ui_update_rx(const char *text);                 /* RX 数据区（单行，最近一条） */
void lcd_ui_set_ntp_client(const char *text);            /* 更新 NTP 客户端信息（以太网通道） */
void lcd_ui_set_wifi_status(const char *text);           /* 更新 WiFi 授时通道状态（SoftAP/UDP） */
void lcd_ui_set_net_status(const char *text, uint16_t color);   /* 启动/重试阶段的网络状态提示 */
void lcd_ui_net_refresh(uint8_t mode);                   /* 兼容 display_fn 的刷新入口 */

#endif
