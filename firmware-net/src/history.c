/* SPDX-License-Identifier: MIT */
#include "history.h"
#include "fan_profile.h"

#include <string.h>

#include "pico/time.h"

/* 环形缓冲：10 路 × 1800 点 × 4 B = 72 000 B（约占 512 KB RAM 的 14%）。 */
static uint32_t s_buf[PROFILE_CH_MAX][HIST_POINTS];

static uint16_t s_head;      /* 下一个写入位置 */
static uint16_t s_len;       /* 已有多少点 */

static uint32_t s_last_ms;
static uint32_t s_acc_ms;
static uint16_t s_n;                              /* 本窗口累计了几拍 */
static uint32_t s_sum_rpm[PROFILE_CH_MAX];
static uint32_t s_sum_duty[PROFILE_CH_MAX];
static uint32_t s_sum_t10[PROFILE_CH_MAX];
static uint16_t s_tn[PROFILE_CH_MAX];              /* 本窗口有效温度样本数 */

static void push_slot(void)
{
    for (uint8_t i = 0; i < PROFILE_CH_MAX; i++) {
        uint32_t rpm = s_n ? s_sum_rpm[i] / s_n : 0u;
        if (rpm > 0x1FFFu) rpm = 0x1FFFu;

        uint32_t duty = s_n ? s_sum_duty[i] / s_n : 0u;
        if (duty > 0x7Fu) duty = 0x7Fu;

        uint32_t t10 = HIST_T10_NONE;
        if (s_tn[i]) {
            t10 = s_sum_t10[i] / s_tn[i];
            if (t10 > 0xFFEu) t10 = 0xFFEu;
        }

        s_buf[i][s_head] = rpm | (duty << 13) | (t10 << 20);

        s_sum_rpm[i]  = 0u;
        s_sum_duty[i] = 0u;
        s_sum_t10[i]  = 0u;
        s_tn[i]       = 0u;
    }
    s_n = 0u;

    s_head = (uint16_t)((s_head + 1u) % HIST_POINTS);
    if (s_len < HIST_POINTS) s_len++;
}

/* 丢掉本窗口已累计的样本（探测期/稳定期用） */
static void drop_accum(void)
{
    for (uint8_t i = 0; i < PROFILE_CH_MAX; i++) {
        s_sum_rpm[i]  = 0u;
        s_sum_duty[i] = 0u;
        s_sum_t10[i]  = 0u;
        s_tn[i]       = 0u;
    }
    s_n = 0u;
    s_acc_ms = 0u;
}

void history_tick(void)
{
    uint32_t now = (uint32_t)to_ms_since_boot(get_absolute_time());
    if (s_last_ms == 0u) { s_last_ms = now; return; }   /* 首拍只对齐时基 */

    uint32_t dt = now - s_last_ms;
    if (dt < 100u) return;                              /* 100 ms 粒度累计就够 */
    s_last_ms = now;

    if (profile_probe_holdoff()) { drop_accum(); return; }

    s_acc_ms += dt;
    s_n++;

    uint8_t nch = (g_prof_count < PROFILE_CH_MAX) ? g_prof_count : PROFILE_CH_MAX;
    for (uint8_t i = 0; i < nch; i++) {
        s_sum_rpm[i]  += g_prof[i].rpm;
        s_sum_duty[i] += g_prof[i].duty_out;
        if (g_prof[i].temp_c_x10 >= 0) {                /* <0 = 探头无效，不计入 */
            s_sum_t10[i] += (uint32_t)g_prof[i].temp_c_x10;
            s_tn[i]++;
        }
    }

    if (s_acc_ms >= HIST_SLOT_MS) {
        push_slot();
        s_acc_ms = 0u;
    }
}

uint16_t history_points(void)
{
    return s_len;
}

uint16_t history_bucket(uint8_t ch, uint32_t *out, uint16_t max_pts, uint16_t *pt_ms)
{
    if (pt_ms) *pt_ms = HIST_SLOT_MS;
    if (ch >= PROFILE_CH_MAX || s_len == 0u || max_pts == 0u) return 0u;

    /* 桶大小：数据多就一桶多点，保证返回点数不超过 max_pts。 */
    uint16_t bucket = (uint16_t)((s_len + max_pts - 1u) / max_pts);
    if (bucket == 0u) bucket = 1u;

    uint16_t n = (uint16_t)((s_len + bucket - 1u) / bucket);
    if (n > max_pts) n = max_pts;

    /* 最旧一点在环里的位置 */
    uint16_t base = (uint16_t)((s_head + HIST_POINTS - s_len) % HIST_POINTS);

    for (uint16_t b = 0; b < n; b++) {
        uint16_t i0 = (uint16_t)(b * bucket);
        uint16_t i1 = (uint16_t)(i0 + bucket);
        if (i1 > s_len) i1 = s_len;

        uint32_t sr = 0u, sd = 0u, st = 0u;
        uint16_t cnt = 0u, tc = 0u;

        for (uint16_t i = i0; i < i1; i++) {
            uint32_t v = s_buf[ch][(base + i) % HIST_POINTS];
            sr += HIST_RPM(v);
            sd += HIST_DUTY(v);
            uint16_t t = HIST_T10(v);
            if (t != HIST_T10_NONE) { st += t; tc++; }
            cnt++;
        }
        if (cnt == 0u) cnt = 1u;                     /* 理论上不会走到 */

        uint32_t tavg = tc ? (st / tc) : (uint32_t)HIST_T10_NONE;
        out[b] = (sr / cnt) | ((sd / cnt) << 13) | (tavg << 20);
    }

    if (pt_ms) *pt_ms = (uint16_t)(bucket * HIST_SLOT_MS);
    return n;
}
