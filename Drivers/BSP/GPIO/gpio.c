#include "./BSP/TIMER/btim.h"
#include "./BSP/GPIO/gpio.h"
#include "./BSP/LED/led.h"
#include "rtc.h"

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

extern TaskHandle_t LED1Task_Handler, LED0Task_Handler; 
GPIO_InitTypeDef GPIO_InitStruct = {0};
uint32_t rtc_tik;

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
  HAL_NVIC_SetPriority(EXTI15_10_IRQn, 1, 0);
  HAL_NVIC_EnableIRQ(EXTI15_10_IRQn);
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
		LED0_TOGGLE();
		rtc_get_subsec(&rtc_tik);
		if(rtc_tik > 512)
			HAL_RTCEx_SetSynchroShift(&g_rtc_handle, RTC_SHIFTADD1S_RESET, 1024 - rtc_tik);
		if(rtc_tik <= 512)
		{	
			HAL_RTCEx_SetSynchroShift(&g_rtc_handle, RTC_SHIFTADD1S_SET, 0);
			HAL_RTCEx_SetSynchroShift(&g_rtc_handle, RTC_SHIFTADD1S_RESET, rtc_tik);
		}
//		__HAL_TIM_SET_COUNTER(&htim2, 0);
	}
}

TIM_HandleTypeDef htim2;

void MX_TIM2_Init(void) {
  htim2.Instance = TIM2;
  htim2.Init.Prescaler = 839;     // 84MHz / 8400 = 10 kHz
  htim2.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim2.Init.Period = 99;        // 99 counts = 1ms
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