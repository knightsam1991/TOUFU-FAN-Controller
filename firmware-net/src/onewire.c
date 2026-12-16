/* SPDX-License-Identifier: MIT */
#include "onewire.h"
#include "onewire.pio.h"

#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "hardware/pio.h"

/*
 * 1-Wire 时序外设：PIO0 上的 onewire 程序（32 条指令占满程序区），
 * 每路总线一个 SM，SM 时钟 1 MHz（1 cycle = 1 us）。
 *
 * 每种操作启动前用 pio_sm_init() 重新装载配置并清空 FIFO：
 *   reset : in  autopush，阈值 1（采样 presence 那 1 位）
 *   write : out autopull，阈值 8（每个 TX FIFO 字发 8 位，LSB 先）
 *   read  : in  autopush，阈值 8（每 8 位自动推入 RX FIFO）
 * 写操作只给 8 位，但 autopull 在第 8 个 out 后还会再拉一个字，
 * 所以启动前向 TX FIFO 压 “字节 + 0 哨兵” 两个字，避免 SM 在第 8 位尾部停住。
 */

static PIO     s_pio    = pio0;
static uint8_t s_offset = 0;
static bool    s_loaded = false;

static pio_sm_config ow_make_config(const onewire_t *ow, uint in_thresh, bool in_autopush,
                                    uint out_thresh, bool out_autopull)
{
    pio_sm_config c = onewire_program_get_default_config(ow->offset);
    sm_config_set_set_pins(&c, ow->pin, 1);
    sm_config_set_in_pins(&c, ow->pin);
    sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / 1000000.0f);
    sm_config_set_in_shift(&c, true, in_autopush, in_thresh);
    sm_config_set_out_shift(&c, true, out_autopull, out_thresh);
    return c;
}

static void ow_begin(onewire_t *ow, const pio_sm_config *cfg, uint entry)
{
    pio_sm_set_enabled(ow->pio, ow->sm, false);
    pio_sm_init(ow->pio, ow->sm, (uint)ow->offset + entry, cfg);
}

void onewire_init(onewire_t *ow, uint8_t pin)
{
    ow->pio    = s_pio;
    ow->pin    = pin;
    ow->active = false;
    ow->strong = false;

    if (!s_loaded) {
        s_offset = (uint8_t)pio_add_program(s_pio, &onewire_program);
        s_loaded = true;
    }
    ow->offset = s_offset;
    ow->sm     = (uint8_t)pio_claim_unused_sm(s_pio, true);

    gpio_init(pin);
    gpio_put(pin, 1);
    gpio_set_dir(pin, GPIO_IN);
    gpio_pull_up(pin);
    gpio_set_input_enabled(pin, true);
    pio_gpio_init(s_pio, pin);

    /* 让 SM 先停在 reset 入口，pindirs 保持输入，等第一次操作再启动 */
    pio_sm_config c = ow_make_config(ow, 1, true, 8, true);
    pio_sm_init(s_pio, ow->sm, (uint)ow->offset + onewire_offset_reset, &c);
}

void onewire_start_reset(onewire_t *ow)
{
    if (ow->strong) onewire_strong_pullup(ow, false);
    pio_sm_config c = ow_make_config(ow, 1, true, 8, true);
    ow_begin(ow, &c, onewire_offset_reset);
    pio_sm_set_enabled(ow->pio, ow->sm, true);
    ow->active = true;
}

void onewire_start_write(onewire_t *ow, uint8_t byte)
{
    if (ow->strong) onewire_strong_pullup(ow, false);
    pio_sm_config c = ow_make_config(ow, 32, false, 8, true);
    ow_begin(ow, &c, onewire_offset_write);
    pio_sm_put(ow->pio, ow->sm, (uint32_t)byte);   /* 低 8 位先发 */
    pio_sm_put(ow->pio, ow->sm, 0u);               /* 哨兵：满足第 8 位后的 autopull */
    pio_sm_set_enabled(ow->pio, ow->sm, true);
    ow->active = true;
}

void onewire_start_read(onewire_t *ow)
{
    if (ow->strong) onewire_strong_pullup(ow, false);
    pio_sm_config c = ow_make_config(ow, 8, true, 32, false);
    ow_begin(ow, &c, onewire_offset_read);
    pio_sm_set_enabled(ow->pio, ow->sm, true);
    ow->active = true;
}

bool onewire_poll(onewire_t *ow, uint32_t *raw)
{
    if (raw) *raw = 0u;
    if (!ow->active) return true;

    /* 程序结束时停在 end 自循环：PC 到 end 即操作完成（约 0.55 ms 后） */
    if (pio_sm_get_pc(ow->pio, ow->sm) !=
        (uint8_t)((uint)ow->offset + onewire_offset_end)) {
        return false;
    }

    pio_sm_set_enabled(ow->pio, ow->sm, false);
    ow->active = false;
    if (raw && !pio_sm_is_rx_fifo_empty(ow->pio, ow->sm))
        *raw = pio_sm_get(ow->pio, ow->sm);
    return true;
}

void onewire_strong_pullup(onewire_t *ow, bool on)
{
    if (on) {
        if (ow->strong) return;
        pio_sm_set_enabled(ow->pio, ow->sm, false);
        gpio_set_function(ow->pin, GPIO_FUNC_SIO);
        gpio_put(ow->pin, 1);
        gpio_set_dir(ow->pin, GPIO_OUT);
        ow->strong = true;
    } else {
        if (!ow->strong) return;
        gpio_put(ow->pin, 1);
        gpio_set_dir(ow->pin, GPIO_IN);
        pio_gpio_init(ow->pio, ow->pin);   /* 交回 PIO（SM 此时 pindirs=0，引脚是输入） */
        ow->strong = false;
    }
}

bool onewire_line_high(onewire_t *ow)
{
    return gpio_get(ow->pin) != 0;
}

uint32_t onewire_rise_us(onewire_t *ow)
{
    /* 开机自检用一次：临时把引脚切回 SIO 推挽，测完交还 PIO */
    pio_sm_set_enabled(ow->pio, ow->sm, false);
    gpio_set_function(ow->pin, GPIO_FUNC_SIO);
    gpio_put(ow->pin, 0);
    gpio_set_dir(ow->pin, GPIO_OUT);
    busy_wait_us_32(20);
    gpio_put(ow->pin, 1);
    gpio_set_dir(ow->pin, GPIO_IN);

    uint32_t rise = 0xFFFFFFFFu;
    for (uint32_t us = 1; us <= 200u; us++) {
        if (gpio_get(ow->pin)) { rise = us; break; }
        busy_wait_us_32(1);
    }

    pio_gpio_init(ow->pio, ow->pin);
    return rise;
}
