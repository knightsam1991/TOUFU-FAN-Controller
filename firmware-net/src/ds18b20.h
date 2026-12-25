/* SPDX-License-Identifier: MIT */
#ifndef _DS18B20_H_
#define _DS18B20_H_

#include <stdint.h>
#include <stdbool.h>
#include "board.h"

#define NUM_TEMP_SENSORS   BOARD_TEMP_COUNT
#define DS18B20_INVALID   0x8000   /* int16 哨兵：无有效读数（插件显示 N/A） */

/* 最近一轮失败原因（诊断用，USB 命令 0x0A 与 UART 都会带出来） */
#define TEMP_OK           0   /* 正常 */
#define TEMP_NO_DEVICE    1   /* 存在脉冲无应答：没装、接触不良、器件损坏 */
#define TEMP_BUS_LOW      2   /* 总线被拉死在低：短路 / 器件异常 */
#define TEMP_CRC          3   /* 读到数据但 CRC8 不符（且两次读数不一致） */
#define TEMP_RANGE        4   /* 数值超量程（-60~150℃）：数据不可信 */
#define TEMP_NODATA       5   /* 9 字节全 0x00 或全 0xFF：总线悬空 / 没上拉 */

typedef struct {
    bool     presence;    /* 最近一次复位有器件应答 */
    bool     crc_ok;      /* 最近一次读到的 9 字节 CRC 正确 */
    bool     crc_nonstandard; /* CRC 不符但两次读数一致被采纳（兼容片如 GX1832D） */
    uint32_t rise_us;     /* 上拉上升时间（开机自检测量，0xFFFFFFFF=拉不起来） */
    uint8_t  bytes[9];    /* 最近一次读到的暂存器原始字节 */
    uint8_t  reason;      /* 最近一轮的失败原因，见上面 TEMP_* */
} temp_diag_t;

void    ds18b20_init(void);
void    ds18b20_tick(void);         /* 主循环反复调用，内部自带 1 s 节拍 */
int16_t ds18b20_get_temp(uint8_t index);   /* 原始值（有符号 ×16，0.0625 ℃/LSB） */
bool    ds18b20_is_valid(uint8_t index);

void    ds18b20_get_diag(uint8_t index, temp_diag_t *out);

#endif
