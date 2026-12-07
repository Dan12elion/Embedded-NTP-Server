/**
 ****************************************************************************************************
 * @file        freertos_demo.c
 * @author      正点原子团队(ALIENTEK)
 * @version     V1.0
 * @date        2022-01-11
 * @brief       lwIP SOCKET UDP 实验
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
 ****************************************************************************************************
 */
 


#include "stdio.h"
#include "string.h"
#include "ctype.h"

#include "./BSP/LED/led.h"
#include "./BSP/LCD/lcd.h"
#include "./SYSTEM/usart/usart.h"
#include "./SYSTEM/delay/delay.h"
#include "./MALLOC/malloc.h"
#include "./BSP/KEY/key.h"
#include "rtc.h"
#include "gnss.h"

#include "lwip_comm.h"
#include "lwip_demo.h"
#include "lwipopts.h"

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "freertos_demo.h"

/******************************************************************************************************/
/*FreeRTOS配置*/

/* START_TASK 任务 配置
 * 包括: 任务句柄 任务优先级 堆栈大小 创建任务
 */
#define START_TASK_PRIO         5           /* 任务优先级 */
#define START_STK_SIZE          128         /* 任务堆栈大小 */
TaskHandle_t StartTask_Handler;             /* 任务句柄 */
void start_task(void *pvParameters);        /* 任务函数 */

/* LED1_TASK 任务 配置
 * 包括: 任务句柄 任务优先级 堆栈大小 创建任务
 */
#define LED1_TASK_PRIO           10          /* 任务优先级 */
#define LED1_STK_SIZE            128         /* 任务堆栈大小 */
TaskHandle_t LED1Task_Handler;               /* 任务句柄 */
void led1_task(void *pvParameters);          /* 任务函数 */

/* LED0_TASK 任务 配置
 * 包括: 任务句柄 任务优先级 堆栈大小 创建任务
 */
#define LED0_TASK_PRIO           10          /* 任务优先级 */
#define LED0_STK_SIZE            128         /* 任务堆栈大小 */
TaskHandle_t LED0Task_Handler;               /* 任务句柄 */
void led0_task(void *pvParameters);          /* 任务函数 */

/* KEY_TASK 任务 配置
 * 包括: 任务句柄 任务优先级 堆栈大小 创建任务
 */
#define KEY_TASK_PRIO           11          /* 任务优先级 */
#define KEY_STK_SIZE            128         /* 任务堆栈大小 */
TaskHandle_t KEYTask_Handler;               /* 任务句柄 */
void key_task(void *pvParameters);          /* 任务函数 */

/* LWIP_DEMO 任务 配置
 * 包括: 任务句柄 任务优先级 堆栈大小 创建任务
 */
#define LWIP_DMEO_TASK_PRIO     11          /* 任务优先级 */
#define LWIP_DMEO_STK_SIZE      1024        /* 任务堆栈大小 */
TaskHandle_t LWIP_Task_Handler;             /* 任务句柄 */
void lwip_demo_task(void *pvParameters);    /* 任务函数 */


/* PARSER_TASK 任务 配置
 * 包括: 任务句柄 任务优先级 堆栈大小 创建任务
 */
#define PARSER_TASK_PRIO         11           /* 任务优先级 */
#define PARSER_STK_SIZE          512         /* 任务堆栈大小 */
TaskHandle_t ParserTask_Handler;             /* 任务句柄 */
void parser_task(void *pvParameters);        /* 任务函数 */

/* DISPLAY_TASK 任务 配置
 * 包括: 任务句柄 任务优先级 堆栈大小 创建任务
 */
#define DISPLAY_TASK_PRIO       12          /* 任务优先级 */
#define DISPLAY_STK_SIZE        258         /* 任务堆栈大小 */
TaskHandle_t DISPLAYTask_Handler;           /* 任务句柄 */
void display_task(void *pvParameters);      /* 任务函数 */

/* sec_plus_todo 任务 配置
 * 包括: 任务句柄 任务优先级 堆栈大小 创建任务
 */
 
#define SEC_PLUS_TODO_TASK_PRIO       11          /* 任务优先级 */
#define SEC_PLUS_TODO_STK_SIZE        256         /* 任务堆栈大小 */
TaskHandle_t SEC_PLUS_TODOTask_Handler;           /* 任务句柄 */
void sec_plus_todo_task(void *pvParameters);      /* 任务函数 */


/* DISPLAY_TASK 任务 配置
 * 包括: 任务句柄 任务优先级 堆栈大小 创建任务
 */
#define ADJUST_TASK_PRIO       12          /* 任务优先级 */
#define ADJUST_STK_SIZE        128         /* 任务堆栈大小 */
TaskHandle_t ADJUSTTask_Handler;           /* 任务句柄 */
void adjust_task(void *pvParameters);      /* 任务函数 */

