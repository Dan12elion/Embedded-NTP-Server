/**
 ****************************************************************************************************
 * @file        rtc.h
 * @author      正点原子团队(ALIENTEK)
 * @version     V1.0
 * @date        2021-10-16
 * @brief       RTC 驱动代码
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
 * V1.0 20211016
 * 第一次发布
 *
 ****************************************************************************************************
 */

#ifndef __RTC_H
#define __RTC_H

#include "sys.h"


extern RTC_HandleTypeDef g_rtc_handle;
extern volatile uint8_t g_rtc_time_valid;   /* 1=RTC 已按 GNSS 授时配置完成 */

uint8_t rtc_init(void);                             /* 初始化RTC */
uint32_t rtc_read_bkr(uint32_t bkrx);               /* 读后备寄存器 */
void rtc_write_bkr(uint32_t bkrx, uint32_t data);   /* 写后备寄存器 */
void rtc_get_time(uint8_t *hour, uint8_t *min, uint8_t *sec, uint8_t *ampm);            /* 获取时间 */
HAL_StatusTypeDef rtc_set_time(uint8_t hour, uint8_t min, uint8_t sec, uint8_t ampm);   /* 设置时间 */
void rtc_get_date(uint8_t *year, uint8_t *month, uint8_t *date, uint8_t *week);         /* 获取日期 */
HAL_StatusTypeDef rtc_set_date(uint8_t year, uint8_t month, uint8_t date, uint8_t week);/* 设置日期 */

void rtc_get_subsec(uint32_t *subsectik);

void rtc_set_wakeup(uint8_t wksel, uint16_t cnt);                                       /* 设置周期性唤醒 */
void rtc_set_1hz_callback(void (*cb)(void));                                             /* 注册 1 Hz 回调（时间服务提供） */
void rtc_set_utc_unix(uint32_t unix_sec);                                                  /* Unix 秒(UTC) → RTC 本地时间(UTC+8)，#11 阶段 B */
void rtc_slew_set(int8_t dir);                                                             /* 平滑校准：+1 加速 / -1 减速 / 0 关闭（≈488ppm） */
uint8_t rtc_get_week(uint16_t year, uint8_t month, uint8_t day);                        /* 获取星期 */
void rtc_utc_to_local8(uint16_t *year, uint8_t *month, uint8_t *day,
                       uint8_t *hour, uint8_t *week);                                   /* UTC 换算为东八区(含跨日进位) */
void rtc_set_alarma(uint8_t week, uint8_t hour, uint8_t min, uint8_t sec);              /* 设置闹钟 */

#endif
