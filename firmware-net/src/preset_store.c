/* SPDX-License-Identifier: MIT */
#include "preset_store.h"
#include "cfg_store.h"       /* CFG_RSVD_BYTES */

#include "pico/stdlib.h"
#include "hardware/flash.h"
#include "hardware/sync.h"

#include <string.h>

#define PRESET_SECTOR_BYTES   FLASH_SECTOR_SIZE           /* 4096 */
#define PRESET_BASE_OFF       (PICO_FLASH_SIZE_BYTES - CFG_RSVD_BYTES \
                               - PRESET_COUNT * PRESET_SECTOR_BYTES)
#define PRESET_VERSION        2u        /* v2：名字 24 → 32 B（头 34 → 42），v1 槽判空 */

#define PRESET_HDR_NAME_OFF   8u
#define PRESET_HDR_CRC_OFF    (PRESET_HDR_NAME_OFF + PRESET_NAME_LEN)  /* 40 */
#define PRESET_CFG_OFF        42u

typedef struct {
    uint8_t  magic[4];
    uint16_t ver;
    uint16_t len;
    char     name[PRESET_NAME_LEN];
    uint16_t crc;
} preset_hdr_t;

_Static_assert(sizeof(preset_hdr_t) == PRESET_CFG_OFF,
               "preset header must be exactly 42 bytes");
_Static_assert(sizeof(preset_cfg_t) <= PRESET_SECTOR_BYTES - PRESET_CFG_OFF,
               "preset_cfg_t does not fit in one preset sector");

/* ---------------- 状态 ---------------- */
static uint32_t s_base_off;
static bool     s_ready;
static bool     s_writable;

/* 异步写请求：HTTP 回调只填这里，主循环 poll 才擦写 */
static volatile bool  s_req_pending;
static volatile int   s_req_idx;
static volatile bool  s_req_erase;
static preset_hdr_t   s_req_hdr;              /* 含名字 */
static preset_cfg_t   s_req_cfg;

/* 批量擦除（恢复出厂）：位 i = 用户槽 i 待擦，poll 一次擦一个 */
static uint8_t s_erase_mask;

/* ---------------- 底层 IO ---------------- */
static void io_read(uint32_t off, void *dst, uint32_t len)
{
    memcpy(dst, (const void *)(XIP_BASE + off), len);
}

static void io_erase(uint32_t off)
{
    uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(off, PRESET_SECTOR_BYTES);
    restore_interrupts(irq);
}

static void io_program(uint32_t off, const void *src, uint32_t len)
{
    uint32_t irq = save_and_disable_interrupts();
    flash_range_program(off, (const uint8_t *)src, len);
    restore_interrupts(irq);
}

static uint32_t sector_off(int idx)
{
    return s_base_off + (uint32_t)idx * PRESET_SECTOR_BYTES;
}

static bool layout_ok(void)
{
    return s_ready && s_writable && s_base_off != 0 &&
           ((s_base_off & (PRESET_SECTOR_BYTES - 1u)) == 0);
}

/* CRC 覆盖 header 前 CRC_OFF 字节 + preset_cfg_t（跳过 crc 自己） */
static uint16_t sector_crc(const preset_hdr_t *h, const preset_cfg_t *cfg)
{
    return cfg_crc16(h, PRESET_HDR_CRC_OFF) ^
           cfg_crc16(cfg, (uint32_t)sizeof(*cfg));
}

/* ---------------- 对外接口 ---------------- */
void preset_store_init(void)
{
    s_ready = false;
    if (PICO_FLASH_SIZE_BYTES < CFG_RSVD_BYTES
        || PICO_FLASH_SIZE_BYTES - CFG_RSVD_BYTES
           < PRESET_COUNT * PRESET_SECTOR_BYTES) {
        return;
    }
    s_base_off = PRESET_BASE_OFF;
    s_ready    = true;
    s_writable = true;
}

int preset_store_layout_check(uint32_t bin_end_off)
{
    if (!s_ready) return 0;
    /* 固件不能长进预设区（也不能长进后面的日志区，那个由 cfg_store 自己查） */
    if (bin_end_off > s_base_off) {
        s_writable = false;
        return 0;
    }
    return 1;
}