/* 显示消息队列的数量 */
#define DISPLAYMSG_Q_NUM    20   /* 显示消息队列的数量 */
QueueHandle_t g_display_queue;     /* 显示消息队列句柄 */

/******************************************************************************************************/
 

/**
 * @breif       加载UI
 * @param       mode :  bit0:0,不加载;1,加载前半部分UI
 *                      bit1:0,不加载;1,加载后半部分UI
 * @retval      无
 */
void lwip_test_ui(uint8_t mode)
{
    uint8_t speed;
    uint8_t buf[30];
	
    if (mode & 1<< 0)
    {
        lcd_show_string(6, 10, lcddev.width, 32, 32, "lwIP NTP Server", DARKBLUE);
        lcd_show_string(6, 40, lcddev.width, 24, 24, "STM32F407ZGT6", DARKBLUE);
        lcd_show_string(6, 70, 200, 16, 16, "ATOM@ALIENTEK", DARKBLUE);
    }
    
    if (mode & 1 << 1)
    {
        lcd_show_string(5, 170, 200, 16, 16, "lwIP Init Successed", MAGENTA);
        
        if (g_lwipdev.dhcpstatus == 2)
        {
            sprintf((char*)buf,"DHCP IP:%d.%d.%d.%d Port:123",g_lwipdev.ip[0],g_lwipdev.ip[1],g_lwipdev.ip[2],g_lwipdev.ip[3]);     /* 显示动态IP地址 */
        }
        else
        {
            sprintf((char*)buf,"Static IP:%d.%d.%d.%d Port:123",g_lwipdev.ip[0],g_lwipdev.ip[1],g_lwipdev.ip[2],g_lwipdev.ip[3]);    /* 打印静态IP地址 */
        }
        
        lcd_show_string(5, 190, lcddev.width, 16, 16, (char*)buf, MAGENTA);
        
        speed = ethernet_chip_get_speed();      /* 得到网速 */
        
        if (speed)
        {
            lcd_show_string(5, 210, 200, 16, 16, "Ethernet Speed:100M", MAGENTA);
        }
        else
        {
            lcd_show_string(5, 210, 200, 16, 16, "Ethernet Speed:10M", MAGENTA);
        }
        	
//        lcd_show_string(5, 170, 200, 16, 16, "KEY0:Send data", MAGENTA);
		
        lcd_show_string(5, 250, lcddev.width - 30, lcddev.height - 190, 16, "Receive Data:", BLUE); /* 提示消息 */
    }
}

/**
 * @breif       freertos_demo
 * @param       无
 * @retval      无
 */
void freertos_demo(void)
{
    /* start_task任务 */
    xTaskCreate((TaskFunction_t )start_task,
                (const char *   )"start_task",
                (uint16_t       )START_STK_SIZE,
                (void *         )NULL,
                (UBaseType_t    )START_TASK_PRIO,
                (TaskHandle_t * )&StartTask_Handler);

    vTaskStartScheduler(); /* 开启任务调度 */
}

/**
 * @brief       start_task
 * @param       pvParameters : 传入参数(未用到)
 * @retval      无
 */
