/* SPDX-License-Identifier: MIT */
#include "ds18b20.h"
#include "onewire.h"
#include "board.h"
#include "pico/stdlib.h"
#include "hardware/timer.h"

#include <string.h>

/* DS18B20 / GX1832D 共用命令字 */
#define CMD_SKIP_ROM      0xCC
#define CMD_CONVERT_T     0x44
#define CMD_READ_SCRATCH  0xBE

#define TEMP_READ_ATTEMPTS   3   /* 单次读取最多重试次数 */
#define TEMP_FAIL_LIMIT      3   /* 连续失败多少轮判为离线 */

/* 12 位补码 ×16 的合理区间：-60 ℃ .. +150 ℃ */
#define TEMP_RAW_MIN       (-960)
#define TEMP_RAW_MAX        (2400)

/* 每个 1-Wire 操作只有几十~几百 us，但序列要跨多次主循环推进，不能忙等 */
enum {
    SEQ_IDLE = 0,
    SEQ_CV_RESET,        /* 已启动 reset，等复位时隙结束后取 presence */
    SEQ_CV_WRITE_CC,     /* 已启动写 0xCC */
    SEQ_CV_WRITE_44,     /* 已启动写 0x44，完成后打开强上拉、等转换 */
    SEQ_RD_RESET,        /* 读尝试：已启动 reset */
    SEQ_RD_WRITE_CC,
    SEQ_RD_WRITE_BE,
    SEQ_RD_READ_BYTE,    /* 已启动读 1 字节，循环 9 次 */
};

typedef struct {
    onewire_t   ow;         /* 本通道独占一条 1-Wire 总线（PIO SM） */
    bool        strong;     /* 转换期间推挽拉高（寄生供电器件） */
    uint16_t    conv_ms;    /* 本通道转换时间 */
    bool        cycle_due;  /* 本轮 1 s 网格要启动一次转换 */
    uint32_t    cycle_ms;   /* 网格时刻（算 ready_ms 用） */
    bool        pending;    /* 已发 CONVERT，等到点读 */
    uint32_t    ready_ms;   /* 转换完成、可以读的时刻 */
    uint8_t     seq;        /* 内部序列状态 */
    uint8_t     attempt;    /* 读重试计数 */
    uint8_t     byte_i;     /* 暂存器已读字节数 */
    uint8_t     last;       /* 最近一次失败原因（重试/最终失败用） */
    int16_t     cand;       /* CRC 不符但读数一致的候选原始值 */
    bool        have_cand;
    uint8_t     sp[9];      /* 本轮 9 字节暂存器 */
    uint32_t    next_cmd_us;/* 复位时隙结束、可以发下一条命令的时刻 */
    uint8_t     fail;       /* 连续失败轮数 */
    int16_t     temp;       /* 原始值（有符号 ×16） */
    bool        valid;
    temp_diag_t diag;
} temp_dev_t;

static temp_dev_t s_dev[BOARD_TEMP_COUNT];

/* 四张表都来自 board.h，下标 = 逻辑通道号 = 协议 0x09 的 idx */
static const uint8_t     s_pin[BOARD_TEMP_COUNT]     = BOARD_TEMP_PIN_INIT;
static const uint16_t    s_conv_ms[BOARD_TEMP_COUNT] = BOARD_TEMP_CONV_MS_INIT;
static const char *const s_name[BOARD_TEMP_COUNT]    = BOARD_TEMP_NAME_INIT;
static const uint8_t     s_strong[BOARD_TEMP_COUNT]  = BOARD_TEMP_STRONGPULLUP_INIT;

static uint32_t s_next_cycle_ms;    /* 下一轮 CONVERT 的时刻（1 s 网格） */

/* Dallas / Maxim CRC8（x^8 + x^5 + x^4 + 1，反射形式 0x8C） */
static uint8_t crc8(const uint8_t *data, int len)
{
    uint8_t crc = 0;
    for (int i = 0; i < len; i++) {
        uint8_t inbyte = data[i];
        for (int j = 0; j < 8; j++) {
            uint8_t mix = (crc ^ inbyte) & 0x01;
            crc >>= 1;
            if (mix) crc ^= 0x8C;
            inbyte >>= 1;
        }
    }
    return crc;
}

static bool all_bytes_equal(const uint8_t *p, int n)
{
    for (int i = 1; i < n; i++) if (p[i] != p[0]) return false;
    return true;
}

/* 复位失败时区分"没器件"和"线被拉死" */
static uint8_t reason_of_bus(onewire_t *ow)
{
    return onewire_line_high(ow) ? TEMP_NO_DEVICE : TEMP_BUS_LOW;
}

