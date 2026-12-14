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
#include "lcd_ui.h"
#include "./SYSTEM/usart/usart.h"
#include "./SYSTEM/delay/delay.h"
#include "./MALLOC/malloc.h"
#include "./BSP/KEY/key.h"
#include "./BSP/GPIO/gpio.h"
#include "rtc.h"
#include "main.h"
#include "gnss_service.h"
#include "gnss_port.h"
#include "uart_router.h"
#include "time_service.h"

#include "lwip_comm.h"
#include "ntp_server.h"
#include "wifi_service.h"
#include "lwipopts.h"

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "freertos_demo.h"

/******************************************************************************************************/
/*FreeRTOS配置：任务优先级/栈大小/队列长度集中定义在 App/app_config.h */
#include "app_config.h"

/* 任务句柄与任务函数声明 */
TaskHandle_t StartTask_Handler;
void start_task(void *pvParameters);

TaskHandle_t LED1Task_Handler;
void led1_task(void *pvParameters);

TaskHandle_t KEYTask_Handler;
void key_task(void *pvParameters);

TaskHandle_t LWIP_Task_Handler;
void lwip_demo_task(void *pvParameters);

TaskHandle_t ParserTask_Handler;
void parser_task(void *pvParameters);

TaskHandle_t DISPLAYTask_Handler;
void display_task(void *pvParameters);

TaskHandle_t SEC_PLUS_TODOTask_Handler;
void sec_plus_todo_task(void *pvParameters);

TaskHandle_t WDGTask_Handler;
void wdg_task(void *pvParameters);

TaskHandle_t PPSTask_Handler;
void pps_task(void *pvParameters);

TaskHandle_t WIFITask_Handler;
void wifi_service_task(void *pvParameters);

QueueHandle_t g_display_queue;     /* 显示消息队列句柄 */

/******************************************************************************************************/
 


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
    uint8_t lwip_rc;
    uint8_t net_ok = 1;
    uint32_t wait_start;

    pvParameters = pvParameters;
    
    g_lwipdev.lwip_display_fn = lcd_ui_net_refresh;

    /* 阶段6：UART 角色自动识别——GNSS/AT 模块插在 USART3 或 USART6 任意一口都能工作。
     * 先探测（~2-5s，结果缓存 BKP，之后 <1.2s），再启动路由任务开始分发字节。 */
    lcd_ui_boot_step(25, "UART: detecting modules...");
#if (APP_UART_AUTODETECT != 0U)
    (void)uart_router_detect();
#endif
    uart_router_start();

    /* 阶段7：日志控制台口自动选择——USART1 恒为基准口；USART3/USART6 中没有模块在位
     * 且 RX 引脚被外部 USB-TTL 驱动的口，也镜像输出日志（插哪口都能看）。 */
    uart_router_log_select();

#if DIAG_BOOT
    log_printf("[BOOT] start_task entered, UI drawn\r\n");
#endif
    lcd_ui_boot_step(30, "Network: init lwIP stack...");
    
    wait_start = HAL_GetTick();
    while ((lwip_rc = lwip_comm_init()) != 0)
    {
        lcd_ui_boot_status("Network: lwIP init failed, retrying...", RED);
        log_printf("[ETH] lwip_comm_init failed rc=%d, retry\r\n", (int)lwip_rc);
        delay_ms(500);
        lcd_ui_boot_status("Network: retrying...", RED);
        delay_ms(500);
        LED1_TOGGLE();
        iwdg_feed();                    /* 若看门狗已启动(上一次运行残留)，等待期间也要喂狗 */

        if ((HAL_GetTick() - wait_start) >= APP_NET_INIT_TIMEOUT_MS)
        {
            net_ok = 0;
            break;
        }
    }
    
#if DIAG_BOOT
    log_printf("[BOOT] lwip_comm_init OK\r\n");
#endif
    lcd_ui_boot_step(55, "Network: waiting PHY link...");

    wait_start = HAL_GetTick();
    while (net_ok && !ethernet_read_phy(PHY_SR))  /* 检查MCU与PHY芯片是否通信成功 */
    {
        log_printf("MCU-PHY communication failed, check wiring or source code!\r\n");
        lcd_ui_boot_status("Network: waiting PHY link...", YELLOW);
        iwdg_feed();

        if ((HAL_GetTick() - wait_start) >= APP_PHY_WAIT_TIMEOUT_MS)
        {
            net_ok = 0;
            break;
        }
        delay_ms(100);
    }
    
