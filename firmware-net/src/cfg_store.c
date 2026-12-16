/* SPDX-License-Identifier: MIT */
#include "cfg_store.h"

#include "pico/stdlib.h"
#include "hardware/flash.h"
#include "hardware/sync.h"

#include <string.h>
#include <stddef.h>

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(cfg_hdr_t) == 16, "record header must be exactly 16 bytes");
_Static_assert(sizeof(profile_cfg_ch_t) == offsetof(profile_ch_t, host_on),
               "profile_cfg_ch_t must equal the config part of profile_ch_t (before host_on)");
_Static_assert(sizeof(profile_cfg_t) + sizeof(cfg_hdr_t) <= CFG_PROG_BYTES,
               "one config record must fit in a single program unit");
_Static_assert(sizeof(profile_cfg_v4_t) == offsetof(profile_cfg_t, dev_name),
               "v4 record must be an exact prefix of v5: check the legacy loader");
_Static_assert((CFG_SECTOR_BYTES & (CFG_SECTOR_BYTES - 1u)) == 0,
               "sector size must be a power of two");
_Static_assert((CFG_PROG_BYTES & (CFG_PROG_BYTES - 1u)) == 0,
               "program size must be a power of two");
_Static_assert(CFG_SECTOR_BYTES % CFG_PROG_BYTES == 0,
               "a sector must hold whole records");
_Static_assert(CFG_LOG_RECS <= 65535u, "last_slot is uint16_t - too many records");
_Static_assert(CFG_LOG_SECTORS * CFG_SECTOR_BYTES + 2u * CFG_SECTOR_BYTES
               <= CFG_RSVD_BYTES,
               "reserved area cannot hold the log plus the spare sectors");
#endif

static uint32_t s_base_off;        /* 保留区起点（绝对 Flash 偏移） */
static uint16_t s_last_slot;       /* 最新那条在日志里的序号 0..119 */
static uint32_t s_last_seq;        /* 它的 seq */
static uint8_t  s_ready;
static uint8_t  s_writable;

static void io_read(uint32_t off, void *dst, uint32_t len)
{
    memcpy(dst, (const void *)(XIP_BASE + off), len);
}

static int io_erase(uint32_t off, uint32_t len)
{
    uint32_t save = save_and_disable_interrupts();
    flash_range_erase(off, len);
    restore_interrupts(save);
    return 0;
}

static int io_program(uint32_t off, const void *src, uint32_t len)
{
    uint32_t save = save_and_disable_interrupts();
    flash_range_program(off, (const uint8_t *)src, len);
    restore_interrupts(save);
    return 0;
}

uint16_t cfg_crc16(const void *data, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint16_t crc = 0xFFFFu;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= (uint16_t)((uint16_t)p[i] << 8);
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u)
                                  : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

static uint32_t rec_off(int rec)
{
    return s_base_off + (uint32_t)rec * CFG_PROG_BYTES;
}

static int layout_ok(void)
{
    return s_ready && (s_base_off != 0) &&
           ((s_base_off & (CFG_SECTOR_BYTES - 1u)) == 0);
}

static int seq_newer(uint32_t a, uint32_t b)
{
    return (int32_t)(a - b) > 0;
}

static int is_erased(uint32_t off)
{
    uint32_t magic = 0;
    io_read(off, &magic, sizeof(magic));
    return magic == CFG_ERASED_WORD;
}

static int probe_rec(int rec, cfg_hdr_t *hdr, int *valid)
{
    if (valid) *valid = 0;
    if (!layout_ok() || rec < 0 || rec >= (int)CFG_LOG_RECS) return CFG_ERR_RANGE;

    uint32_t off = rec_off(rec);
    if (is_erased(off)) return CFG_OK;          /* 空位，最常见 */

    io_read(off, hdr, sizeof(*hdr));
    if (hdr->magic != CFG_MAGIC)                    return CFG_OK;
    if (hdr->version != CFG_VERSION)                return CFG_OK;
    if (hdr->payload_len == 0 ||
        hdr->payload_len > CFG_PROG_BYTES)          return CFG_OK;
    if (cfg_crc16(hdr, 14) != hdr->hdr_crc)         return CFG_OK;

    static uint8_t tmp[CFG_PROG_BYTES];
    io_read(off + sizeof(cfg_hdr_t), tmp, sizeof(tmp));
    if (cfg_crc16(tmp, hdr->payload_len) != hdr->payload_crc) return CFG_OK;

    if (valid) *valid = 1;
    return CFG_OK;
}

static int find_newest(uint32_t want_len, int *out_rec, uint32_t *out_seq, int *out_v4)
{
    int      best     = -1;
    uint32_t best_seq = 0;
    int      best_v4  = 0;

    for (int i = (int)CFG_LOG_RECS - 1; i >= 0; i--) {
        uint32_t off = rec_off(i);
        if (is_erased(off)) continue;

        cfg_hdr_t h;
        io_read(off, &h, sizeof(h));
        if (h.magic != CFG_MAGIC)                  continue;

        int is_v4;
        if (h.version == CFG_VERSION && h.payload_len == (uint16_t)want_len) is_v4 = 0;
        else if (h.version == CFG_VERSION_V4 &&
                 h.payload_len == (uint16_t)sizeof(profile_cfg_v4_t)) is_v4 = 1;
        else continue;

        if (cfg_crc16(&h, 14) != h.hdr_crc)        continue;

        if (best >= 0 && !seq_newer(h.seq, best_seq)) continue;   /* 剪枝 */

        static uint8_t tmp[CFG_PROG_BYTES];      /* 放栈会吃掉 1/8 的栈，见 probe_rec */
        io_read(off + sizeof(cfg_hdr_t), tmp, sizeof(tmp));
        if (cfg_crc16(tmp, h.payload_len) != h.payload_crc) continue;

        best     = i;
        best_seq = h.seq;
        best_v4  = is_v4;
    }

    if (best < 0) return CFG_ERR_NO_CFG;
    *out_rec = best;
    *out_seq = best_seq;
    if (out_v4) *out_v4 = best_v4;
    return CFG_OK;
}

