/* SPDX-License-Identifier: MIT */
#ifndef __LWIPOPTS_H__
#define __LWIPOPTS_H__

#include <stdint.h>   /* LWIP_PLATFORM_ASSERT 里用 uint32_t */

/* ---- 裸机模式：不链接 sys_arch / 不跑线程 ---- */
#define NO_SYS                          1
#define MEM_ALIGNMENT                   4
#define LWIP_TCPIP_CORE_LOCKING         0

/* ---- 只要 IPv4，够网页用 ---- */
#define LWIP_IPV4                       1
#define LWIP_IPV6                       0

/* ---- 协议开关 ---- */
#define LWIP_ARP                        1
#define LWIP_ETHERNET                   1
#define LWIP_ICMP                       1        /* 让 ping 192.168.7.x 能通，调试利器 */
#define LWIP_IGMP                       0
#define LWIP_UDP                        1
#define LWIP_TCP                        1
#define LWIP_DHCP                       0        /* 设备自己是 server，不做 client */
#define LWIP_AUTOIP                     0
#define LWIP_DNS                        0
#define LWIP_SNMP                       0
#define LWIP_RAW                        0
#define LWIP_NETCONN                    0
#define LWIP_SOCKET                     0
#define LWIP_NETIF_STATUS_CALLBACK      0
#define LWIP_NETIF_LINK_CALLBACK        0

/* ---- UDP 广播/单播：DHCP(67/68) + DNS(53) 都要 ---- */
#define LWIP_BROADCAST_PING             1
#define LWIP_MULTICAST_PING             0
#define LWIP_IP_ACCEPT_UDP_PORT(p)      ((p) == PP_NTOHS(67))

#define MEM_SIZE                        (128 * 1024)

#define PBUF_POOL_SIZE                  16
#define PBUF_POOL_BUFSIZE               LWIP_MEM_ALIGN_SIZE(1536)

#define TCP_MSS                         1460
#define TCP_SND_BUF                     (26 * TCP_MSS)  /* 37960 B：页面 gzip 约 34 KB + 响应头，留约 2.8 KB 余量 */
#define TCP_WND                         (16 * TCP_MSS)  /* 接收窗口同步放宽 */
#define TCP_MAXRTX                      6
#define TCP_SYNMAXRTX                   4

#define TCP_MSL                         1000UL

#define MEMP_NUM_TCP_PCB                24       /* 10 个连接槽 + 收尾中的 pcb 余量 */
#define MEMP_NUM_TCP_PCB_LISTEN         1
#define MEMP_NUM_TCP_SEG                384
#define TCP_SND_QUEUELEN                56       /* 需 ≥ 2 * TCP_SND_BUF / TCP_MSS = 52，留余量 */
#define MEMP_NUM_UDP_PCB                4        /* DHCP(67) + DNS(53) + mDNS(5353) + 余量 1 */
#define MEMP_NUM_PBUF                   16
#define MEMP_NUM_NETBUF                 0
#define MEMP_NUM_RAW_PCB                0

#define ETHARP_TABLE_SIZE               4
#define ETHARP_SUPPORT_STATIC_ENTRIES   1

#define LWIP_HTTPD                      0

#define LWIP_SINGLE_NETIF               1

#define LWIP_STATS                      0
#define LWIP_STATS_DISPLAY              0
#define MEM_STATS                       0
#define MEMP_STATS                      0
#define TCP_STATS                       0
#define IP_STATS                        0
#define UDP_STATS                       0
#define ARP_STATS                       0
#define ETHARP_STATS                    0
#define DHCP_STATS                      0
#define LINK_STATS                      0
#define SYS_STATS                       0

#define LWIP_DEBUG                      0
#define LWIP_PLATFORM_DIAG(x)           do { } while (0)

extern volatile uint32_t g_lwip_asserts;
#define LWIP_PLATFORM_ASSERT(x)         do { g_lwip_asserts++; } while (0)

/* ---- 时间戳：主循环用 time_us_32()/1000 喂 ---- */
#define LWIP_CUSTOM_TICKS

#endif /* __LWIPOPTS_H__ */
