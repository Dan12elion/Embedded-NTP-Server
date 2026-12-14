#include "./BSP/TIMER/btim.h"
#include "./BSP/GPIO/gpio.h"
#include "./BSP/LED/led.h"
#include "rtc.h"
#include "stdio.h"

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

extern TaskHandle_t LED1Task_Handler;
GPIO_InitTypeDef GPIO_InitStruct = {0};
/* rtc_tik 已随 PPS 校准逻辑移入 pps_task（#6） */

/* ======================= PPS 锁定监测（P2-6） ======================= */
static volatile uint32_t s_pps_last_ms = 0;     /* 最近一次 PPS 的时刻(HAL_GetTick, ms) */
static volatile uint8_t  s_pps_seen    = 0;     /* 是否收到过 PPS */
static volatile uint32_t s_pps_ssr     = 0;     /* PPS 时刻的 RTC SubSeconds（ISR 直接读寄存器） */
static TaskHandle_t volatile s_pps_task = NULL; /* PPS 校准任务句柄：任务写、ISR 读，需 volatile */

/**
 * @brief       PPS 中断里调用：记录最近一次秒脉冲时刻
 * @param       无
 * @retval      无
 */
void pps_enable(void)
{
    HAL_NVIC_EnableIRQ(EXTI15_10_IRQn);         /* RTC 初始化完成后才允许 PPS 中断 */
}

void pps_on_pulse(void)
{
    s_pps_last_ms = HAL_GetTick();
    s_pps_seen = 1;
}

/**
 * @brief       注册 PPS 校准任务（任务创建后调用）
 * @param       task : 任务句柄
 * @retval      无
 */
void pps_set_notify_task(TaskHandle_t task)
{
    s_pps_task = task;
}

/**
 * @brief       读取最近一次 PPS 时刻捕获的 RTC SubSeconds
 * @param       无
 * @retval      SubSeconds（1023→0 递减）
 */
uint32_t pps_last_ssr(void)
{
    return s_pps_ssr;
}

/**
 * @brief       距最近一次 PPS 的时间(ms)
 * @note        从未收到过 PPS 时返回 0xFFFFFFFF
 * @param       无
 * @retval      毫秒数
 */
uint32_t pps_age_ms(void)
{
    if (s_pps_seen == 0)
    {
        return 0xFFFFFFFFU;
    }
    return HAL_GetTick() - s_pps_last_ms;       /* 无符号减法，天然处理 tick 回绕 */
}

/**
 * @brief       判断 PPS 是否处于锁定状态
 * @param       timeout_ms : 超过该时间没有 PPS 视为失锁
 * @retval      1=锁定, 0=失锁/从未收到
 */
uint8_t pps_is_locked(uint32_t timeout_ms)
{
    uint32_t age = pps_age_ms();

    if (age == 0xFFFFFFFFU)
    {
        return 0;
    }
    return (age <= timeout_ms) ? 1 : 0;
}

void GPIO_Init(void) 
{
  
  __HAL_RCC_GPIOB_CLK_ENABLE();

  GPIO_InitStruct.Pin = GPIO_PIN_14;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_RISING;   // 上升沿触发
  GPIO_InitStruct.Pull = GPIO_NOPULL;           // 无上拉/下拉
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  __HAL_RCC_GPIOA_CLK_ENABLE();
  GPIO_InitStruct.Pin = GPIO_PIN_5;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct); 
  // 设置中断优先级并使能
  /* PPS 中断要调用 vTaskNotifyGiveFromISR()，优先级须不低于
   * configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY(5)，否则会触发 FreeRTOS 断言（#6） */
  HAL_NVIC_SetPriority(EXTI15_10_IRQn, 5, 0);
  /* PPS 中断延后到 RTC 初始化之后再使能（见 pps_enable），
   * 避免 RTC 未初始化时中断里访问 RTC 寄存器导致异常（启动卡死）。*/
}

void EXTI15_10_IRQHandler(void) 
{
  HAL_GPIO_EXTI_IRQHandler(GPIO_PIN_14);
  __HAL_GPIO_EXTI_CLEAR_IT(GPIO_PIN_14);  // 清除中断标志
}