int cfg_store_init(void)
{
    if (PICO_FLASH_SIZE_BYTES < CFG_RSVD_BYTES) { s_ready = 0; return CFG_ERR_RANGE; }
    s_base_off = (uint32_t)PICO_FLASH_SIZE_BYTES - CFG_RSVD_BYTES;
    if (s_base_off & (CFG_SECTOR_BYTES - 1u))   { s_ready = 0; return CFG_ERR_RANGE; }

    s_ready       = 1;
    s_writable    = 1;
    s_last_slot   = 0;
    s_last_seq    = 0;
    return CFG_OK;
}

int cfg_store_layout_check(uint32_t bin_end_off)
{
    if (!s_ready) return 0;
    if (bin_end_off > s_base_off) {
        s_writable = 0;
        return 0;
    }
    return 1;
}

int cfg_store_load(profile_cfg_t *out)
{
    if (!out) return CFG_ERR_IO;
    memset(out, 0, sizeof(*out));
    if (!layout_ok()) return CFG_ERR_IO;

    int      rec = -1;
    uint32_t seq = 0;
    int      is_v4 = 0;
    int rc = find_newest((uint32_t)sizeof(*out), &rec, &seq, &is_v4);
    if (rc != CFG_OK) {
        s_last_slot = 0;
        s_last_seq  = 0;
        return rc;                      /* 一条都没写过：首次上电 */
    }

    /* v4 比 v5 短一个 dev_name，out 已 memset 清零 → 名称自然取默认型号。 */
    io_read(rec_off(rec) + sizeof(cfg_hdr_t), out,
            is_v4 ? (uint32_t)sizeof(profile_cfg_v4_t) : (uint32_t)sizeof(*out));
    s_last_slot = (uint16_t)rec;
    s_last_seq  = seq;
    return CFG_OK;
}

int cfg_store_save(const profile_cfg_t *in)
{
    if (!in) return CFG_ERR_IO;
    if (sizeof(*in) + sizeof(cfg_hdr_t) > CFG_PROG_BYTES) return CFG_ERR_IO;
    if (!layout_ok() || !s_writable) return CFG_ERR_IO;

    /* --- 1. 最新那条在哪（要它的 seq，也要知道往后写哪儿）--- */
    int      newest     = -1;
    uint32_t newest_seq = 0;
    int rc = find_newest((uint32_t)sizeof(*in), &newest, &newest_seq, NULL);
    if (rc != CFG_OK && rc != CFG_ERR_NO_CFG) return rc;

    /* --- 2. 下一条写哪儿 --- */
    int      rec = (newest + 1) % (int)CFG_LOG_RECS;
    uint32_t off = rec_off(rec);

    if (!is_erased(off)) {
        if ((rec % (int)CFG_REC_PER_SECTOR) != 0) {
            uint32_t sec = (uint32_t)(rec / (int)CFG_REC_PER_SECTOR) + 1u;
            if (sec >= CFG_LOG_SECTORS) sec = 0;
            rec = (int)(sec * CFG_REC_PER_SECTOR);
            off = rec_off(rec);
        }
        if (!is_erased(off)) {
            uint32_t sec_off = s_base_off
                             + (uint32_t)(rec / (int)CFG_REC_PER_SECTOR)
                               * CFG_SECTOR_BYTES;
            io_erase(sec_off, CFG_SECTOR_BYTES);
        }
    }

    /* --- 4. 组一条记录（补 0 到整条记录长度，program 长度必须是 256 的倍数）--- */
    static uint8_t buf[CFG_PROG_BYTES];   /* static：不占栈（见 probe_rec 的说明） */
    memset(buf, 0, sizeof(buf));
    memcpy(buf + sizeof(cfg_hdr_t), in, sizeof(*in));

    cfg_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.magic       = CFG_MAGIC;
    h.seq         = newest_seq + 1u;
    h.version     = CFG_VERSION;
    h.payload_len = (uint16_t)sizeof(*in);
    h.payload_crc = cfg_crc16(in, (uint32_t)sizeof(*in));
    h.hdr_crc     = cfg_crc16(&h, 14);
    memcpy(buf, &h, sizeof(h));

    io_program(off, buf, sizeof(buf));

    cfg_hdr_t back;
    int valid = 0;
    if (probe_rec(rec, &back, &valid) != CFG_OK || !valid) return CFG_ERR_IO;

    s_last_slot = (uint16_t)rec;
    s_last_seq  = back.seq;
    return CFG_OK;
}

uint32_t cfg_store_seq(void)
{
    return s_last_seq;
}