static void temp_mark_fail(temp_dev_t *d, uint8_t reason)
{
    d->diag.reason = reason;
    if (d->fail < 255u) d->fail++;
    if (d->fail >= TEMP_FAIL_LIMIT) {
        d->valid = false;
        d->temp  = DS18B20_INVALID;
    }
}

/* ---------------- 非阻塞序列推进 ---------------- */

/* 启动 reset，并记下整个复位时隙的结束时刻（之后才能发 SD/命令） */
static void start_reset_op(temp_dev_t *d, uint8_t seq)
{
    onewire_start_reset(&d->ow);
    d->next_cmd_us = time_us_32() + ONEWIRE_RESET_SLOT_US;
    d->seq = seq;
}

static void read_ok(temp_dev_t *d, int16_t raw)
{
    d->temp        = raw;
    d->fail        = 0;
    d->valid       = true;
    d->diag.reason = TEMP_OK;
    d->pending     = false;
    d->seq         = SEQ_IDLE;
}

static void read_fail_final(temp_dev_t *d)
{
    d->pending = false;
    temp_mark_fail(d, d->last);
    d->seq = SEQ_IDLE;
}

static void read_retry(temp_dev_t *d, uint8_t reason)
{
    d->last = reason;
    if (++d->attempt >= TEMP_READ_ATTEMPTS) {
        read_fail_final(d);
        return;
    }
    start_reset_op(d, SEQ_RD_RESET);
}

/* 9 字节读完：与原来阻塞版本的判定完全一致 */
static void eval_scratchpad(temp_dev_t *d)
{
    memcpy(d->diag.bytes, d->sp, 9);
    d->diag.crc_ok = (crc8(d->sp, 8) == d->sp[8]);   /* CRC 是前 8 字节的校验值，不含第 9 字节本身 */

    if (all_bytes_equal(d->sp, 9)) {            /* 全 00 / 全 FF：总线悬空或短路 */
        read_retry(d, TEMP_NODATA);
        return;
    }

    int16_t raw = (int16_t)(((uint16_t)d->sp[1] << 8) | d->sp[0]);
    if (raw < TEMP_RAW_MIN || raw > TEMP_RAW_MAX) {
        read_retry(d, TEMP_RANGE);
        return;
    }

    if (d->diag.crc_ok) {
        d->diag.crc_nonstandard = false;
        read_ok(d, raw);
        return;
    }

    /* CRC 不符但两次读数完全一致：认为数据是真的，只是 CRC 字段定义不同（兼容片） */
    if (d->have_cand && d->cand == raw) {
        d->diag.crc_nonstandard = true;
        read_ok(d, raw);
        return;
    }
    d->cand      = raw;
    d->have_cand = true;
    read_retry(d, TEMP_CRC);
}

static void start_convert_seq(temp_dev_t *d, uint32_t now_ms)
{
    d->cycle_ms = now_ms;
    start_reset_op(d, SEQ_CV_RESET);
}

static void start_read_seq(temp_dev_t *d)
{
    /* 转换期间强上拉把总线推挽拉高，读之前必须放开（onewire_start_reset 内部处理） */
    d->pending   = false;
    d->attempt   = 0;
    d->last      = TEMP_CRC;
    d->have_cand = false;
    d->cand      = 0;
    start_reset_op(d, SEQ_RD_RESET);
}