void preset_store_info(int idx, preset_info_t *out)
{
    if (!out) return;
    out->used = false;
    out->name[0] = '\0';
    if (idx < 0 || idx >= (int)PRESET_COUNT || !layout_ok()) return;

    preset_hdr_t h;
    io_read(sector_off(idx), &h, sizeof(h));
    if (memcmp(h.magic, "TFCP", 4) != 0 || h.ver != PRESET_VERSION) return;
    if (h.len != (uint16_t)sizeof(preset_cfg_t)) return;

    uint8_t n = (uint8_t)strlen(h.name);
    if (n >= PRESET_NAME_LEN) return;

    out->used = true;
    memcpy(out->name, h.name, (size_t)n + 1u);
}

bool preset_store_load(int idx, preset_cfg_t *out, char *name, size_t name_cap)
{
    if (!out || idx < 0 || idx >= (int)PRESET_COUNT || !layout_ok()) return false;

    preset_hdr_t h;
    io_read(sector_off(idx), &h, sizeof(h));
    if (memcmp(h.magic, "TFCP", 4) != 0 || h.ver != PRESET_VERSION) return false;
    if (h.len != (uint16_t)sizeof(preset_cfg_t)) return false;

    /* 放 static：这个函数在 HTTP 回调栈上跑，栈只有 4 KB。单线程无重入。 */
    static preset_cfg_t cfg;
    io_read(sector_off(idx) + PRESET_CFG_OFF, &cfg, sizeof(cfg));
    if (sector_crc(&h, &cfg) != h.crc) return false;

    memcpy(out, &cfg, sizeof(*out));
    if (name && name_cap) {
        size_t n = strlen(h.name);
        if (n >= name_cap) n = name_cap - 1u;
        memcpy(name, h.name, n);
        name[n] = '\0';
    }
    return true;
}

void preset_store_erase_req(int idx)
{
    if (idx < 0 || idx >= (int)PRESET_COUNT || !layout_ok()) return;
    s_req_idx    = idx;
    s_req_erase  = true;
    s_req_pending = true;
}

void preset_store_erase_all_req(void)
{
    if (!layout_ok()) return;
    /* 只擦用户槽；内置档位是固件生成的，没有扇区可擦 */
    s_erase_mask = (uint8_t)((1u << (PRESET_COUNT - PRESET_USER_FIRST)) - 1u);
}

bool preset_store_busy(void)
{
    return s_req_pending || s_erase_mask != 0u;
}

bool preset_store_save_req(int idx, const preset_cfg_t *cfg, const char *name)
{
    if (!cfg || idx < 0 || idx >= (int)PRESET_COUNT || !layout_ok()) return false;
    if (s_req_pending) return false;            /* 上一笔还没写完 */

    memset(&s_req_hdr, 0, sizeof(s_req_hdr));
    memcpy(s_req_hdr.magic, "TFCP", 4);
    s_req_hdr.ver = PRESET_VERSION;
    s_req_hdr.len = (uint16_t)sizeof(preset_cfg_t);

    const char *nm = (name && *name) ? name : "";
    size_t n = strlen(nm);
    if (n >= PRESET_NAME_LEN) n = PRESET_NAME_LEN - 1u;
    memcpy(s_req_hdr.name, nm, n);
    s_req_hdr.name[n] = '\0';

    memcpy(&s_req_cfg, cfg, sizeof(s_req_cfg));
    s_req_hdr.crc = sector_crc(&s_req_hdr, &s_req_cfg);

    s_req_idx     = idx;
    s_req_erase   = false;
    s_req_pending = true;
    return true;
}

bool preset_store_poll(void)
{
    if (!layout_ok()) return false;

    if (!s_req_pending) {
        for (int i = 0; i < (int)(PRESET_COUNT - PRESET_USER_FIRST); i++) {
            if (s_erase_mask & (uint8_t)(1u << i)) {
                s_erase_mask = (uint8_t)(s_erase_mask & ~(1u << i));
                io_erase(sector_off((int)PRESET_USER_FIRST + i));
                return true;
            }
        }
        return false;
    }

    int idx = s_req_idx;
    bool erase = s_req_erase;
    s_req_pending = false;                      /* 先清，回调可继续排队 */

    uint32_t off = sector_off(idx);
    io_erase(off);                              /* 不管写还是删都要先擦 */

    if (!erase) {
        static uint8_t buf[256];
        memset(buf, 0xFF, sizeof(buf));
        memcpy(buf, &s_req_hdr, sizeof(s_req_hdr));
        memcpy(buf + PRESET_CFG_OFF, &s_req_cfg, sizeof(s_req_cfg));
        io_program(off, buf, sizeof(buf));
    }
    return true;
}
