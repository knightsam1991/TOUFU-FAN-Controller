/* SPDX-License-Identifier: MIT */
#ifndef _ONEWIRE_H_
#define _ONEWIRE_H_

#include <stdint.h>
#include <stdbool.h>

#include "hardware/pio.h"

/*
 * 1-Wire 总线：时序由 PIO 产生，CPU 侧只按“启动 -> 轮询完成”推进，不忙等。
 * 每路总线独占一个 state machine（同一 PIO block 的程序区被 32 条指令占满，
 * 因此所有总线共用 pio0 的同一份程序，各自用不同 SM、不同引脚）。
 */
typedef struct {
    PIO      pio;
    uint8_t  pin;
    uint8_t  sm;
    uint8_t  offset;        /* 程序在 PIO 指令区的起始偏移（恒为 0） */
    bool     active;        /* 有操作正在跑 */
    bool     strong;        /* 当前是否由 SIO 推挽拉高（寄生供电强上拉） */
} onewire_t;

/* 复位时隙：从拉低开始到 SM 跑到 end 的时间（PIO 程序实际约 983 us：
 * 低 916 us + 释放后 65 us 采样 presence + 尾指令），留一点余量 */
#define ONEWIRE_RESET_SLOT_US   1000u

void onewire_init(onewire_t *ow, uint8_t pin);

/* 启动一个操作（立即返回，不等待）。启动前会先释放强上拉占用。 */
void onewire_start_reset(onewire_t *ow);
void onewire_start_write(onewire_t *ow, uint8_t byte);   /* 需要向 TX FIFO 压字节 + 哨兵 */
void onewire_start_read(onewire_t *ow);

/*
 * 轮询当前操作；完成返回 true 并关闭 SM。
 * raw（可为 NULL）返回 RX FIFO 里的原始字：
 *   reset 完成后：bit31 = 采样电平（0=总线低=有 presence；1=高=无器件），字为 0 或 0x80000000
 *   read  完成后：字节在 bit31..24（(raw >> 24) & 0xFF）
 *   write 完成后：RX FIFO 为空，*raw 置 0
 */
bool onewire_poll(onewire_t *ow, uint32_t *raw);

void onewire_strong_pullup(onewire_t *ow, bool on);

/* 空闲电平：true = 高（正常），false = 被拉死在低（短路 / 器件异常） */
bool onewire_line_high(onewire_t *ow);

/* 开机自检：上拉上升时间（us，200 us 内没起来返回 0xFFFFFFFF） */
uint32_t onewire_rise_us(onewire_t *ow);

#endif