static void temp_step(temp_dev_t *d, uint32_t now_ms)
{
    if (d->seq == SEQ_IDLE) {
        if (d->cycle_due) {
            d->cycle_due = false;
            start_convert_seq(d, d->cycle_ms);
            return;
        }
        if (d->pending && (int32_t)(now_ms - d->ready_ms) >= 0) {
            start_read_seq(d);
        }
        return;
    }

    uint32_t raw = 0;

    switch (d->seq) {
    case SEQ_CV_RESET:
    case SEQ_RD_RESET: {
        /* 先等完整复位时隙（1000 us，程序实际约 983 us 跑到 end） */
        if ((int32_t)(time_us_32() - d->next_cmd_us) < 0) return;
        if (!onewire_poll(&d->ow, &raw)) return;

        /* 采样位在 bit31：0 = 总线被器件拉低 = presence */
        bool present = ((raw & 0x80000000u) == 0u);
        if (!present) {
            d->diag.presence = false;
            uint8_t reason = reason_of_bus(&d->ow);
            if (d->seq == SEQ_CV_RESET) {
                d->pending = false;
                temp_mark_fail(d, reason);
                d->seq = SEQ_IDLE;
            } else {
                read_retry(d, reason);
            }
            return;
        }
        d->diag.presence = true;
        onewire_start_write(&d->ow, CMD_SKIP_ROM);
        d->seq = (d->seq == SEQ_CV_RESET) ? SEQ_CV_WRITE_CC : SEQ_RD_WRITE_CC;
        return;
    }

    case SEQ_CV_WRITE_CC:
        if (!onewire_poll(&d->ow, NULL)) return;
        onewire_start_write(&d->ow, CMD_CONVERT_T);
        d->seq = SEQ_CV_WRITE_44;
        return;

    case SEQ_CV_WRITE_44:
        if (!onewire_poll(&d->ow, NULL)) return;
        /* 寄生供电：转换期间由主机把总线拉高供电（三线器件无副作用） */
        if (d->strong) onewire_strong_pullup(&d->ow, true);
        d->pending  = true;
        d->ready_ms = d->cycle_ms + d->conv_ms;
        d->seq      = SEQ_IDLE;
        return;

    case SEQ_RD_WRITE_CC:
        if (!onewire_poll(&d->ow, NULL)) return;
        onewire_start_write(&d->ow, CMD_READ_SCRATCH);
        d->seq = SEQ_RD_WRITE_BE;
        return;

    case SEQ_RD_WRITE_BE:
        if (!onewire_poll(&d->ow, NULL)) return;
        d->byte_i = 0;
        onewire_start_read(&d->ow);
        d->seq = SEQ_RD_READ_BYTE;
        return;

    case SEQ_RD_READ_BYTE:
        if (!onewire_poll(&d->ow, &raw)) return;
        d->sp[d->byte_i++] = (uint8_t)(raw >> 24);
        if (d->byte_i < 9u) {
            onewire_start_read(&d->ow);
            return;
        }
        eval_scratchpad(d);
        return;

    default:
        d->seq = SEQ_IDLE;
        return;
    }
}

/* ---------------- 对外接口 ---------------- */

void ds18b20_init(void)
{
    for (int i = 0; i < BOARD_TEMP_COUNT; i++) {
        temp_dev_t *d = &s_dev[i];
        memset(d, 0, sizeof(*d));
        d->strong  = (s_strong[i] != 0);
        d->conv_ms = s_conv_ms[i];
        onewire_init(&d->ow, s_pin[i]);
        d->ready_ms = 0;
        d->pending  = false;
        d->fail     = 0;
        d->temp     = DS18B20_INVALID;
        d->valid    = false;
        d->diag.reason  = TEMP_OK;
        d->diag.rise_us = onewire_rise_us(&d->ow);
    }
    s_next_cycle_ms = 0;    /* 0 = 第一次 tick 立刻开始采样 */
}

void ds18b20_tick(void)
{
    uint32_t now = to_ms_since_boot(get_absolute_time());

    /* ---- 1) 到 1 s 网格：给两路各排一次转换（实际转换序列由各自 SM 非阻塞推进） ---- */
    if (s_next_cycle_ms == 0u || (int32_t)(now - s_next_cycle_ms) >= 0) {
        for (int i = 0; i < BOARD_TEMP_COUNT; i++) {
            s_dev[i].cycle_due = true;
            s_dev[i].cycle_ms  = now;
        }

        if (s_next_cycle_ms == 0u) {
            s_next_cycle_ms = now + BOARD_TEMP_PERIOD_MS;
        } else {
            s_next_cycle_ms += BOARD_TEMP_PERIOD_MS;
            /* 落后超过一轮（被别的事情卡住）：重新对齐，不要补跑 */
            if ((int32_t)(now - s_next_cycle_ms) >= 0) {
                s_next_cycle_ms = now + BOARD_TEMP_PERIOD_MS;
            }
        }
    }

    /* ---- 2) 推进各自序列（转换 -> 等 ready_ms -> 读取）---- */
    for (int i = 0; i < BOARD_TEMP_COUNT; i++) {
        temp_step(&s_dev[i], now);
    }
}

int16_t ds18b20_get_temp(uint8_t index)
{
    if (index >= BOARD_TEMP_COUNT) return DS18B20_INVALID;
    return s_dev[index].temp;
}

bool ds18b20_is_valid(uint8_t index)
{
    if (index >= BOARD_TEMP_COUNT) return false;
    return s_dev[index].valid;
}

void ds18b20_get_diag(uint8_t index, temp_diag_t *out)
{
    if (index >= BOARD_TEMP_COUNT || out == NULL) return;
    *out = s_dev[index].diag;
}
