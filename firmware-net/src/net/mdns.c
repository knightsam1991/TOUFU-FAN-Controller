/* SPDX-License-Identifier: MIT */
#include "mdns.h"

#include "pico/time.h"

#include "lwip/udp.h"
#include "lwip/pbuf.h"

#include <string.h>

#define MDNS_PORT       5353u
#define MDNS_TTL        120u            /* 秒。RFC 6762 建议 120 给"稳定"记录 */
#define MDNS_NAME_MAX   48u             /* "tfc-0cef0b15.local" 才 18 字节，够宽 */
#define MDNS_RX_MAX     512u
#define MDNS_TX_MAX     320u
#define MDNS_MAX_QD     8u              /* 一次最多看 8 条问题，超了就不理 */

static struct udp_pcb *s_pcb;
static char        s_name[MDNS_NAME_MAX];   /* 全小写，形如 "tfc-0cef.local" */
static ip4_addr_t  s_addr;
static uint8_t     s_rx[MDNS_RX_MAX];
static uint8_t     s_tx[MDNS_TX_MAX];

/* 主动通告状态：开机发 2 次，间隔 1 s */
static uint8_t  s_ann_left;
static uint32_t s_ann_next_ms;

/* ---- 报文构造 ---- */

static uint16_t hdr_begin(uint8_t *o, uint16_t qd, uint16_t an)
{
    o[0] = 0; o[1] = 0;
    o[2] = 0x84; o[3] = 0x00;          /* QR=1（响应）+ AA=1（权威） */
    o[4] = (uint8_t)(qd >> 8); o[5] = (uint8_t)qd;
    o[6] = (uint8_t)(an >> 8); o[7] = (uint8_t)an;
    o[8] = 0; o[9] = 0;                /* NSCOUNT */
    o[10] = 0; o[11] = 0;              /* ARCOUNT */
    return 12u;
}

static uint16_t put_a_body(uint8_t *o, uint16_t n)
{
    o[n++] = 0x00; o[n++] = 0x01;               /* TYPE  = A */
    o[n++] = 0x80; o[n++] = 0x01;               /* CLASS = IN | cache-flush */
    o[n++] = 0x00; o[n++] = 0x00; o[n++] = 0x00; o[n++] = (uint8_t)MDNS_TTL;
    o[n++] = 0x00; o[n++] = 0x04;               /* RDLENGTH = 4 */
    memcpy(o + n, &s_addr, 4);                  /* ip4_addr_t 里就是网络序 4 字节 */
    return (uint16_t)(n + 4u);
}

/* 把 "a.b.c" 写成 wire 格式（长度字节 + 标签，最后 0）。失败返回 0。 */
static uint16_t put_labels(uint8_t *o, uint16_t n, const char *name)
{
    const char *p = name;
    for (;;) {
        const char *dot = strchr(p, '.');
        size_t l = dot ? (size_t)(dot - p) : strlen(p);
        if (l == 0u || l > 63u) return 0u;
        o[n++] = (uint8_t)l;
        memcpy(o + n, p, l);
        n = (uint16_t)(n + l);
        if (!dot) break;
        p = dot + 1;
    }
    o[n++] = 0;
    return n;
}

static uint16_t build_reply(const uint8_t *qname, size_t qlen,
                            uint16_t qtype, uint16_t qclass)
{
    if (12u + qlen + 4u + 16u > MDNS_TX_MAX) return 0u;

    uint16_t n = hdr_begin(s_tx, 1u, 1u);

    memcpy(s_tx + n, qname, qlen);
    n = (uint16_t)(n + qlen);
    s_tx[n++] = (uint8_t)(qtype >> 8);  s_tx[n++] = (uint8_t)qtype;
    s_tx[n++] = (uint8_t)((qclass & 0x7FFFu) >> 8);
    s_tx[n++] = (uint8_t)(qclass & 0x00FFu);

    s_tx[n++] = 0xC0; s_tx[n++] = 0x0C;        /* 名字指针 → offset 12 */
    return put_a_body(s_tx, n);
}

/* 主动通告：没有 question 段，所以名字必须完整写一遍。 */
static uint16_t build_announce(void)
{
    uint16_t n = hdr_begin(s_tx, 0u, 1u);
    n = put_labels(s_tx, n, s_name);
    if (n == 0u) return 0u;
    return put_a_body(s_tx, n);
}

static void send_to(const ip4_addr_t *dst, uint16_t port, uint16_t len)
{
    if (len == 0u) return;
    struct pbuf *p = pbuf_alloc(PBUF_TRANSPORT, len, PBUF_RAM);
    if (p == NULL) return;                     /* 堆紧就先丢，客户端会重问 */
    pbuf_take(p, s_tx, len);
    udp_sendto(s_pcb, p, dst, port);
    pbuf_free(p);
}

