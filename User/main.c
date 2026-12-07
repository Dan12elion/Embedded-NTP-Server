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
#include "./USMART/usmart.h"
#include "./MALLOC/malloc.h"

#include "rtc.h"
#include "freertos_demo.h"


int main(void)
{
    HAL_Init();                         /* 初始化HAL库 */
    sys_stm32_clock_init(336, 8, 2, 7); /* 设置时钟,168Mhz */
    delay_init(168);                    /* 延时初始化 */
    GPIO_Init();
	MX_TIM2_Init();
	usart1_init(115200); 				/* 串口初始化为115200 */
	usart3_init(9600); 					/* 串口初始化为115200 */
	led_init();                         /* 初始化LED */
	lcd_init();                         /* 初始化LCD */
	key_init();                         /* 初始化按键 */
	sram_init();                        /* SRAM初始化 */
 //  usmart_dev.init(84);                /* 初始化USMART */   
    my_mem_init(SRAMIN);                /* 初始化内部SRAM内存池 */
    my_mem_init(SRAMEX);                /* 初始化外部SRAM内存池 */
    my_mem_init(SRAMCCM);               /* 初始化内部CCM内存池 */
	
	freertos_demo();                    /* 创建lwIP的任务函数 */				 
}
