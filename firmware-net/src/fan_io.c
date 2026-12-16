/* SPDX-License-Identifier: MIT */
#include "fan_io.h"

#include "hardware/pwm.h"
#include "hardware/gpio.h"
#include "hardware/clocks.h"
#include "hardware/irq.h"
#include "pico/time.h"

#include <string.h>

#define FAN_IO_NUM_SLICES   12          /* RP2350 共 12 条 PWM slice（GPIO0-47 只用到 0-11 的低半段） */
#define FAN_IO_MAX_GPIO     30          /* RP2354A；查表数组留到 64 以免越界 */

/* ---- 引脚表（单一来源：board.h） ---- */
static const uint8_t s_pwm_gpio[BOARD_FAN_COUNT]  = BOARD_FAN_PWM_GPIO_INIT;
static const uint8_t s_tach_gpio[BOARD_FAN_COUNT] = BOARD_FAN_TACH_GPIO_INIT;

/* ---- PWM 状态 ---- */
static uint32_t s_slice_top[FAN_IO_NUM_SLICES];      /* 各 slice 的 TOP（= period-1），换算 level 用 */
static uint8_t  s_duty[BOARD_FAN_COUNT];             /* 当前实际输出（百分比 0..100） */
static uint8_t  s_target[BOARD_FAN_COUNT];           /* 目标输出（百分比 0..100，ramp 终点） */
static uint32_t s_ramp_start_ms[BOARD_FAN_COUNT];    /* 该通道允许开始爬升的时刻（错峰） */

/* ---- TACH 状态（前 4 个由 ISR 写，注意 volatile） ---- */
static volatile uint32_t s_tach_period_us[BOARD_FAN_COUNT];    /* 滤波后的周期 */
static volatile uint32_t s_tach_last_us[BOARD_FAN_COUNT];      /* 上一个被接受的边沿时刻 */
static volatile uint32_t s_tach_last_edge_ms[BOARD_FAN_COUNT]; /* 停转判定用 */
static volatile uint32_t s_tach_edges[BOARD_FAN_COUNT];        /* 累计边沿数，调试用 */
static volatile uint32_t s_tach_hist[BOARD_FAN_COUNT][2];      /* 中值滤波用的前两个原始周期 */

static uint16_t s_rpm[BOARD_FAN_COUNT];              /* tick 算好的快照，协议层只读这里 */

/* GPIO -> 逻辑通道号，-1 表示不是 TACH 脚。ISR 里 O(1) 查表，不做循环 */
static int8_t s_tach_ch_of_gpio[64];

static uint32_t s_last_ramp_ms;
static uint32_t s_last_rpm_ms;

static inline uint32_t fan_median3(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t lo = (a < b) ? a : b;
    uint32_t hi = (a < b) ? b : a;
    if (c < lo) return lo;
    if (c > hi) return hi;
    return c;
}

static inline uint32_t fan_now_ms(void)
{
    /* 用 64 位微秒换算：time_us_32()/1000 在 71.6 分钟回绕的瞬间会产生跳变，
     * 与上次边沿时刻相减会得到巨大 idle；64 位源换算成 32 位毫秒只在 49.7 天回绕，
     * 无符号差值始终正确。 */
    return (uint32_t)(time_us_64() / 1000u);
}

static void fan_apply_duty(uint8_t ch)
{
    uint8_t  g     = s_pwm_gpio[ch];
    uint     slice = pwm_gpio_to_slice_num(g);
    uint     chan  = pwm_gpio_to_channel(g);
    uint32_t level = ((uint32_t)(100u - s_duty[ch]) * (s_slice_top[slice] + 1u)) / 100u;

    pwm_set_chan_level(slice, chan, (uint16_t)level);
}

