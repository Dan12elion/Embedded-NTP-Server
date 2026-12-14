/**
 ****************************************************************************************************
 * @file        ntp_server.c
 * @brief       NTP 服务（App 层）：UDP 123 应答 RFC 5905 短格式报文
 * @note        1) 秒/亚秒/LI/stratum/refid/dispersion 全部取自 time_service 一致性快照
 *               2) 报文构造为纯函数 ntp_build_reply()，以太网与 WiFi 两条通道共用
 *               3) 客户端地址串与非 NTP 数据通过回调交给 UI/显示层（本模块不直接操作 LCD）
 ****************************************************************************************************
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ntp_server.h"
#include "./SYSTEM/usart/usart.h"          /* log_printf */
#include "time_service.h"
#include "app_config.h"

#include "lwip/sockets.h"
#include "lwip/opt.h"
#include "lwip/sys.h"
#include "lwip/api.h"

#define LWIP_DEMO_RX_BUFSIZE         200    /* 接收缓冲区大小 */

/* NTP 短格式(16.16 定点数)：1 秒 = 0x00010000，用于 Root Delay / Root Dispersion */
#define NTP_MS_TO_SHORT(ms)           ((uint32_t)(((uint32_t)(ms) << 16) / 1000U))

/* 32 位 NTP 秒字段在 2036-02-07 07:28:16 UTC 溢出进入 Era 1。
 * 本工程用 32 位无符号加法 (2208988800UL + Unix 秒)，越过该时刻后自然回绕为
 * Era 1 的秒值——这是 RFC 5905 允许的行为（客户端按就近时间推断纪元），
 * 因此不做额外补偿，仅在此声明边界，并在首次越过时打印一次提示。*/
#define UNIX_TO_NTP_OFFSET 2208988800UL

/* SubSeconds(SSR) 每个日历秒从 RTC_SYNC_PREDIV(1023) 递减到 0，共 1024 个 tick/秒。
 * NTP 的 32 位小数 = 已过亚秒 / 1s * 2^32 = (1023 - SSR) / 1024 * 2^32；
 * 因为 2^32 / 1024 == 2^22，所以左移 22 位（原实现左移 16 位，误差最大约 1s，见 P1-1）。*/
#define RTC_SYNC_PREDIV    1023
#define NTP_FRAC_SHIFT      22U

static uint8_t s_ntp_era1_noted = 0;          /* 32 位秒进入 Era 1 后只提示一次(P2-10) */
static uint8_t s_ntp_recvbuf[LWIP_DEMO_RX_BUFSIZE];   /* 接收缓冲区 */

static ntp_client_cb_t s_client_cb = 0;       /* NTP 客户端信息回调 */
static ntp_rx_cb_t     s_rx_cb     = 0;       /* 非 NTP 数据回调 */

int ntp_is_request(const uint8_t *data, int len)
{
    return ((len == APP_NTP_PACKET_SIZE) && ((data[0] & 0x07U) == 0x03U)) ? 1 : 0;
}

void ntp_build_reply(const uint8_t req[APP_NTP_PACKET_SIZE],
                     const ts_snapshot_t *ts_rx,
                     const ts_snapshot_t *ts_tx,
                     uint8_t out[APP_NTP_PACKET_SIZE])
{
    uint32_t root_delay, root_disp, zero_frac = 0;
    uint32_t t_ref, t_rx, f_rx, t_tx, f_tx;

    memset(out, 0, APP_NTP_PACKET_SIZE);

    /* LI/VN/Mode：LI 来自时间服务（未同步时=3），保留客户端版本号，Mode=4(server) */
    out[0] = (uint8_t)((req[0] & 0x38U) | ((ts_rx->li & 0x03U) << 6) | 0x04U);
    out[1] = (uint8_t)ts_rx->stratum;   /* SYNCED=1；HOLDOVER 2~4；未同步=16 */
    out[2] = 5;                         /* Poll 32s */
    out[3] = 0xFA;                      /* Precision 2^-6 ≈ 15.6ms */

    /* rootDelay / rootDispersion：16.16 定点(单位:秒)，dispersion 由时间服务给出 */
    root_delay = htonl(NTP_MS_TO_SHORT(APP_NTP_ROOT_DELAY_MS));
    root_disp  = htonl(NTP_MS_TO_SHORT(ts_rx->disp_ms));
    memcpy(&out[4], &root_delay, 4);
    memcpy(&out[8], &root_disp, 4);

    /* Reference ID：GPS（锁定）/ RTC（守时）/ INIT（未同步） */
    memcpy(&out[12], ts_rx->refid, 4);

    /* Reference Timestamp：最近一次 PPS 同步的秒值，小数恒 0（P2-5） */
    t_ref = htonl(ts_rx->ref_sec);
    memcpy(&out[16], &t_ref, 4);
    memcpy(&out[20], &zero_frac, 4);

    /* Origin Timestamp：回填请求的 Transmit Timestamp（偏移 40~47） */
    memcpy(&out[24], &req[40], 8);

    /* Receive Timestamp：收包时刻快照 */
    t_rx = htonl(ts_rx->sec);
    f_rx = htonl(ts_rx->frac);
    memcpy(&out[32], &t_rx, 4);
    memcpy(&out[36], &f_rx, 4);

    /* Transmit Timestamp：发包前快照 */
    t_tx = htonl(ts_tx->sec);
    f_tx = htonl(ts_tx->frac);
    memcpy(&out[40], &t_tx, 4);
    memcpy(&out[44], &f_tx, 4);
}

