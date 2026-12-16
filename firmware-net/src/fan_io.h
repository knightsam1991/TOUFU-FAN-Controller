/* SPDX-License-Identifier: MIT */
#ifndef _FAN_IO_H_
#define _FAN_IO_H_

#include <stdint.h>
#include <stdbool.h>
#include "board.h"

/* 协议层用到的通道总数（= 10，与插件 FAN_CHANNELS_TOTAL 对应） */
#ifndef NUM_TOTAL_FAN
#define NUM_TOTAL_FAN     BOARD_FAN_COUNT
#endif


/* 每转脉冲数：Intel 4-pin 风扇标准是 2。RPM = 60e6 / (period_us * PPR) */
#ifndef FAN_IO_TACH_PPR
#define FAN_IO_TACH_PPR              2u
#endif

#define FAN_IO_TACH_MIN_INTERVAL_US  200u

/* 超过这个间隔说明风扇刚从停转恢复，不参与滤波，等下一个周期重新起算 */
#define FAN_IO_TACH_RESYNC_US        500000u

/* 超过这个时间没有边沿 => 判定停转，RPM 上报 0（堵转、断电、空位都走这条） */
#define FAN_IO_TACH_TIMEOUT_MS       1000u

/* RPM 换算与停转判定的刷新间隔（协议层每帧读到的就是这个快照） */
#define FAN_IO_RPM_UPDATE_MS         50u

/* 软启动：每 10ms 最多推进 2 个百分点，0->100% 约 0.5 s（限制上电浪涌） */
#define FAN_IO_RAMP_STEP             2u
#define FAN_IO_RAMP_PERIOD_MS        10u

/* 多路上电错峰：第 n 路比第 0 路晚 25ms 开始爬升，避免 10 路浪涌电流叠加 */
#define FAN_IO_RAMP_STAGGER_MS       25u

#ifndef FAN_IO_BOOT_DUTY
#define FAN_IO_BOOT_DUTY             50u
#endif

/* set_rpm() 的开环换算上限：RPM 超过它就按 100% 输出 */
#define FAN_IO_RPM_MAX               3000u

void     fan_io_init(void);
void     fan_io_tick(void);                        /* 主循环里反复调用，内部自带节拍 */
uint16_t fan_io_get_rpm(uint8_t index);
void     fan_io_get_all_rpm(uint16_t *out, uint8_t len);
void     fan_io_set_pwm(uint8_t index, uint8_t pct);
void     fan_io_set_all_pwm(uint8_t pct);
void     fan_io_set_rpm(uint8_t index, uint16_t rpm);
uint8_t  fan_io_get_fan_count(void);

/* 累计 TACH 边沿数（诊断）：一直不涨 = 这一路没有脉冲进来 */
uint32_t fan_io_get_edges(uint8_t index);

/* 滤波后的 TACH 周期（us），0 = 从未测到边沿。诊断用。 */
uint32_t fan_io_get_period_us(uint8_t index);

#endif
