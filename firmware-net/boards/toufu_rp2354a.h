/* SPDX-License-Identifier: MIT */
/*
 * toufu_rp2354a.h — TOUFU-FAN 网络版主板（RP2354A / QFN-60）
 *
 * 用法：cmake -DPICO_BOARD=toufu_rp2354a
 *       CMakeLists.txt 里已把本目录加进 PICO_BOARD_HEADER_DIRS，无需环境变量。
 *
 * 芯片：RP2354A = RP2350A 内核（30 GPIO）+ 片内堆叠 2 MB QSPI Flash。
 *   - PICO_RP2350A 必须为 1：pico2 也是 A 版，这个宏决定 NUM_BANK0_GPIOS=30。
 *     设为 0 会按 B 版算成 48 GPIO，GPIO30-47 在本板上根本不存在。
 *   - Flash 仍是 2 MB（RP2354A 与 RP2354B 都是堆叠 2 MB），不是 pico2.h 的 4 MB。
 *   - 片内 Flash 挂在正常 QSPI 引脚上，boot2 用标准 W25Q080 探测即可。
 *
 * 注意：本文件只放"芯片/封装级"的默认值。板上的信号引脚一律在 src/board.h，
 *       两边不要重复定义同一个 GPIO。
 */
#ifndef _BOARDS_TOUFU_RP2354A_H
#define _BOARDS_TOUFU_RP2354A_H

pico_board_cmake_set(PICO_PLATFORM, rp2350)

// 板型识别
#define TOUFU_RP2354A

// ---------------------------------------------------------------
// 封装分支：1 = A（QFN-60，30 GPIO，16 PWM 通道）
// 这一行和下面的 FLASH 容量是整份移植里最要紧的两行。
// ---------------------------------------------------------------
#define PICO_RP2350A 1

// ---------------------------------------------------------------
// UART：仅作 bring-up 调试口（printf），走 GPIO0/1。
// 板上没引出也不影响运行；当前 CMake 里 pico_enable_stdio_uart=0。
// ---------------------------------------------------------------
#ifndef PICO_DEFAULT_UART
#define PICO_DEFAULT_UART 0
#endif
#ifndef PICO_DEFAULT_UART_TX_PIN
#define PICO_DEFAULT_UART_TX_PIN 0
#endif
#ifndef PICO_DEFAULT_UART_RX_PIN
#define PICO_DEFAULT_UART_RX_PIN 1
#endif

// ---------------------------------------------------------------
// 状态灯：GPIO18（与 src/board.h 的 BOARD_LED_GPIO 一致）
// ---------------------------------------------------------------
#ifndef PICO_DEFAULT_LED_PIN
#define PICO_DEFAULT_LED_PIN 18
#endif

// ---------------------------------------------------------------
// QSPI Flash：片内堆叠 2 MB，固定值，不要改成 4 MB。
// ---------------------------------------------------------------
#define PICO_BOOT_STAGE2_CHOOSE_W25Q080 1

#ifndef PICO_FLASH_SPI_CLKDIV
#define PICO_FLASH_SPI_CLKDIV 2
#endif

pico_board_cmake_set_default(PICO_FLASH_SIZE_BYTES, (2 * 1024 * 1024))
#ifndef PICO_FLASH_SIZE_BYTES
#define PICO_FLASH_SIZE_BYTES (2 * 1024 * 1024)
#endif

// A2 步进兼容（新批次芯片需要，关掉会导致上电跑不起来）
pico_board_cmake_set_default(PICO_RP2350_A2_SUPPORTED, 1)
#ifndef PICO_RP2350_A2_SUPPORTED
#define PICO_RP2350_A2_SUPPORTED 1
#endif

#endif