static void __not_in_flash_func(fan_tach_irq)(uint gpio, uint32_t events)
{
    if ((events & GPIO_IRQ_EDGE_RISE) == 0u) return;
    if (gpio >= FAN_IO_MAX_GPIO) return;

    int8_t ch = s_tach_ch_of_gpio[gpio];
    if (ch < 0) return;

    uint32_t now_us = time_us_32();
    uint32_t dt     = now_us - s_tach_last_us[ch];   /* 无符号差分：time_us_32 约 71.6 分钟回绕，靠模运算自动正确 */

    /* 振铃/串扰：直接丢弃，且**不动基线**，见文件头说明 */
    if (dt < FAN_IO_TACH_MIN_INTERVAL_US) return;

    s_tach_last_us[ch]      = now_us;
    s_tach_last_edge_ms[ch] = (uint32_t)(time_us_64() / 1000u);   /* 与 fan_now_ms() 同源，避免 71.6 分钟回绕跳变 */
    s_tach_edges[ch]++;

    if (dt >= FAN_IO_TACH_RESYNC_US) {
        /* 刚从停转恢复：这次间隔没有代表性，清掉等下一个真实周期 */
        s_tach_period_us[ch] = 0;
        s_tach_hist[ch][0]   = 0;
        s_tach_hist[ch][1]   = 0;
        return;
    }

    /* 中值滤波：一次丢边沿会让周期翻倍，中值 3 能把这种孤立异常顶掉 */
    uint32_t raw;
    uint32_t h0 = s_tach_hist[ch][0];
    uint32_t h1 = s_tach_hist[ch][1];
    if (h0 == 0u || h1 == 0u) {
        raw = dt;                                   /* 刚起步，历史不足，直接用 */
    } else {
        raw = fan_median3(h0, h1, dt);
    }
    s_tach_hist[ch][1] = h0;    /* 历史后移：新值进 [0]，原 [0] 落到 [1] */
    s_tach_hist[ch][0] = dt;

    /* 一阶低通：period = (period*3 + raw)/4，约 4 个周期的响应时间 */
    uint32_t f = s_tach_period_us[ch];
    s_tach_period_us[ch] = f ? ((f * 3u + raw) / 4u) : raw;
}

void fan_io_init(void)
{
    memset(s_tach_ch_of_gpio, -1, sizeof(s_tach_ch_of_gpio));

    /* --- 计算 wrap：优先 clkdiv=1，只有主频高到 TOP 溢出了才加整数分频 --- */
    uint32_t clk_sys_hz = clock_get_hz(clk_sys);
    uint32_t period     = clk_sys_hz / BOARD_FAN_PWM_FREQ_HZ;
    uint8_t  clkdiv_int = 1;
    while (period > 65536u) {
        clkdiv_int++;
        period = clk_sys_hz / ((uint32_t)BOARD_FAN_PWM_FREQ_HZ * clkdiv_int);
    }
    if (period == 0u) period = 1u;
    uint32_t top = period - 1u;

    bool slice_done[FAN_IO_NUM_SLICES];
    memset(slice_done, 0, sizeof(slice_done));

    uint32_t now_ms = fan_now_ms();

    /* --- PWM --- */
    for (uint8_t ch = 0; ch < BOARD_FAN_COUNT; ch++) {
        uint8_t g     = s_pwm_gpio[ch];
        uint    slice = pwm_gpio_to_slice_num(g);

        gpio_set_function(g, GPIO_FUNC_PWM);

        if (!slice_done[slice]) {
            s_slice_top[slice] = top;

            pwm_config cfg = pwm_get_default_config();
            if (clkdiv_int > 1u) pwm_config_set_clkdiv_int(&cfg, clkdiv_int);
            pwm_config_set_wrap(&cfg, (uint16_t)top);
            pwm_init(slice, &cfg, true);   /* 使能整个 slice：A/B 两路同时开始计时 */

            slice_done[slice] = true;
        }

        s_duty[ch]          = 0;
        fan_apply_duty(ch);

        s_target[ch]        = (uint8_t)FAN_IO_BOOT_DUTY;
        s_ramp_start_ms[ch] = now_ms + (uint32_t)ch * FAN_IO_RAMP_STAGGER_MS;
    }

    /* --- TACH --- */
    for (uint8_t ch = 0; ch < BOARD_FAN_COUNT; ch++) {
        uint8_t g = s_tach_gpio[ch];

        s_tach_ch_of_gpio[g] = (int8_t)ch;

        s_tach_period_us[ch]    = 0;
        s_tach_last_us[ch]      = 0;
        s_tach_last_edge_ms[ch] = 0;
        s_tach_edges[ch]        = 0;
        s_tach_hist[ch][0]      = 0;
        s_tach_hist[ch][1]      = 0;
        s_rpm[ch]               = 0;

        gpio_init(g);                       /* 默认就是 SIO 输入 */
        gpio_set_dir(g, GPIO_IN);
        gpio_pull_up(g);                    /* 兜底：外部 10k 上拉没贴时也不会悬空乱跳 */
        gpio_set_input_hysteresis_enabled(g, true);
    }

    /* 回调必须先注册再使能，否则早期边沿会落到 SDK 的空回调上 */
    gpio_set_irq_callback(&fan_tach_irq);
    for (uint8_t ch = 0; ch < BOARD_FAN_COUNT; ch++) {
        gpio_set_irq_enabled(s_tach_gpio[ch], GPIO_IRQ_EDGE_RISE, true);
    }

    irq_set_enabled(IO_IRQ_BANK0, true);

    s_last_ramp_ms = now_ms;
    s_last_rpm_ms  = now_ms;
}