void start_task(void *pvParameters)
{
    pvParameters = pvParameters;
    
    g_lwipdev.lwip_display_fn = lwip_test_ui;
    
    lwip_test_ui(1);    /* 加载后前部分UI */
    
    while (lwip_comm_init() != 0)
    {
        lcd_show_string(30, 110, 200, 16, 16, "lwIP Init failed!!", RED);
        delay_ms(500);
        lcd_fill(30, 50, 200 + 30, 50 + 16, WHITE);
        lcd_show_string(30, 110, 200, 16, 16, "Retrying...       ", RED);
        delay_ms(500);
        LED1_TOGGLE();
    }
    
    while (!ethernet_read_phy(PHY_SR))  /* 检查MCU与PHY芯片是否通信成功 */
    {
        printf("MCU与PHY芯片通信失败，请检查电路或者源码！！！！\r\n");
    }
    
    while ((g_lwipdev.dhcpstatus != 2)&&(g_lwipdev.dhcpstatus != 0XFF))  /* 等待DHCP获取成功/超时溢出 */
    {
        vTaskDelay(5);
    }
    

    
    taskENTER_CRITICAL();           /* 进入临界区 */
    
    g_display_queue = xQueueCreate(DISPLAYMSG_Q_NUM,200);      /* 创建消息Message_Queue,队列项长度是200长度 */
    
		
	/* LED1_NTP运行指示任务 */
	xTaskCreate((TaskFunction_t )led1_task,
				(const char*    )"led1_task",
				(uint16_t       )LED1_STK_SIZE,
				(void*          )NULL,
				(UBaseType_t    )LED1_TASK_PRIO,
				(TaskHandle_t*  )&LED1Task_Handler);				
				
	/* 创建parser任务 */
    xTaskCreate((TaskFunction_t )parser_task,
                (const char*    )"parser_task",
                (uint16_t       )PARSER_STK_SIZE, 
                (void*          )NULL,
                (UBaseType_t    )PARSER_TASK_PRIO,
                (TaskHandle_t*  )&ParserTask_Handler);
				
	/* 创建sec_todo任务 */
    xTaskCreate((TaskFunction_t )sec_plus_todo_task,
                (const char*    )"sec_plus_todo_task",
                (uint16_t       )SEC_PLUS_TODO_STK_SIZE, 
                (void*          )NULL,
                (UBaseType_t    )SEC_PLUS_TODO_TASK_PRIO,
                (TaskHandle_t*  )&SEC_PLUS_TODOTask_Handler);
	
    /* 创建lwIP任务 */
    xTaskCreate((TaskFunction_t )lwip_demo_task,
                (const char*    )"lwip_demo_task",
                (uint16_t       )LWIP_DMEO_STK_SIZE, 
                (void*          )NULL,
                (UBaseType_t    )LWIP_DMEO_TASK_PRIO,
                (TaskHandle_t*  )&LWIP_Task_Handler);

	/* key任务 */
    xTaskCreate((TaskFunction_t )key_task,
                (const char *   )"key_task",
                (uint16_t       )KEY_STK_SIZE,
                (void *         )NULL,
                (UBaseType_t    )KEY_TASK_PRIO,
                (TaskHandle_t * )&KEYTask_Handler);
				
    /* 显示任务 */
    xTaskCreate((TaskFunction_t )display_task,
                (const char*    )"display_task",
                (uint16_t       )DISPLAY_STK_SIZE,
                (void*          )NULL,
                (UBaseType_t    )DISPLAY_TASK_PRIO,
                (TaskHandle_t*  )&DISPLAYTask_Handler);

    vTaskDelete(StartTask_Handler); /* 删除开始任务 */
    taskEXIT_CRITICAL();            /* 退出临界区 */
    
}

/**
 * @brief       秒增加处理
 * @param       pvParameters : 传入参数(未用到)
 * @retval      无
 */
void sec_plus_todo_task(void *pvParameters)
{
    pvParameters = pvParameters;
	
	vTaskSuspend(SEC_PLUS_TODOTask_Handler);
	
	uint8_t tbuf[40];
	
    while (1)
    {	
		if(sec_plus_flg)
		{
			rtc_get_time(&g_time.hour, &g_time.minute, &g_time.second, &g_time.AMorPM);
			rtc_get_date(&g_time.year, &g_time.month, &g_time.day, &g_time.week);
			
			sprintf((char *)tbuf, "Time:%02d:%02d:%02d", g_time.hour, g_time.minute, g_time.second);
			lcd_show_string(5, 130, 210, 16, 16, (char*)tbuf, RED);
			sprintf((char *)tbuf, "Date:20%02d-%02d-%02d", g_time.year, g_time.month, g_time.day);
			lcd_show_string(5, 150, 210, 16, 16, (char*)tbuf, RED);
				
			generate_rmc(rmc_buffer, 
						 sizeof(rmc_buffer), 
						 g_time, 
						 Save_Data); 
						 
			sec_plus_flg = 0;			 
			
		}

		vTaskDelay(5);
    }
}


/**
 * @brief       解析任务
 * @param       pvParameters : 传入参数(未用到)
 * @retval      无
 */

