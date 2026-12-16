/* SPDX-License-Identifier: MIT */
#include "usbnet.h"
#include "usb_descriptors.h"

#include "pico/stdlib.h"
#include <tusb.h>

#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/etharp.h"
#include "lwip/timeouts.h"
#include "lwip/prot/ethernet.h"

#include "net/dhserver.h"
#include "net/dnserver.h"
#include "net/mdns.h"

#include <string.h>
#include <stdio.h>

/* ---- TinyUSB 网络驱动要求的全局 MAC（usb_descriptors.c 也引用） ---- */
uint8_t tud_network_mac_address[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x00 };

#define INIT_IP4(a, b, c, d) { PP_HTONL(LWIP_MAKEU32(a, b, c, d)) }

/* 网段池：192.168.100.1 .. 192.168.229.1（130 个第三段取值） */
#define USBNET_NET3_BASE   100u
#define USBNET_NET3_COUNT  130u

static struct netif s_netif;
static bool s_inited = false;

#define RXQ_N 4
static struct pbuf *s_rxq[RXQ_N];
static volatile uint8_t s_rxq_head;      /* 只由 recv_cb 推进 */
static volatile uint8_t s_rxq_tail;      /* 只由 usbnet_poll 推进 */

/* USB 总线复位标志：置位后由 usbnet_poll 丢掉队列里遗留的帧。 */
static volatile bool s_rx_flush;

volatile uint32_t g_lwip_asserts;

static char s_sn_short[5] = "0000";
static char s_hostname[24] = "TFC-0000";
static char s_ip_str[16] = "192.168.100.1";
static uint8_t s_net3 = 100;
static uint8_t s_net3_auto = 100;         /* UID 派生默认，恢复出厂时回退到这里 */

static ip4_addr_t s_ipaddr, s_mask, s_gateway_zero;
static ip4_addr_t s_dhcp_pool;
static ip4_addr_t s_dns_self;
static dhcp_entry_t s_entries[1];
static dhcp_config_t s_dhcp_config;

static void derive_identity(const uint8_t uid[8])
{
    static const char HEX[] = "0123456789ABCDEF";
    for (int i = 0; i < 2; i++) {
        s_sn_short[i * 2]     = HEX[(uid[6 + i] >> 4) & 0xF];
        s_sn_short[i * 2 + 1] = HEX[uid[6 + i] & 0xF];
    }
    s_sn_short[4] = '\0';
    snprintf(s_hostname, sizeof(s_hostname), "TFC-%s", s_sn_short);

    s_net3 = (uint8_t)(USBNET_NET3_BASE + (uid[7] % USBNET_NET3_COUNT));
    s_net3_auto = s_net3;

    s_ipaddr = (ip4_addr_t)INIT_IP4(192, 168, s_net3, 1);
    s_mask   = (ip4_addr_t)INIT_IP4(255, 255, 255, 0);
    s_gateway_zero = (ip4_addr_t)INIT_IP4(0, 0, 0, 0);
    s_dhcp_pool    = (ip4_addr_t)INIT_IP4(192, 168, s_net3, 2);
    s_dns_self     = s_ipaddr;

    snprintf(s_ip_str, sizeof(s_ip_str), "192.168.%u.1", (unsigned)s_net3);

    /* MAC：首字节 0x02（本地管理 + 单播），其余 5 字节直接取 uid[0..4] */
    tud_network_mac_address[0] = 0x02;
    for (int i = 0; i < 5; i++) tud_network_mac_address[1 + i] = uid[i];

    memset(s_entries, 0, sizeof(s_entries));
    s_entries[0].addr   = s_dhcp_pool;
    s_entries[0].lease  = 24u * 60u * 60u;

    s_dhcp_config.router    = s_gateway_zero;   /* 不下发默认网关 */
    s_dhcp_config.port      = 67;
    s_dhcp_config.dns       = s_dns_self;
    s_dhcp_config.domain    = "local";
    s_dhcp_config.num_entry = 1;
    s_dhcp_config.entries   = s_entries;
}

static err_t linkoutput_fn(struct netif *netif, struct pbuf *p)
{
    (void)netif;
    if (!tud_ready()) return ERR_USE;              /* 主机没配置：放掉 */
    if (!tud_network_can_xmit((uint16_t)p->tot_len)) {
        /* 没有空闲 IN NTB：立刻返回 ERR_MEM 交给 lwIP 重试，不在协议栈回调里
         * 忙等或重入 tud_task()（tud_task 由主循环 host_comm_tick 持续驱动，
         * 下一拍就能腾出 NTB）。 */
        return ERR_MEM;
    }
    tud_network_xmit(p, 0);
    return ERR_OK;
}

static err_t ip4_output_fn(struct netif *netif, struct pbuf *p, const ip4_addr_t *addr)
{
    return etharp_output(netif, p, addr);
}

static err_t netif_init_cb(struct netif *netif)
{
    netif->mtu    = 1500;
    netif->flags  = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP |
                    NETIF_FLAG_LINK_UP | NETIF_FLAG_UP;
    netif->name[0] = 'E';
    netif->name[1] = 'X';
    netif->hwaddr_len = sizeof(tud_network_mac_address);
    memcpy(netif->hwaddr, tud_network_mac_address, sizeof(tud_network_mac_address));
    /* lwIP 侧 MAC 与 host 侧必须不同，翻最低位 */
    netif->hwaddr[5] ^= 0x01;
    netif->linkoutput = linkoutput_fn;
    netif->output     = ip4_output_fn;
    return ERR_OK;
}

