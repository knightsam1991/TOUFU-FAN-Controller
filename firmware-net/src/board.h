/* SPDX-License-Identifier: MIT */
#ifndef _BOARD_H_
#define _BOARD_H_

#include <stdint.h>
#include <stdbool.h>
#include "pico/stdlib.h"

#define BOARD_FAN_COUNT          10
#define BOARD_FAN_PWM_FREQ_HZ    25000u   /* Intel 4-wire 规范 */

/* ---- 本版功能开关 ---- */
#define BOARD_HAS_TEMP_SENSORS   1   /* 双 1-Wire 温度：ch0=GX1832D  ch1=DS18B20 */

#define FAN1_PWM_GPIO     0    /* slice 0 A */
#define FAN1_TACH_GPIO    1
#define FAN2_PWM_GPIO     2    /* slice 1 A */
#define FAN2_TACH_GPIO    3
#define FAN3_PWM_GPIO     4    /* slice 2 A */
#define FAN3_TACH_GPIO    5
#define FAN4_PWM_GPIO     6    /* slice 3 A */
#define FAN4_TACH_GPIO    7
#define FAN5_PWM_GPIO     8    /* slice 4 A */
#define FAN5_TACH_GPIO    9

#define FAN6_PWM_GPIO    19    /* slice 1 B（与 Fan2 共用计数器） */
#define FAN6_TACH_GPIO   20
#define FAN7_PWM_GPIO    21    /* slice 2 B（与 Fan3 共用计数器） */
#define FAN7_TACH_GPIO   22
#define FAN8_PWM_GPIO    23    /* slice 3 B（与 Fan4 共用计数器） */
#define FAN8_TACH_GPIO   24
#define FAN9_PWM_GPIO    25    /* slice 4 B（与 Fan5 共用计数器） */
#define FAN9_TACH_GPIO   26
#define FAN10_PWM_GPIO   27    /* slice 5 B */
#define FAN10_TACH_GPIO  28

/* 供 driver 初始化用的引脚表（下标 = 逻辑通道号，与 host_comm 上报顺序一致） */
#define BOARD_FAN_PWM_GPIO_INIT  { \
    FAN1_PWM_GPIO,  FAN2_PWM_GPIO,  FAN3_PWM_GPIO,  FAN4_PWM_GPIO,  FAN5_PWM_GPIO, \
    FAN6_PWM_GPIO,  FAN7_PWM_GPIO,  FAN8_PWM_GPIO,  FAN9_PWM_GPIO,  FAN10_PWM_GPIO }
#define BOARD_FAN_TACH_GPIO_INIT { \
    FAN1_TACH_GPIO, FAN2_TACH_GPIO, FAN3_TACH_GPIO, FAN4_TACH_GPIO, FAN5_TACH_GPIO, \
    FAN6_TACH_GPIO, FAN7_TACH_GPIO, FAN8_TACH_GPIO, FAN9_TACH_GPIO, FAN10_TACH_GPIO }

#define BOARD_LED_GPIO             18
#define BOARD_BOOT_MARK_REBOOT     0x54464352u   /* "TFCR" */
#define BOARD_ONEWIRE_BOARD_GPIO   12  /* DQ1，1-Wire 总线 1 */
#define BOARD_ONEWIRE_REMOTE_GPIO  13  /* DQ2，1-Wire 总线 2 */

#define BOARD_TEMP_COUNT            2
#define BOARD_TEMP_PERIOD_MS     1000u   /* 采样节拍：每 1 s 一轮 */

#define BOARD_TEMP0_PIN    BOARD_ONEWIRE_BOARD_GPIO    /* GPIO12 */
#define BOARD_TEMP1_PIN    BOARD_ONEWIRE_REMOTE_GPIO   /* GPIO13 */
#define BOARD_TEMP0_CONV_MS         100u
#define BOARD_TEMP1_CONV_MS         800u

#define BOARD_TEMP_PIN_INIT     { BOARD_TEMP0_PIN,     BOARD_TEMP1_PIN     }
#define BOARD_TEMP_CONV_MS_INIT { BOARD_TEMP0_CONV_MS, BOARD_TEMP1_CONV_MS }
#define BOARD_TEMP_NAME_INIT    { "GX1832D",           "DS18B20"           }

#define BOARD_TEMP_STRONGPULLUP_INIT { 1, 1 }

_Static_assert(BOARD_TEMP_COUNT == 2, "温度通道数变了要同步改 board.h 的引脚/转换时间/名称/强上拉四张表");


_Static_assert(PICO_RP2350A == 1,
               "网络版必须用 RP2354A / PICO_RP2350A=1：检查 boards/toufu_rp2354a.h 与 -DPICO_BOARD");
_Static_assert(NUM_BANK0_GPIOS == 30,
               "RP2354A 是 QFN-60 / 30 GPIO：NUM_BANK0_GPIOS 必须是 30");

_Static_assert(PICO_FLASH_SIZE_BYTES == (2 * 1024 * 1024),
               "RP2354A 片内 Flash 只有 2 MB：PICO_FLASH_SIZE_BYTES 必须是 2*1024*1024，检查板级头 / -DPICO_BOARD");