#if DIAG_BOOT
    log_printf("[BOOT] PHY ok\r\n");
#endif
#if LWIP_DHCP
    if (net_ok)
    {
        lcd_ui_boot_step(70, "Network: DHCP...");
    }

    wait_start = HAL_GetTick();
    while (net_ok && (g_lwipdev.dhcpstatus != 2) && (g_lwipdev.dhcpstatus != 0XFF))  /* 等待DHCP获取成功/超时溢出 */
    {
        iwdg_feed();
        lcd_ui_boot_status("Network: waiting DHCP address...", YELLOW);
        vTaskDelay(5);

        if ((HAL_GetTick() - wait_start) >= APP_DHCP_WAIT_TIMEOUT_MS)
        {
            net_ok = 0;
            break;
        }
    }
#else   /* 静态 IP：地址已在 lwip_comm_init() 中配置完成，无需等待 */
    if (net_ok)
    {
        lcd_ui_boot_step(70, "Network: static IP ready");
        log_printf("Static IP address:...............%d.%d.%d.%d\r\n",
                   g_lwipdev.ip[0], g_lwipdev.ip[1], g_lwipdev.ip[2], g_lwipdev.ip[3]);
    }
#endif

    if (net_ok == 0U)
    {
        /* Top16 #13：网络起不来时不再死等，降级继续（LCD/GNSS/WiFi/看门狗仍工作） */
        log_printf("[FATAL] network init timeout, continue without Ethernet NTP\r\n");
        lcd_ui_boot_status("NET FAULT: no Ethernet NTP", RED);
    }


    
#if DIAG_BOOT
    log_printf("[BOOT] DHCP state=%d\r\n", (int)g_lwipdev.dhcpstatus);
#endif

    lcd_ui_boot_step(85, "Creating tasks...");

    taskENTER_CRITICAL();           /* 进入临界区 */
    
    g_display_queue = xQueueCreate(DISPLAYMSG_Q_NUM, DISPLAY_MSG_LEN);      /* 创建消息Message_Queue,队列项长度是200长度 */
    
		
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
	
    /* 创建lwIP任务：网络初始化超时（#13）时跳过，避免 NTP 服务在无网络时反复失败 */
    if (net_ok != 0U)
    {
        xTaskCreate((TaskFunction_t )lwip_demo_task,
                    (const char*    )"lwip_demo_task",
                    (uint16_t       )LWIP_DMEO_STK_SIZE,
                    (void*          )NULL,
                    (UBaseType_t    )LWIP_DMEO_TASK_PRIO,
                    (TaskHandle_t*  )&LWIP_Task_Handler);
    }

	/* WiFi 授时任务：ESP-AT SoftAP + UDP 123（第二条授时通道） */
    xTaskCreate((TaskFunction_t )wifi_service_task,
                (const char*    )"wifi_task",
                (uint16_t       )WIFI_TASK_STK_SIZE,
                (void*          )NULL,
                (UBaseType_t    )WIFI_TASK_PRIO,
                (TaskHandle_t*  )&WIFITask_Handler);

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

    /* PPS 校准任务：接收 PPS 通知后完成相位校准（HAL 调用移出 ISR，#6） */
    xTaskCreate((TaskFunction_t )pps_task,
                (const char*    )"pps_task",
                (uint16_t       )PPS_STK_SIZE,
                (void*          )NULL,
                (UBaseType_t    )PPS_TASK_PRIO,
                (TaskHandle_t*  )&PPSTask_Handler);
    pps_set_notify_task(PPSTask_Handler);

    /* 看门狗喂狗任务：所有业务任务创建完成后再启动 IWDG（启动阶段存在阻塞等待，不能提前开） */
    xTaskCreate((TaskFunction_t )wdg_task,
                (const char*    )"wdg_task",
                (uint16_t       )WDG_STK_SIZE,
                (void*          )NULL,
                (UBaseType_t    )WDG_TASK_PRIO,
                (TaskHandle_t*  )&WDGTask_Handler);

    iwdg_feed();
    iwdg_init(APP_WDG_TIMEOUT_MS);      /* 启动独立看门狗，超时未喂狗则复位 */

#if DIAG_BOOT
    log_printf("[BOOT] tasks created, wdg started\r\n");