void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
	if(GPIO_Pin == GPIO_PIN_14)
	{
		BaseType_t woken = pdFALSE;

		/* #6：中断里只做「记录 + 通知」，不调用任何可能阻塞的 HAL 函数 */
		pps_on_pulse();                        /* 记录最近 PPS 时刻（读变量，不阻塞） */
		s_pps_ssr = RTC->SSR & RTC_SSR_SS;     /* 直接读寄存器，代替 HAL_RTC_GetTime() */

		if (s_pps_task != NULL)
		{
			vTaskNotifyGiveFromISR(s_pps_task, &woken);
			portYIELD_FROM_ISR(woken);
		}
	}
}

TIM_HandleTypeDef htim2;

/**
 * @brief       TIM2 中断服务函数
 * @note        原工程未实现该函数：启动文件中该向量是 [WEAK]，会落到
 *              Default_Handler 的 while(1) 死循环；而 MX_TIM2_Init() 调用了
 *              HAL_TIM_Base_Start_IT() 使能 TIM2 更新中断，因此一开中断就死机
 *              （表现为上电后只有电源灯亮、无串口/无 LCD）。
 *              这里清中断标志并分发到 HAL_TIM_PeriodElapsedCallback()。
 */
void TIM2_IRQHandler(void)
{
    HAL_TIM_IRQHandler(&htim2);
}

void MX_TIM2_Init(void) {
  /* TIM2 时钟使能（交接文档 P1-4）：
   * 本工程只编译了 gpio.c，未编译 Drivers/SYSTEM/tim/tim.c 与 Drivers/BSP/TIMER/btim.c，
   * 因此 HAL_TIM_Base_MspInit() 仍是 HAL 的弱定义(空函数)，不会打开 TIM2 时钟。
   * 时钟未开时 HAL_TIM_Base_Init() 对 TIM2 寄存器的配置不生效、更新中断也不会产生。
   * 这里显式使能时钟（未新增 MspInit 实现，避免将来 tim.c/btim.c 入编译时符号重复）。*/
  __HAL_RCC_TIM2_CLK_ENABLE();

  htim2.Instance = TIM2;
  htim2.Init.Prescaler = 839;     /* 84MHz / (839+1) = 100kHz */
  htim2.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim2.Init.Period = 99;        /* 100kHz / (99+1) = 1kHz，即 1ms 更新中断 */
  htim2.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  HAL_TIM_Base_Init(&htim2);
 
  HAL_NVIC_SetPriority(TIM2_IRQn, 1, 3);         /* 设置中断优先级，抢占优先级1，子优先级3 */
  HAL_NVIC_EnableIRQ(TIM2_IRQn);                 /* 开启ITMx中断 */	

  HAL_TIM_Base_Start_IT(&htim2);  // 启动中断
}

void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim) 
{
  if (htim->Instance == TIM2) {
    HAL_GPIO_TogglePin(GPIOA, GPIO_PIN_5); // 翻转PA5电平
  }
}

/* ============================ 独立看门狗(IWDG) ============================ */
/**
 * @brief       启动独立看门狗
 * @param       timeout_ms : 超时时间(ms)，有效范围 1~4095
 * @note        直接操作寄存器，不依赖 HAL_IWDG 模块（本工程未使能该模块）；
 *              LSI 32kHz / 32 = 1kHz，1 个 tick = 1ms，超时 = timeout_ms。
 *              一旦启动，只有上电复位才能停止。
 * @retval      无
 */
void iwdg_init(uint16_t timeout_ms)
{
    uint32_t reload = (timeout_ms == 0U) ? 1000U : (uint32_t)timeout_ms;
    uint32_t wait   = 0x10000U;

    if (reload > 0x0FFFU)
    {
        reload = 0x0FFFU;
    }

    RCC->CSR |= RCC_CSR_LSION;                                  /* 使能 LSI */
    while (((RCC->CSR & RCC_CSR_LSIRDY) == 0U) && (wait > 0U))
    {
        wait--;                                                 /* 等待 LSI 起振(约 40us) */
    }

    DBGMCU->APB1FZ |= DBGMCU_APB1_FZ_DBG_IWDG_STOP;             /* 调试器暂停 CPU 时冻结看门狗 */

    IWDG->KR  = 0x5555U;                                        /* 允许写 PR/RLR */
    IWDG->PR  = 0x3U;                                           /* /32 -> 1kHz */
    IWDG->RLR = reload;
    wait = 0x10000U;
    while ((IWDG->SR != 0U) && (wait > 0U))
    {
        wait--;                                                 /* 等待参数更新完成 */
    }
    IWDG->KR  = 0xAAAAU;                                        /* 重装计数器 */
    IWDG->KR  = 0xCCCCU;                                        /* 启动 IWDG */
}

