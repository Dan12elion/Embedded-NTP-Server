#include <stdint.h>
#include <stdio.h>
#include <time.h>

#include "main.h"

#include "./BSP/LCD/lcd.h"
#include "./BSP/LED/led.h"
#include "./MALLOC/malloc.h"

#include "gnss.h"
#include "rtc.h"

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"

#include "freertos_demo.h"

#include "lwip/sockets.h"
#include "lwip/opt.h"
#include "lwip/sys.h"
#include "lwip/api.h"

#include "lwip_demo.h"


#define LWIP_DEMO_RX_BUFSIZE         200    /* ???????? */
#define LWIP_DEMO_PORT               123   /* ???NTP????123 */
#define NTP_PACKET_SIZE              48     /* NTP???? */

#define UNIX_TO_NTP_OFFSET 2208988800UL
#define RTC_SYNC_PREDIV    1023
#define RTC_ASYNC_PREDIV   31
#define RTC_TICKS_PER_SEC  (RTC_SYNC_PREDIV + 1)  // 1024个tick/秒


uint8_t g_lwip_demo_recvbuf[LWIP_DEMO_RX_BUFSIZE]; 

char g_lwip_demo_sendbuf[] = "ALIENTEK DATA \r\n";

uint8_t g_lwip_send_flag, clientIPbuf[30];
struct sockaddr_in g_local_info;              /* ??Socket??????? */
socklen_t g_sock_fd;                          /* ????Socket?? */

extern int ntp_timestamp;
extern QueueHandle_t g_display_queue;         /* ???????? */
extern TaskHandle_t LED1Task_Handler, LED0Task_Handler; 
RTC_HandleTypeDef hrtc;

/**
 * @brief       lwip_demo实验入口
 * @param       无
 * @retval      无
 */
void lwip_demo(void)
{
	//    lwip_data_send(); 
    BaseType_t lwip_err;
	
	uint32_t current_time_rx, ntp_time_rx,
			 current_time_tx, ntp_time_tx,
			 ntp_time_ref;	
	
	uint32_t subsectik_rx, tik_nl_rx,
			 subsectik_tx, tik_nl_tx,
			 tik_nl_ref = 0x00000000,
			 subsectik_test;
		
	/* 创建发送数据线程 */
    memset(&g_local_info, 0, sizeof(struct sockaddr_in)); /* 将服务器地址清空 */
    g_local_info.sin_len = sizeof(g_local_info);
    g_local_info.sin_family = AF_INET;                    /* IPv4地址 */
    g_local_info.sin_port = htons(LWIP_DEMO_PORT);        /* 设置端口号 */
    g_local_info.sin_addr.s_addr = htons(INADDR_ANY);     /* 设置本地IP地址 */

    g_sock_fd = socket(AF_INET, SOCK_DGRAM, 0);           /* 建立一个新的socket连接 */
    
    /* 建立绑定 */
    bind(g_sock_fd, (struct sockaddr *)&g_local_info, sizeof(struct sockaddr_in));
			
	while (1)
    {
        struct sockaddr_in client_addr;
        socklen_t client_len = sizeof(client_addr);
        memset(g_lwip_demo_recvbuf, 0, sizeof(g_lwip_demo_recvbuf));
        
        /* ???????????? */
        int recv_len = recvfrom(g_sock_fd, 
                               (void *)g_lwip_demo_recvbuf, 
                               sizeof(g_lwip_demo_recvbuf),
                               0,
                               (struct sockaddr *)&client_addr,
                               &client_len);
        
				   
        /* ?????NTP?? */
        if (recv_len == NTP_PACKET_SIZE  && 
           (g_lwip_demo_recvbuf[0] & 0x07) == 0x03) /* mode=3(客户端) */
        {	
//			vTaskResume(LED0Task_Handler);
			/* rx */
            rtc_get_subsec(&subsectik_rx);
			current_time_rx = 2208988800UL + (g_time.timeStamp /** portTICK_PERIOD_MS / 1000*/);
            rtc_get_subsec(&subsectik_test);
			if(subsectik_test > subsectik_rx)
			{	
				current_time_rx -= 1;
				subsectik_test   = 0; 
			}
			tik_nl_rx = htonl((0x000003ff - subsectik_rx) << 16);		
			ntp_time_rx = htonl(current_time_rx);
			
			
			msg_flg = 1;
			
			uint8_t ntp_response[NTP_PACKET_SIZE] = {0};

			/* ??NTP??? */
            ntp_response[0] = (g_lwip_demo_recvbuf[0] & 0x38) | 0x04; /* mode=4(服务器) */
            ntp_response[1] = 1; /* (Stratum) */
            ntp_response[2] = 5; /* Poll 32s*/
            ntp_response[3] = 0xFA; /* 2^(-7)  8ms(Precision) */
            
			/* rootDelay = 0;  */
            /* rootDispersion_s = 0; */
						
            /* (Reference Identifier) */
            const char ref_id[] = "GPS ";
			memcpy(&ntp_response[12], ref_id, 4);;
//			ntp_response[12] = 0xC0;
//			ntp_response[13] = 0xA8;
//			ntp_response[14] = 0x01;
//			ntp_response[15] = 0x1E;
			 	
			ntp_time_ref = htonl(2208988800UL + g_time.timeStamp_ref );
			
            /* ref */
            memcpy(&ntp_response[16], &ntp_time_ref, 4);
            memcpy(&ntp_response[20], &tik_nl_ref, 4); /* ?????? */
            
            /* orig */
            memcpy(&ntp_response[24], &g_lwip_demo_recvbuf[40], 8);
            
            /* rx  */
            memcpy(&ntp_response[32], &ntp_time_rx, 4);
            memcpy(&ntp_response[36], &tik_nl_rx, 4); /* ?????? */
            
			rtc_get_subsec(&subsectik_tx);
			current_time_tx = 2208988800UL + (g_time.timeStamp /** portTICK_PERIOD_MS / 1000*/);
            rtc_get_subsec(&subsectik_test);
			if(subsectik_test > subsectik_tx)
			{	
				current_time_tx -= 1;
				subsectik_test   = 0; 
			}
			tik_nl_tx = htonl((0x000003ff - subsectik_tx) << 16);		
			ntp_time_tx = htonl(current_time_tx);
			
            /* tx */
            memcpy(&ntp_response[40], &ntp_time_tx, 4);
            memcpy(&ntp_response[44], &tik_nl_tx, 4); /* ?????? */
			
            /* send NTP */
            sendto(g_sock_fd, 
                  ntp_response, 
                  NTP_PACKET_SIZE, 
                  0,
                  (struct sockaddr *)&client_addr,
                  client_len);	
			
			/* 显示NTP请求IP地址 */	  
			sprintf((char*)clientIPbuf,
					"NTP client IP:%d.%d.%d.%d : %d",
					 (int)client_addr.sin_addr.s_addr 		 & 0xFF,
					((int)client_addr.sin_addr.s_addr >> 8 ) & 0xFF,
					((int)client_addr.sin_addr.s_addr >> 16) & 0xFF,
					((int)client_addr.sin_addr.s_addr >> 24) & 0xFF,
					 (int)client_addr.sin_port			           );   	  
					
			lcd_show_string(5, 230, lcddev.width, 16, 16, (char*)clientIPbuf, MAGENTA);
        }
        else /* not NTP */
        {
            lwip_err = xQueueSend(g_display_queue, &g_lwip_demo_recvbuf, 0);
		
            if (lwip_err == errQUEUE_FULL)
            {
                printf("队列Key_Queue已满，数据发送失败!\r\n");
            }
        }
    }
}

