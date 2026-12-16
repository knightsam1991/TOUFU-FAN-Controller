/* SPDX-License-Identifier: MIT */
#include "msc_auto.h"
#include "fan_profile.h"             /* fan_profile_flash_busy()：重启前等 Flash 写完 */

#include "pico/stdlib.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"

#include <string.h>
#include <stddef.h>                  /* offsetof：CRC 只覆盖 crc 字段之前的字节 */

/* ---------------- 记录 ---------------- */
#define MSC_AUTO_OFFSET   (PICO_FLASH_SIZE_BYTES - 2u * FLASH_SECTOR_SIZE)
#define MSC_AUTO_MAGIC    0x5446434Du        /* "TFCM" */
#define MSC_AUTO_PAGE     256u               /* FLASH_PAGE_SIZE */

/* flag 位 */
#define FLAG_SEEN        0x01u               /* 有电脑打开过网页 */
#define FLAG_FORCE_SHOW  0x02u               /* 下次开机强制显示一次 */
#define FLAG_ONCE_DONE   0x04u               /* 单次机会已用完：设置页显示"关闭" */

typedef struct {
    uint32_t magic;
    uint8_t  flag;
    uint8_t  seen_mac[6];
    char     seen_host[32];                  /* DHCP 主机名，空串 = 该 PC 没发 */
    uint16_t crc;                            /* magic+flag+mac+host 的 CRC16 */
} msc_auto_rec_t;

_Static_assert(sizeof(msc_auto_rec_t) <= MSC_AUTO_PAGE, "msc_auto record must fit one flash page");

static msc_auto_rec_t s_rec;
static bool           s_loaded;

static uint16_t crc16(const void *data, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint16_t crc = 0xFFFFu;
    while (len--) {
        crc ^= (uint16_t)(*p++) << 8;
        for (int i = 0; i < 8; i++)
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u)
                                  : (uint16_t)(crc << 1);
    }
    return crc;
}

#define MSC_REC_CRC_LEN  ((uint32_t)offsetof(msc_auto_rec_t, crc))

static bool rec_valid(const msc_auto_rec_t *r)
{
    return r->magic == MSC_AUTO_MAGIC &&
           r->crc == crc16(r, MSC_REC_CRC_LEN);
}

static void rec_load(void)
{
    memcpy(&s_rec, (const void *)(XIP_BASE + MSC_AUTO_OFFSET), sizeof(s_rec));
    if (!rec_valid(&s_rec)) {
        memset(&s_rec, 0, sizeof(s_rec));
        s_rec.magic = MSC_AUTO_MAGIC;
        s_rec.flag  = 0;
    }
    s_loaded = true;
}

/* 异步落盘：只在主循环里真正擦写，回调里只置标志 */
static volatile bool s_save_req;

static void rec_save_now(void)
{
    static uint8_t page[MSC_AUTO_PAGE];

    s_rec.magic = MSC_AUTO_MAGIC;
    s_rec.crc   = crc16(&s_rec, MSC_REC_CRC_LEN);

    memset(page, 0xFF, sizeof(page));
    memcpy(page, &s_rec, sizeof(s_rec));

    if (memcmp(page, (const void *)(XIP_BASE + MSC_AUTO_OFFSET),
               sizeof(page)) == 0) return;

    uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(MSC_AUTO_OFFSET, FLASH_SECTOR_SIZE);
    flash_range_program(MSC_AUTO_OFFSET, page, MSC_AUTO_PAGE);
    restore_interrupts(irq);
}

/* ---------------- 运行时状态 ---------------- */
bool g_msc_expose = true;        /* 默认暴露，msc_auto_init() 会按记录纠正 */

static bool last_pc(char host[32], uint8_t mac[6])
{
    extern bool dhserv_last_hostname(char out[32]);
    extern bool dhserv_last_mac(uint8_t out[6]);
    bool have_host = dhserv_last_hostname(host);
    bool have_mac  = dhserv_last_mac(mac);
    if (!have_host && !have_mac) return false;
    /* hostname 不可用时清空缓冲，比较会被 MAC 分支接管 */
    if (!have_host) host[0] = '\0';
    if (!have_mac)  memset(mac, 0, 6);
    return true;
}

/* 同一台电脑？两边都拿到主机名就比名字（每台 PC 唯一），否则比 MAC。 */
static bool same_pc(const char *host, const uint8_t mac[6])
{
    if (host[0] && s_rec.seen_host[0])
        return strcmp(host, s_rec.seen_host) == 0;
    return memcmp(mac, s_rec.seen_mac, 6) == 0;
}

