/**
  ******************************************************************************
  * @file    Templates/Src/stm32f4xx_it.c 
  * @author  MCD Application Team
  * @brief   Main Interrupt Service Routines.
  *          This file provides template for all exceptions handler and 
  *          peripherals interrupt service routine.
  ******************************************************************************
  * @attention
  *
  * <h2><center>&copy; Copyright (c) 2017 STMicroelectronics.
  * All rights reserved.</center></h2>
  *
  * This software component is licensed by ST under BSD 3-Clause license,
  * the "License"; You may not use this file except in compliance with the
  * License. You may obtain a copy of the License at:
  *                        opensource.org/licenses/BSD-3-Clause
  *
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "stm32f4xx_it.h"
#include "stm32f4xx_hal.h"
#include "./SYSTEM/sys/sys.h"
#include "stdio.h"
#include "./BSP/GPIO/gpio.h"
/** @addtogroup STM32F4xx_HAL_Examples
  * @{
  */

/** @addtogroup Templates
  * @{
  */

/* Private typedef -----------------------------------------------------------*/
/* Private define ------------------------------------------------------------*/
/* Private macro -------------------------------------------------------------*/
/* Private variables ---------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/
/* Private functions ---------------------------------------------------------*/

/******************************************************************************/
/*            Cortex-M4 Processor Exceptions Handlers                         */
/******************************************************************************/

/**
  * @brief   This function handles NMI exception.
  * @param  None
  * @retval None
  */
void NMI_Handler(void)
{
}

/**
  * @brief  This function handles Hard Fault exception.
  * @param  None
  * @retval None
  */
/* HardFault 现场处理：由下面的汇编入口传入出错时的栈指针与 EXC_RETURN */
void hard_fault_handler_c(uint32_t *sp, uint32_t exc_return)
{
  uint32_t pc   = sp[6];        /* 出错指令地址 */
  uint32_t lr   = sp[5];        /* 出错前的 LR */
  uint32_t cfsr = SCB->CFSR;
  uint32_t hfsr = SCB->HFSR;

  fault_log_save(pc, lr, cfsr, hfsr);               /* 先存后备寄存器，复位后仍可查 */

  if ((USART1->CR1 & USART_CR1_UE) != 0U)           /* 串口未初始化时不打印，避免死等 */
  {
    printf("\r\n[HARDFAULT] PC=0x%08X LR=0x%08X CFSR=0x%08X HFSR=0x%08X EXC_RET=0x%08X\r\n",
           (unsigned int)pc, (unsigned int)lr, (unsigned int)cfsr,
           (unsigned int)hfsr, (unsigned int)exc_return);
  }

  IWDG->KR = 0xAAAAU;                               /* 重装看门狗，尽量留出复位时间 */
  NVIC_SystemReset();                               /* 复位恢复；下次上电会打印记录 */
  for (;;) { }
}

/**
 * @brief   HardFault 入口（AC5 嵌入汇编）
 * @note    异常进入时 LR 为 EXC_RETURN：bit2=0 表示使用 MSP，=1 表示使用 PSP；
 *          把对应栈指针与该值传给 C 处理函数
 * @param   None
 * @retval  None
 */
__asm void HardFault_Handler(void)
{
    IMPORT hard_fault_handler_c
    TST     LR, #4
    ITE     EQ
    MRSEQ   R0, MSP
    MRSNE   R0, PSP
    MOV     R1, LR
    B       hard_fault_handler_c
}

/**
  * @brief  This function handles Memory Manage exception.
  * @param  None
  * @retval None
  */
void MemManage_Handler(void)
{
  /* Go to infinite loop when Memory Manage exception occurs */
  while (1)
  {
  }
}

/**
  * @brief  This function handles Bus Fault exception.
  * @param  None
  * @retval None
  */
void BusFault_Handler(void)
{
  /* Go to infinite loop when Bus Fault exception occurs */
  while (1)
  {
  }
}

/**
  * @brief  This function handles Usage Fault exception.
  * @param  None
  * @retval None
  */
void UsageFault_Handler(void)
{
  /* Go to infinite loop when Usage Fault exception occurs */
  while (1)
  {
  }
}

#if !SYS_SUPPORT_OS /* 使用OS */
/**
  * @brief  This function handles SVCall exception.
  * @param  None
  * @retval None
  */
void SVC_Handler(void)
{
}
#endif
/**
  * @brief  This function handles Debug Monitor exception.
  * @param  None
  * @retval None
  */
void DebugMon_Handler(void)
{
}

#if !SYS_SUPPORT_OS /* 使用OS */
/**
  * @brief  This function handles PendSVC exception.
  * @param  None
  * @retval None
  */
void PendSV_Handler(void)
{
}

/**
  * @brief  This function handles SysTick Handler.
  * @param  None
  * @retval None
  */
void SysTick_Handler(void)
{
  HAL_IncTick();
}
#endif

/******************************************************************************/
/*                 STM32F4xx Peripherals Interrupt Handlers                   */
/*  Add here the Interrupt Handler for the used peripheral(s) (PPP), for the  */
/*  available peripheral interrupt handler's name please refer to the startup */
/*  file (startup_stm32f4xx.s).                                               */
/******************************************************************************/

/**
  * @brief  This function handles PPP interrupt request.
  * @param  None
  * @retval None
  */
/*void PPP_IRQHandler(void)
{
}*/


/**
  * @}
  */ 

/**
  * @}
  */

/************************ (C) COPYRIGHT STMicroelectronics *****END OF FILE****/