/**
 * @brief       喂狗
 * @note        未启动 IWDG 时写 KR 无副作用，可在启动阶段的阻塞等待中调用
 * @param       无
 * @retval      无
 */
void iwdg_feed(void)
{
    IWDG->KR = 0xAAAAU;
}

/* ====================== 故障现场记录(RTC 后备寄存器) ====================== */
#define FAULT_LOG_MAGIC   0x4641554CU       /* "FAUL"：标记后备寄存器中是有效记录 */
#define FAULT_BKP_MAGIC   1U                /* BKP1R：有效标记 */
#define FAULT_BKP_PC      2U                /* BKP2R：故障 PC */
#define FAULT_BKP_LR      3U                /* BKP3R：故障 LR */
#define FAULT_BKP_CFSR    4U                /* BKP4R：SCB->CFSR */
#define FAULT_BKP_HFSR    5U                /* BKP5R：SCB->HFSR */
#define FAULT_BKP_BFAR    6U                /* BKP6R：SCB->BFAR */

/**
 * @brief       保存 HardFault 现场到 RTC 后备寄存器（复位后仍可读取）
 * @note        只做寄存器写、不调用 RTOS API，可在异常处理中安全执行；
 *              使用 BKP1~BKP6，避开 rtc.c 中可能使用的 BKP0(LSE/LSI 标记)
 * @param       pc,lr,cfsr,hfsr : 故障现场
 * @retval      无
 */
void fault_log_save(uint32_t pc, uint32_t lr, uint32_t cfsr, uint32_t hfsr)
{
    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_RCC_RTC_ENABLE();                     /* 后备寄存器访问需要 RTC 时钟 */
    HAL_PWR_EnableBkUpAccess();

    RTC->BKP2R = pc;
    RTC->BKP3R = lr;
    RTC->BKP4R = cfsr;
    RTC->BKP5R = hfsr;
    RTC->BKP6R = SCB->BFAR;
    RTC->BKP1R = FAULT_LOG_MAGIC;       /* 最后写标记，避免记录不完整 */
}

/**
 * @brief       上电打印上次 HardFault 记录（若存在），并清除标记
 * @param       无
 * @retval      无
 */
void fault_log_report(void)
{
    if ((RCC->BDCR & RCC_BDCR_RTCEN) == 0U)     /* RTC 时钟未开时后备寄存器不可访问 */
    {
        return;
    }
    if (RTC->BKP1R != FAULT_LOG_MAGIC)
    {
        return;
    }

    printf("\r\n[FAULT] HardFault recorded in previous run:\r\n");
    printf("  PC  = 0x%08X\r\n", (unsigned int)RTC->BKP2R);
    printf("  LR  = 0x%08X\r\n", (unsigned int)RTC->BKP3R);
    printf("  CFSR= 0x%08X (MMFSR=%02X BFSR=%02X UFSR=%04X)\r\n",
           (unsigned int)RTC->BKP4R,
           (unsigned int)(RTC->BKP4R & 0xFFU),
           (unsigned int)((RTC->BKP4R >> 8) & 0xFFU),
           (unsigned int)((RTC->BKP4R >> 16) & 0xFFFFU));
    printf("  HFSR= 0x%08X\r\n", (unsigned int)RTC->BKP5R);
    printf("  BFAR= 0x%08X\r\n", (unsigned int)RTC->BKP6R);

    __HAL_RCC_PWR_CLK_ENABLE();
    HAL_PWR_EnableBkUpAccess();
    RTC->BKP1R = 0U;                    /* 清除标记，避免重复打印 */
}