void parser_task(void *pvParameters)
{
    pvParameters = pvParameters;
   
	uint8_t len, times;
	
	clrStruct();
	
	lcd_show_string(6, 110, 200, 16, 16, "GNRMC Wating!", RED);
	
    while (1)
    {
		
		if (g_usart3_rx_sta & 0x8000)         /* 接收到了数据? */
		{
			len = g_usart3_rx_sta & 0x3fff;  /* 得到此次接收到的数据长度 */
			
//			printf("\r\nreceived:\r\n");
			/* 发送接收到的数据 */
//			HAL_UART_Transmit(&g_uart3_handle, (uint8_t*)g_usart3_rx_buf, len, 1000); 
			
			 /* 等待发送结束 */		
//			while(__HAL_UART_GET_FLAG(&g_uart3_handle, UART_FLAG_TC)!=SET);          
//			printf("\r\n\r\n");             /* 插入换行 */
			g_usart3_rx_sta = 0;
						
			if(isGNRMCValid((char *)g_usart3_rx_buf)) 				/* 判断完整与可用 */
			{		

				printf("GNRMC Recived!\r\n");
				Save_Data.isGetData = true;
				Save_Data.isUsefull = true;
				
				memcpy(Save_Data.GPS_Buffer, g_usart3_rx_buf, len);		
				parseGpsBuffer();
				
				lcd_show_string(6, 110, 200, 16, 16, "GNRMC Parsered!", GREEN);	
				
				rtc_init();
				rtc_set_wakeup(RTC_WAKEUPCLOCK_CK_SPRE_16BITS, 0);  /* 配置WAKE UP中断,1秒钟中断一次 */
				
				LED0(1); 				
				
//				vTaskSuspend(ParserTask_Handler);
				vTaskResume(SEC_PLUS_TODOTask_Handler);				   
				vTaskResume(LED1Task_Handler);
				vTaskDelete(ParserTask_Handler); 					/* 删除开始任务 */	
			}
			else
			{
				lcd_show_string(6, 110, 200, 16, 16, "GNRMC Invalid! waiting……", RED);
				printf("GNRMC Invalid!\r\n");
				
			}
		}
		
		else
		{
				times++;
						
				if (times % 250 == 0) 
					printf("RMC Wating……\r\n");

				if (times % 50  == 0) 	
				{	
					LED0_TOGGLE(); 			/* 闪烁LED,提示系统正在运行. */
					times = 0;
				}

		}
        vTaskDelay(10);
    }
}


/**
 * @brief       显示任务
 * @param       pvParameters : 传入参数(未用到)
 * @retval      无
 */
void display_task(void *pvParameters)
{
    pvParameters = pvParameters;
    uint8_t *buffer;
  
    while (1)
    {
        buffer = mymalloc(SRAMIN,200);
        
        if(g_display_queue != NULL)
        {
            memset(buffer,0,200);       /* 清除缓冲区 */
            
            if (xQueueReceive(g_display_queue,buffer,portMAX_DELAY))
            {
                lcd_fill(30, 270, lcddev.width - 1, lcddev.height - 1, WHITE); /* 清上一次数据 */
                /* 显示接收到的数据 */
                lcd_show_string(30, 280, lcddev.width - 30, lcddev.height - 230, 16, (char *)buffer, RED); 
            }
        }
        
        myfree(SRAMIN,buffer);          /*释放内存 */

        vTaskDelay(5);
    }
}

/**
 * @brief       lwIP运行例程
 * @param       pvParameters : 传入参数(未用到)
 * @retval      无
 */
void lwip_demo_task(void *pvParameters)
{
    pvParameters = pvParameters;

    lwip_demo();            /* lwip测试代码 */
    
    while (1)
    {
        vTaskDelay(5);
    }
}

/**
 * @brief       key_task
 * @param       pvParameters : 传入参数(未用到)
 * @retval      无
 */
void key_task(void *pvParameters)
{
    pvParameters = pvParameters;
    
    uint8_t key;
  
    while (1)
    {
        key = key_scan(0);

        if (WKUP_PRES ==key)
        {
            //g_lwip_send_flag |= LWIP_SEND_DATA; /* 标记LWIP有数据要发送 */
//			vTaskSuspend(SEC_PLUS_TODOTask_Handler);
//			vTaskResume(ParserTask_Handler);
			
        }
        
        vTaskDelay(10);
    }
}

/**
 * @brief       系统再运行
 * @param       pvParameters : 传入参数(未用到)
 * @retval      无
 */
void led1_task(void *pvParameters)
{
    pvParameters = pvParameters;
	
	vTaskSuspend(LED1Task_Handler);
	
    while (1)
    {
        LED1_TOGGLE();
        vTaskDelay(500);
    }
}

/**
 * @brief       消息提示
 * @param       pvParameters : 传入参数(未用到)
 * @retval      无
 */
void led0_task(void *pvParameters)
{
    pvParameters = pvParameters;
	
	vTaskSuspend(LED0Task_Handler);
	LED0(1);
    while (1)
    {
		for(int i=0; i<4; i++)
		{
			LED0_TOGGLE();
			vTaskDelay(250);
		}
		vTaskSuspend(LED0Task_Handler);
    }
}

/**
 * @brief       校准使劲按
 * @param       pvParameters : 传入参数(未用到)
 * @retval      无
 */
void adjust_task(void *pvParameters)
{
    pvParameters = pvParameters;
	
	vTaskSuspend(ADJUSTTask_Handler);
	
    while (1)
    {
		
		
		rtc_get_subsec(&subsectik_rx);
		HAL_RTCEx_SetSynchroShift(RTC_HandleTypeDef* hrtc, uint32_t ShiftAdd1S, uint32_t ShiftSubFS)；
		vTaskSuspend(ADJUSTTask_Handler);
    }
}