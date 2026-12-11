

#ifndef __GPIO_H

#include "FreeRTOS.h"
#include "task.h"
#define __GPIO_H

void GPIO_Init(void);
void MX_TIM2_Init(void);
void EXTI15_10_IRQHandler(void);

void pps_on_pulse(void);                    /* PPS 中断调用：记录最近脉冲时刻 */
void pps_enable(void);                      /* 使能 PPS 外部中断：必须在 RTC 初始化之后调用 */
void pps_set_notify_task(TaskHandle_t task);/* 注册 PPS 校准任务（ISR 只发通知，#6） */
uint32_t pps_last_ssr(void);                /* 最近一次 PPS 时捕获的 RTC SubSeconds */
uint32_t pps_age_ms(void);                  /* 距最近一次 PPS 的毫秒数(从未收到返回 0xFFFFFFFF) */
uint8_t pps_is_locked(uint32_t timeout_ms); /* 1=锁定(超时内收到过 PPS)，0=失锁 */
void iwdg_init(uint16_t timeout_ms);        /* 启动独立看门狗 */
void iwdg_feed(void);                       /* 喂狗 */
void fault_log_save(uint32_t pc, uint32_t lr, uint32_t cfsr, uint32_t hfsr);   /* 保存故障现场 */
void fault_log_report(void);                /* 上电打印上次故障现场 */

#endif

