static void remember_pc(const char *host, const uint8_t mac[6])
{
    strncpy(s_rec.seen_host, host, sizeof(s_rec.seen_host) - 1);
    s_rec.seen_host[sizeof(s_rec.seen_host) - 1] = '\0';
    memcpy(s_rec.seen_mac, mac, 6);
}

static volatile bool s_reboot_req;
static uint32_t      s_reboot_at;

static bool s_dhcp_handled;

void msc_auto_init(void)
{
    rec_load();

    /* 永久 / 关闭模式不按电脑判断，也不消费一次性标志（留着切回单次时仍有效） */
    if (g_msc_mode == MSC_MODE_ALWAYS || g_msc_mode == MSC_MODE_OFF) {
        g_msc_expose = (g_msc_mode == MSC_MODE_ALWAYS);
        s_dhcp_handled = false;
        return;
    }

    bool show = (s_rec.flag & FLAG_FORCE_SHOW) || !(s_rec.flag & FLAG_SEEN);
    if (s_rec.flag & FLAG_FORCE_SHOW) {
        s_rec.flag &= (uint8_t)~FLAG_FORCE_SHOW;
        s_save_req = true;               /* 主循环里把一次性标志清掉 */
    }
    g_msc_expose = show;
    s_dhcp_handled = false;
}

void msc_auto_on_dhcp_client(const uint8_t mac[6], const char *host)
{
    /* 永久 / 关闭模式下显隐与电脑无关，不必因为换了电脑就重启 */
    if (g_msc_mode != MSC_MODE_ONCE) return;
    if (s_dhcp_handled) return;
    s_dhcp_handled = true;

    /* 没有 SEEN 记录 = 这台设备还没人看过网页，开机已默认显示，不用动 */
    if (!(s_rec.flag & FLAG_SEEN)) return;
    if (same_pc(host, mac)) return;                       /* 同一台电脑 */

    remember_pc(host, mac);
    s_rec.flag |= FLAG_FORCE_SHOW;
    s_rec.flag &= (uint8_t)~FLAG_ONCE_DONE;
    s_save_req = true;
    s_reboot_at = to_ms_since_boot(get_absolute_time()) + 600u;
    s_reboot_req = true;
}

void msc_auto_mark_web_opened(void)
{
    if (g_msc_mode != MSC_MODE_ONCE) return;

    char host[32];
    uint8_t mac[6];
    if (last_pc(host, mac)) {
        if ((s_rec.flag & FLAG_SEEN) && same_pc(host, mac)) {
            s_rec.flag &= (uint8_t)~FLAG_FORCE_SHOW;  /* 已确认看过，取消待显示 */
        } else {
            remember_pc(host, mac);
            s_rec.flag |= FLAG_SEEN;
            s_rec.flag &= (uint8_t)~FLAG_FORCE_SHOW;
        }
    }
    /* 放在 last_pc 之外：哪怕拿不到电脑身份，打开网页也照样算用过 */
    s_rec.flag |= FLAG_ONCE_DONE;
    s_save_req = true;                                /* 主循环落盘 */
}

void msc_auto_force_show_next(void)
{
    s_rec.flag |= FLAG_FORCE_SHOW;
    s_rec.flag &= (uint8_t)~FLAG_ONCE_DONE;
    s_save_req = true;
}

void msc_auto_factory_reset(void)
{
    memset(&s_rec, 0, sizeof(s_rec));
    s_rec.magic = MSC_AUTO_MAGIC;
    s_save_req = true;
}

uint8_t msc_ui_mode(void)
{
    if (g_msc_mode == MSC_MODE_ONCE && (s_rec.flag & FLAG_ONCE_DONE))
        return MSC_MODE_OFF;
    return g_msc_mode;
}

void msc_auto_poll(void)
{
    if (s_save_req) {
        s_save_req = false;
        rec_save_now();
    }
    if (s_reboot_req) {
        uint32_t now = to_ms_since_boot(get_absolute_time());
        if ((int32_t)(now - s_reboot_at) >= 0) {
            /* 与 webui_poll 一致：Flash 正在擦写时先等一等，最多 3 s，避免配置没存完就复位 */
            if (fan_profile_flash_busy() && (uint32_t)(now - s_reboot_at) < 3000u)
                return;
            s_reboot_req = false;
            watchdog_reboot(0, 0, 0);
        }
    }
}