static void send_announce(void)
{
    ip4_addr_t mc;
    IP4_ADDR(&mc, 224, 0, 0, 251);
    send_to(&mc, MDNS_PORT, build_announce());
}

/* ---- 名字解析 ---- */

static size_t wire_to_text(const uint8_t *p, size_t len, char *out, size_t cap)
{
    size_t i = 0, o = 0;
    for (;;) {
        if (i >= len) return 0u;
        uint8_t l = p[i];
        if (l == 0u) { i++; break; }
        if (l & 0xC0u) return 0u;               /* 压缩指针：不支持 */
        if (i + 1u + l > len) return 0u;
        if (o != 0u) {
            if (o + 1u >= cap) return 0u;
            out[o++] = '.';
        }
        for (uint8_t k = 0; k < l; k++) {
            uint8_t c = p[i + 1u + k];
            if (c >= 'A' && c <= 'Z') c = (uint8_t)(c - 'A' + 'a');
            if (o + 1u >= cap) return 0u;
            out[o++] = (char)c;
        }
        i += 1u + l;
    }
    out[o] = 0;
    return i;
}

/* ---- 收包 ---- */

static void mdns_recv(void *arg, struct udp_pcb *pcb, struct pbuf *p,
                      const ip_addr_t *addr, u16_t port)
{
    (void)arg;
    (void)pcb;

    if (p == NULL) return;
    if (addr == NULL) { pbuf_free(p); return; }

    uint16_t total = p->tot_len;
    if (total < 12u || total > MDNS_RX_MAX) { pbuf_free(p); return; }
    pbuf_copy_partial(p, s_rx, total, 0);
    pbuf_free(p);

    if (s_rx[2] & 0x80u) return;                /* QR=1：别人的响应，不理 */
    if ((s_rx[2] & 0x78u) != 0u) return;        /* OPCODE 不是标准查询 */

    uint16_t qd = (uint16_t)(((uint16_t)s_rx[4] << 8) | s_rx[5]);
    if (qd == 0u || qd > MDNS_MAX_QD) return;

    ip4_addr_t peer = *(const ip4_addr_t *)addr;

    size_t off = 12u;
    for (uint16_t i = 0; i < qd; i++) {
        char   nm[MDNS_NAME_MAX];
        size_t qoff = off;
        size_t used = wire_to_text(s_rx + off, (size_t)total - off, nm, sizeof(nm));
        if (used == 0u) return;                 /* 名字读不了，后面的也别猜了 */
        off += used;
        if (off + 4u > (size_t)total) return;

        uint16_t qtype  = (uint16_t)(((uint16_t)s_rx[off] << 8) | s_rx[off + 1u]);
        uint16_t qclass = (uint16_t)(((uint16_t)s_rx[off + 2u] << 8) | s_rx[off + 3u]);
        off += 4u;

        if ((qclass & 0x7FFFu) != 1u) continue;         /* 只认 IN 类 */
        if (qtype != 1u && qtype != 255u) continue;     /* 只认 A / ANY */
        if (strcmp(nm, s_name) != 0) continue;

        uint16_t len = build_reply(s_rx + qoff, used, qtype, qclass);
        if (len == 0u) continue;

        if ((qclass & 0x8000u) != 0u) {
            s_tx[0] = s_rx[0];
            s_tx[1] = s_rx[1];
            send_to(&peer, port, len);
        } else {
            ip4_addr_t mc;
            IP4_ADDR(&mc, 224, 0, 0, 251);
            send_to(&mc, MDNS_PORT, len);
        }
    }
}

/* ---- 对外接口 ---- */

err_t mdns_init(const char *host, const ip4_addr_t *addr)
{
    if (s_pcb != NULL) return ERR_OK;
    if (host == NULL || *host == '\0' || addr == NULL) return ERR_ARG;

    size_t o = 0;
    for (const char *p = host; *p != '\0' && o + 7u < sizeof(s_name); p++) {
        char c = *p;
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        s_name[o++] = c;
    }
    memcpy(s_name + o, ".local", 7);            /* 含结尾 '\0' */
    s_addr = *addr;

    s_pcb = udp_new();
    if (s_pcb == NULL) return ERR_MEM;
    if (udp_bind(s_pcb, IP_ADDR_ANY, MDNS_PORT) != ERR_OK) {
        udp_remove(s_pcb);
        s_pcb = NULL;
        return ERR_USE;
    }
    udp_recv(s_pcb, mdns_recv, NULL);

    s_ann_left    = 2u;
    s_ann_next_ms = to_ms_since_boot(get_absolute_time());
    return ERR_OK;
}

void mdns_set_addr(const ip4_addr_t *addr)
{
    if (addr == NULL) return;
    s_addr = *addr;
}

void mdns_poll(void)
{
    if (s_pcb == NULL || s_ann_left == 0u) return;
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if ((int32_t)(now - s_ann_next_ms) < 0) return;
    send_announce();
    s_ann_left--;
    s_ann_next_ms = now + 1000u;
}