#endif
    taskEXIT_CRITICAL();            /* 先退出临界区，避免整屏绘制长时间关中断 */

    lcd_ui_boot_step(100, "Entering main UI...");
    lcd_ui_init();                  /* 切换到仪表盘主界面 */
    lcd_ui_update();

    vTaskDelete(StartTask_Handler); /* 删除开始任务 */
    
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

    while (1)
    {
        if (sec_plus_flg)
        {
            ts_poll();                       /* 1Hz 巡检：失锁/恢复判定（#11 阶段 A） */
            lcd_ui_update();                 /* 刷新 LCD 仪表盘 */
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

    char     frame[GPS_BUFFER_LENGTH];  /* 帧副本：由 gnss_port_read_frame() 在临界区内拷贝(Top16 #9) */
    uint16_t len;
    uint16_t wait_cnt = 0;          /* 等待 RMC 的日志计数（与 LED 计数分开） */
    uint8_t  times = 0;
    uint8_t  first_sync = 0;
    uint32_t last_frame_tick = HAL_GetTick();   /* 最近一次收到帧的时刻（降噪用） */

    clear_struct();
#if DIAG_BOOT
    log_printf("[BOOT] parser_task entered\r\n");
#endif


    while (1)
    {
        /* 1) 端口层在临界区内完成「读标志 + 拷贝 + 清标志」：关中断 < 50us，避免与 ISR 抢缓冲 */
        len = gnss_port_read_frame(frame, (uint16_t)sizeof(frame));

        if (len > 0U)                          /* 收到完整的一帧 */
        {
            last_frame_tick = HAL_GetTick();   /* 有帧就刷新“静默”计时 */
            if (isGNRMCValid(frame) != 0)
            {
                Save_Data.isGetData = true;
                Save_Data.isUsefull = true;

                memcpy(Save_Data.GPS_Buffer, frame, len);
                Save_Data.GPS_Buffer[len] = '\0';
                uint32_t rtc_sec_before = g_time.timeStamp;  /* 解析前 RTC 秒，用于偏差评估(#11 阶段 B) */
                parseGpsBuffer();

                if (first_sync == 0)           /* 仅首次授时：初始化 RTC、配置 1Hz 唤醒、唤醒显示任务 */
                {
                    first_sync = 1;
                    printGpsBuffer();
                    rtc_init();                        /* RTC 硬件初始化（不再依赖 GNSS 全局） */
                    rtc_set_utc_unix(g_gnss_unix_sec); /* 阶段 2：本帧 UTC 写入 RTC，并置 g_rtc_time_valid */
                    rtc_set_wakeup(RTC_WAKEUPCLOCK_CK_SPRE_16BITS, 0);
                    pps_enable();          /* RTC 已初始化完成，才允许 PPS 中断 */
                    LED0(1);
                    vTaskResume(SEC_PLUS_TODOTask_Handler);
                    vTaskResume(LED1Task_Handler);
                    log_printf("GNRMC Recived! (first sync)\r\n");
                }

                ts_on_gnss_frame(rtc_sec_before); /* 时间服务：状态机 + 偏差评估 / step / slew */
                lcd_ui_update();                  /* 首次同步前也刷新 UI 状态 */
            }
            else
            {
                times++;
                if (times >= 10U)              /* 限频打印，避免坏帧刷屏 */
                {
                    log_printf("GNRMC Invalid!\r\n");
                    times = 0;
                }
            }
        }
        else
        {
            times++;
            wait_cnt++;
            /* 降噪：仅在 3 s 没有收到任何帧（链路/模块异常）时提示，且约 10 s 一条；
             * 1 Hz 数据下“每秒一条 RMC Waiting”属于正常轮询，不再刷屏 */
            if (((HAL_GetTick() - last_frame_tick) >= 3000U) && ((wait_cnt % 1000U) == 0U))
            {
                log_printf("RMC Waiting...\r\n");
            }
            if ((times % 50U) == 0U)
            {
                LED0_TOGGLE();                 /* 等待期间闪烁 LED，提示系统运行 */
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
        if (g_display_queue != NULL)
        {
            /* 多分配 1 字节用于强制补 '\0'：队列项按 DISPLAY_MSG_LEN 字节整块拷贝，
             * 拷满时没有结束符，直接交给 lcd_show_string 会越界读（P2-1） */
            buffer = mymalloc(SRAMIN, DISPLAY_MSG_LEN + 1);

            if (buffer == NULL)                 /* 内存池耗尽时不要 memcpy/显示，稍后重试 */
            {
                vTaskDelay(100);
                continue;
            }

            memset(buffer, 0, DISPLAY_MSG_LEN + 1);     /* 清除缓冲区 */

            if (xQueueReceive(g_display_queue, buffer, portMAX_DELAY))
            {
                buffer[DISPLAY_MSG_LEN] = '\0';         /* 强制字符串结尾，保证不越界 */

                lcd_ui_update_rx((char *)buffer);   /* RX 区只显示最新 1 行 */
            }

            myfree(SRAMIN, buffer);             /* 释放内存 */
        }

        vTaskDelay(5);
    }
}

/**
 * @brief       非 NTP 数据回调：把客户端发来的原始数据写入显示队列
 * @param       data : 数据指针
 * @param       len  : 数据长度（队列项固定 200 字节，由显示任务按字符串处理）
 * @retval      无
 */
static void ntp_rx_to_display(const uint8_t *data, uint16_t len)
{
    (void)len;
    xQueueSend(g_display_queue, data, 0);
}

/**
 * @brief       lwIP运行例程（NTP 服务）
 * @param       pvParameters : 传入参数(未用到)
 * @retval      无
 */
void lwip_demo_task(void *pvParameters)
{
    pvParameters = pvParameters;

    ntp_server_set_client_cb(lcd_ui_set_ntp_client);   /* NTP 客户端信息 → LCD */
    ntp_server_set_rx_cb(ntp_rx_to_display);           /* 非 NTP 数据 → 显示队列 */

    ntp_server_run();       /* NTP 服务主循环（阻塞，不返回） */
    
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

/**
 * @brief       看门狗喂狗任务
 * @param       pvParameters : 传入参数(未用到)
 * @retval      无
 */
void wdg_task(void *pvParameters)
{
    pvParameters = pvParameters;

    while (1)
    {
        iwdg_feed();                        /* 喂狗 */
        vTaskDelay(pdMS_TO_TICKS(200));     /* 每 200ms 喂一次，超时 2s */
    }
}

/* ===================== FreeRTOS 钩子函数(异常保护) ===================== */
/**
 * @brief       栈溢出钩子（configCHECK_FOR_STACK_OVERFLOW = 2）
 * @note        由 FreeRTOS 在任务切换时检测到栈溢出后调用，属于致命错误，
 *              打印任务名后停机（此时不宜再依赖堆或调度器）
 * @param       xTask,pcTaskName : 溢出任务句柄与任务名
 * @retval      无
 */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    (void)xTask;

    taskDISABLE_INTERRUPTS();
    printf("\r\n[FATAL] stack overflow in task: %s\r\n", (pcTaskName != NULL) ? pcTaskName : "?");
    LED1_TOGGLE();
    for (;;) { }
}

/**
 * @brief       FreeRTOS 堆申请失败钩子（configUSE_MALLOC_FAILED_HOOK = 1）
 * @param       无
 * @retval      无
 */
void vApplicationMallocFailedHook(void)
{
    taskDISABLE_INTERRUPTS();
    printf("\r\n[FATAL] FreeRTOS malloc failed: heap exhausted\r\n");
    LED1_TOGGLE();
    for (;;) { }
}

/**
 * @brief       PPS 校准任务（#6：HAL 调用从 ISR 移到这里）
 * @param       pvParameters : 传入参数(未用到)
 * @retval      无
 */
void pps_task(void *pvParameters)
{
    pvParameters = pvParameters;

    while (1)
    {
        uint32_t ssr;

        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);   /* 等待 PPS 中断通知 */

        ssr = pps_last_ssr();                      /* PPS 时刻的 SubSeconds 快照 */
        LED0_TOGGLE();                             /* PPS 指示（原在 ISR 中） */
        g_time.timeStamp_ref = g_time.timeStamp;   /* PPS 即秒边界：刷新 NTP 参考时间(P2-5) */

        if (ts_slew_active() == 0)                 /* slewing 期间不锁相位(#11 阶段 B) */
        {
            if (ssr > 512U)
            {
                HAL_RTCEx_SetSynchroShift(&g_rtc_handle, RTC_SHIFTADD1S_RESET, 1024U - ssr);
            }
            else
            {
                HAL_RTCEx_SetSynchroShift(&g_rtc_handle, RTC_SHIFTADD1S_SET, 0U);
                HAL_RTCEx_SetSynchroShift(&g_rtc_handle, RTC_SHIFTADD1S_RESET, ssr);
            }
        }
    }
}