static void fan_ramp_step(uint32_t now_ms)
{
    for (uint8_t ch = 0; ch < BOARD_FAN_COUNT; ch++) {
        /* 错峰：还没轮到这一路（用有符号差值，能跨越 49 天回绕） */
        if ((int32_t)(now_ms - s_ramp_start_ms[ch]) < 0) continue;

        uint8_t cur = s_duty[ch];
        uint8_t tgt = s_target[ch];
        if (cur == tgt) continue;

        if (tgt > cur) {
            cur = ((uint8_t)(tgt - cur) <= FAN_IO_RAMP_STEP) ? tgt
                                                            : (uint8_t)(cur + FAN_IO_RAMP_STEP);
        } else {
            cur = ((uint8_t)(cur - tgt) <= FAN_IO_RAMP_STEP) ? tgt
                                                            : (uint8_t)(cur - FAN_IO_RAMP_STEP);
        }

        s_duty[ch] = cur;
        fan_apply_duty(ch);
    }
}

static void fan_update_rpm(uint32_t now_ms)
{
    for (uint8_t ch = 0; ch < BOARD_FAN_COUNT; ch++) {
        uint32_t period = s_tach_period_us[ch];
        uint32_t idle   = now_ms - s_tach_last_edge_ms[ch];

        /* 周期未知，或超过 1s 没有边沿：停转 / 堵转 / 空位，一律报 0 */
        if (period == 0u || idle >= FAN_IO_TACH_TIMEOUT_MS) {
            s_rpm[ch] = 0;
            continue;
        }

        uint32_t rpm = 60000000u / (period * FAN_IO_TACH_PPR);
        if (rpm > 0xFFFFu) rpm = 0xFFFFu;
        s_rpm[ch] = (uint16_t)rpm;
    }
}

void fan_io_tick(void)
{
    uint32_t now_ms = fan_now_ms();

    if (now_ms - s_last_ramp_ms >= FAN_IO_RAMP_PERIOD_MS) {
        s_last_ramp_ms = now_ms;
        fan_ramp_step(now_ms);
    }

    if (now_ms - s_last_rpm_ms >= FAN_IO_RPM_UPDATE_MS) {
        s_last_rpm_ms = now_ms;
        fan_update_rpm(now_ms);
    }
}

uint16_t fan_io_get_rpm(uint8_t index)
{
    return (index < BOARD_FAN_COUNT) ? s_rpm[index] : 0;
}

void fan_io_get_all_rpm(uint16_t *out, uint8_t len)
{
    if (!out) return;
    for (uint8_t i = 0; i < len; i++) {
        out[i] = (i < BOARD_FAN_COUNT) ? s_rpm[i] : 0;
    }
}

void fan_io_set_pwm(uint8_t index, uint8_t pct)
{
    if (index >= BOARD_FAN_COUNT) return;
    if (pct > 100u) pct = 100u;

    s_target[index] = pct;

    if (pct == 0u) {
        s_duty[index] = 0;
        fan_apply_duty(index);
    }
}

void fan_io_set_all_pwm(uint8_t pct)
{
    for (uint8_t i = 0; i < BOARD_FAN_COUNT; i++) fan_io_set_pwm(i, pct);
}

void fan_io_set_rpm(uint8_t index, uint16_t rpm)
{
    if (rpm > FAN_IO_RPM_MAX) rpm = FAN_IO_RPM_MAX;
    fan_io_set_pwm(index, (uint8_t)((uint32_t)rpm * 100u / FAN_IO_RPM_MAX));
}

uint8_t fan_io_get_fan_count(void)
{
    return BOARD_FAN_COUNT;
}

uint32_t fan_io_get_edges(uint8_t index)
{
    return (index < BOARD_FAN_COUNT) ? s_tach_edges[index] : 0u;
}

/* 滤波后的 TACH 周期（us），0 = 还没测到过。诊断用。 */
uint32_t fan_io_get_period_us(uint8_t index)
{
    return (index < BOARD_FAN_COUNT) ? s_tach_period_us[index] : 0u;
}