static bool dns_query_proc(const char *name, ip4_addr_t *addr)
{
    size_t n = strlen(s_hostname);
    if (strcasecmp(name, s_hostname) == 0 ||
        (strncasecmp(name, s_hostname, n) == 0 &&
         strcasecmp(name + n, ".local") == 0)) {
        *addr = s_ipaddr;
        return true;
    }
    return false;
}

/* ---- TinyUSB 网络回调 ---- */
bool tud_network_recv_cb(const uint8_t *src, uint16_t size)
{
    uint8_t next = (uint8_t)((s_rxq_head + 1u) % RXQ_N);
    if (next == s_rxq_tail) return false;
    if (size > CFG_TUD_NET_MTU) return true;

    if (size) {
        struct pbuf *p = pbuf_alloc(PBUF_RAW, size, PBUF_POOL);
        if (!p) return false;                   /* 池空：同样让驱动稍后重试 */
        pbuf_take(p, src, size);                /* 链式安全，绝不能换回 memcpy */
        s_rxq[s_rxq_head] = p;
        s_rxq_head = next;
    }
    return true;
}

uint16_t tud_network_xmit_cb(uint8_t *dst, void *ref, uint16_t arg)
{
    (void)arg;
    struct pbuf *p = (struct pbuf *)ref;
    return pbuf_copy_partial(p, dst, p->tot_len, 0);
}

void tud_network_init_cb(void)
{
    s_rx_flush = true;
}

void usbnet_set_ip(uint8_t net3)
{
    if (!s_inited) return;
    if (net3 == 0u) net3 = s_net3_auto;
    if (net3 < USBNET_NET3_BASE ||
        net3 >= USBNET_NET3_BASE + USBNET_NET3_COUNT) return;

    s_net3 = net3;
    s_ipaddr    = (ip4_addr_t)INIT_IP4(192, 168, net3, 1);
    s_dhcp_pool = (ip4_addr_t)INIT_IP4(192, 168, net3, 2);
    s_dns_self  = s_ipaddr;
    snprintf(s_ip_str, sizeof(s_ip_str), "192.168.%u.1", (unsigned)net3);

    s_entries[0].addr = s_dhcp_pool;
    s_dhcp_config.dns = s_dns_self;

    /* DHCP server 的 serverid 直接读 netif 的当前地址，这里同步过去即可 */
    netif_set_ipaddr(&s_netif, &s_ipaddr);

    mdns_set_addr(&s_ipaddr);
}

void usbnet_init(const uint8_t uid[8])
{
    if (s_inited) return;
    derive_identity(uid);

    lwip_init();

    netif_add(&s_netif, &s_ipaddr, &s_mask, &s_gateway_zero,
              NULL, netif_init_cb, ip_input);
    netif_set_default(&s_netif);
    netif_set_up(&s_netif);
    netif_set_link_up(&s_netif);

    /* 初始化失败（lwIP 内存耗尽）时最多重试 3 次，不无限死等；
     * 即使失败也继续让设备上线，至少 CDC/MSC 可用，由看门狗/重新上电兜底。 */
    for (int i = 0; i < 3 && dhserv_init(&s_dhcp_config) != ERR_OK; i++) { tight_loop_contents(); }
    for (int i = 0; i < 3 && dnserv_init(IP_ADDR_ANY, 53, dns_query_proc) != ERR_OK; i++) { tight_loop_contents(); }
    (void)mdns_init(s_hostname, &s_ipaddr);

    s_inited = true;
}

void usbnet_poll(void)
{
    if (!s_inited) return;

    if (s_rx_flush) {
        s_rx_flush = false;
        while (s_rxq_tail != s_rxq_head) {
            struct pbuf *q = s_rxq[s_rxq_tail];
            s_rxq[s_rxq_tail] = NULL;
            s_rxq_tail = (uint8_t)((s_rxq_tail + 1u) % RXQ_N);
            if (q) pbuf_free(q);
        }
    }

    for (int guard = 0; guard < 8; guard++) {
        if (s_rxq_tail == s_rxq_head) break;
        struct pbuf *p = s_rxq[s_rxq_tail];
        s_rxq[s_rxq_tail] = NULL;
        s_rxq_tail = (uint8_t)((s_rxq_tail + 1u) % RXQ_N);
        if (!p) continue;
        if (ethernet_input(p, &s_netif) != ERR_OK) {
            pbuf_free(p);
        }
    }

    tud_network_recv_renew();

    sys_check_timeouts();

    /* 开机主动通告两次（间隔 1 s）。没有待发通告时只比一次时间戳。 */
    mdns_poll();
}

/* lwIP 在 NO_SYS 下需要的钩子（自己实现，不链接 pico_lwip_nosys 以避开 async_context） */
sys_prot_t sys_arch_protect(void) { return 0; }
void sys_arch_unprotect(sys_prot_t pval) { (void)pval; }
uint32_t sys_now(void) { return to_ms_since_boot(get_absolute_time()); }

const char *usbnet_hostname(void) { return s_hostname; }
const char *usbnet_ip_str(void)   { return s_ip_str; }