void ntp_check_era1(const ts_snapshot_t *ts)
{
    uint32_t unix_sec;

    if ((s_ntp_era1_noted != 0U) || (ts == 0))
    {
        return;
    }

    /* ts->sec 是 NTP 纪元秒（unix + 2208988800），比较前先减去偏移 */
    unix_sec = ts->sec - TS_NTP_DELTA;
    if (unix_sec >= APP_NTP_ROLLOVER_UNIX)
    {
        s_ntp_era1_noted = 1U;
        log_printf("[NTP] 32-bit seconds crossed the 2036 rollover, now serving NTP Era 1 (RFC 5905 wrap-around)\r\n");
    }
}

/**
 * @brief       注册客户端信息回调（用于 UI 显示）
 * @param       cb : 回调，参数为 "NTP client IP:x.x.x.x : port"
 * @retval      无
 */
void ntp_server_set_client_cb(ntp_client_cb_t cb)
{
    s_client_cb = cb;
}

/**
 * @brief       注册非 NTP 数据回调（原 lwip_demo 的显示队列上送）
 * @param       cb : 回调，参数为数据与长度
 * @retval      无
 */
void ntp_server_set_rx_cb(ntp_rx_cb_t cb)
{
    s_rx_cb = cb;
}

/**
 * @brief       NTP 服务主循环（阻塞，放在 lwIP 任务中运行）
 * @param       无
 * @retval      无
 */
void ntp_server_run(void)
{
    struct sockaddr_in local_info;
    socklen_t sock_fd;
    char client_ip_buf[48];       /* 需容纳 "NTP client IP:255.255.255.255 : 65535"(38 字节) */

    memset(&local_info, 0, sizeof(struct sockaddr_in));
    local_info.sin_len         = sizeof(local_info);
    local_info.sin_family      = AF_INET;                  /* IPv4 地址 */
    local_info.sin_port        = htons(APP_NTP_PORT);      /* 端口 123 */
    local_info.sin_addr.s_addr = htons(INADDR_ANY);        /* 任意本地地址 */

    log_printf("[NTP] server task start\r\n");
    sock_fd = socket(AF_INET, SOCK_DGRAM, 0);              /* UDP socket */
    log_printf("[NTP] socket=%d, bind ret=%d\r\n", (int)sock_fd,
               (int)bind(sock_fd, (struct sockaddr *)&local_info, sizeof(struct sockaddr_in)));

    while (1)
    {
        struct sockaddr_in client_addr;
        socklen_t client_len = sizeof(client_addr);
        int recv_len;

        memset(s_ntp_recvbuf, 0, sizeof(s_ntp_recvbuf));

        recv_len = recvfrom(sock_fd, (void *)s_ntp_recvbuf, sizeof(s_ntp_recvbuf), 0,
                            (struct sockaddr *)&client_addr, &client_len);

        if (ntp_is_request(s_ntp_recvbuf, recv_len))
        {
            ts_snapshot_t ts_rx, ts_tx;
            uint8_t ntp_response[APP_NTP_PACKET_SIZE];

            /* 一致性快照（#11）：秒/亚秒/LI/stratum/refid/dispersion 同批取出 */
            ts_get_snapshot(&ts_rx);
            ntp_check_era1(&ts_rx);

            /* 发包前再取一次快照作为 Transmit Timestamp */
            ts_get_snapshot(&ts_tx);

            /* 报文构造：与 WiFi 通道共用同一纯函数 */
            ntp_build_reply(s_ntp_recvbuf, &ts_rx, &ts_tx, ntp_response);

            /* send NTP */
            sendto(sock_fd, ntp_response, APP_NTP_PACKET_SIZE, 0,
                   (struct sockaddr *)&client_addr, client_len);

            /* 客户端地址串：交给 UI 回调显示（注意 sin_port 是网络字节序，需 ntohs） */
            snprintf(client_ip_buf, sizeof(client_ip_buf), "NTP client IP:%d.%d.%d.%d : %d",
                     (int)(client_addr.sin_addr.s_addr        & 0xFFU),
                     (int)((client_addr.sin_addr.s_addr >> 8)  & 0xFFU),
                     (int)((client_addr.sin_addr.s_addr >> 16) & 0xFFU),
                     (int)((client_addr.sin_addr.s_addr >> 24) & 0xFFU),
                     (int)ntohs(client_addr.sin_port));

            if (s_client_cb != 0)
            {
                s_client_cb(client_ip_buf);
            }
        }
        else /* not NTP */
        {
            if (s_rx_cb != 0)
            {
                s_rx_cb(s_ntp_recvbuf, (uint16_t)recv_len);
            }
        }
    }
}