#define BOARD_PWM_SLICE(gpio)    (((gpio) < 32) ? (((gpio) >> 1) & 7) \
                                               : (8 + (((gpio) >> 1) & 3)))
#define BOARD_PWM_CHAN(gpio)     ((gpio) & 1)              /* 0=A, 1=B */
#define BOARD_PWM_CH_INDEX(gpio) (BOARD_PWM_SLICE(gpio) * 2 + BOARD_PWM_CHAN(gpio))
#define BOARD_CH_BIT(gpio)       (1u << BOARD_PWM_CH_INDEX(gpio))

#define BOARD_PWM_ALL_MASK ( \
      BOARD_CH_BIT(FAN1_PWM_GPIO)  | BOARD_CH_BIT(FAN2_PWM_GPIO)  | \
      BOARD_CH_BIT(FAN3_PWM_GPIO)  | BOARD_CH_BIT(FAN4_PWM_GPIO)  | \
      BOARD_CH_BIT(FAN5_PWM_GPIO)  | BOARD_CH_BIT(FAN6_PWM_GPIO)  | \
      BOARD_CH_BIT(FAN7_PWM_GPIO)  | BOARD_CH_BIT(FAN8_PWM_GPIO)  | \
      BOARD_CH_BIT(FAN9_PWM_GPIO)  | BOARD_CH_BIT(FAN10_PWM_GPIO))

#define BOARD_POPCOUNT24(m) ( \
    (((m) >>  0) & 1u) + (((m) >>  1) & 1u) + (((m) >>  2) & 1u) + (((m) >>  3) & 1u) + \
    (((m) >>  4) & 1u) + (((m) >>  5) & 1u) + (((m) >>  6) & 1u) + (((m) >>  7) & 1u) + \
    (((m) >>  8) & 1u) + (((m) >>  9) & 1u) + (((m) >> 10) & 1u) + (((m) >> 11) & 1u) + \
    (((m) >> 12) & 1u) + (((m) >> 13) & 1u) + (((m) >> 14) & 1u) + (((m) >> 15) & 1u) + \
    (((m) >> 16) & 1u) + (((m) >> 17) & 1u) + (((m) >> 18) & 1u) + (((m) >> 19) & 1u) + \
    (((m) >> 20) & 1u) + (((m) >> 21) & 1u) + (((m) >> 22) & 1u) + (((m) >> 23) & 1u))

_Static_assert(BOARD_POPCOUNT24(BOARD_PWM_ALL_MASK) == BOARD_FAN_COUNT,
               "PWM 通道重复：两个脚被分到了同一个 slice/channel，请检查 GPIO 与 slice 的映射");

/* 2) TACH 输入不能落在 PWM 输出脚上（FUNCSEL 只能选一个功能） */
#define BOARD_PIN64(gpio) (1ull << (gpio))
#define BOARD_TACH_PIN_MASK ( \
      BOARD_PIN64(FAN1_TACH_GPIO)  | BOARD_PIN64(FAN2_TACH_GPIO)  | \
      BOARD_PIN64(FAN3_TACH_GPIO)  | BOARD_PIN64(FAN4_TACH_GPIO)  | \
      BOARD_PIN64(FAN5_TACH_GPIO)  | BOARD_PIN64(FAN6_TACH_GPIO)  | \
      BOARD_PIN64(FAN7_TACH_GPIO)  | BOARD_PIN64(FAN8_TACH_GPIO)  | \
      BOARD_PIN64(FAN9_TACH_GPIO)  | BOARD_PIN64(FAN10_TACH_GPIO))
#define BOARD_FAN_PWM_PIN_MASK ( \
      BOARD_PIN64(FAN1_PWM_GPIO)  | BOARD_PIN64(FAN2_PWM_GPIO)  | \
      BOARD_PIN64(FAN3_PWM_GPIO)  | BOARD_PIN64(FAN4_PWM_GPIO)  | \
      BOARD_PIN64(FAN5_PWM_GPIO)  | BOARD_PIN64(FAN6_PWM_GPIO)  | \
      BOARD_PIN64(FAN7_PWM_GPIO)  | BOARD_PIN64(FAN8_PWM_GPIO)  | \
      BOARD_PIN64(FAN9_PWM_GPIO)  | BOARD_PIN64(FAN10_PWM_GPIO))

_Static_assert((BOARD_TACH_PIN_MASK & BOARD_FAN_PWM_PIN_MASK) == 0,
               "TACH 脚与 PWM 脚重叠：同一个 GPIO 不能同时做 PWM 输出和 SIO 输入");

/* 3) 所有用到的脚必须在 A 版封装内（GPIO0-29） */
#define BOARD_USED_PIN_MASK ( BOARD_TACH_PIN_MASK | BOARD_FAN_PWM_PIN_MASK | \
      BOARD_PIN64(BOARD_LED_GPIO) | BOARD_PIN64(BOARD_ONEWIRE_BOARD_GPIO) | \
      BOARD_PIN64(BOARD_ONEWIRE_REMOTE_GPIO) )
_Static_assert((BOARD_USED_PIN_MASK & ~((1ull << 30) - 1)) == 0,
               "用到了 RP2354A 不存在的 GPIO（>=30）：检查 board.h 的引脚表");




#endif
