/* SPDX-License-Identifier: MIT */
#ifndef _HOST_COMM_H_
#define _HOST_COMM_H_

#include <stdint.h>
#include <stdbool.h>

#define COMM_START_CHARACTER     '>'
#define COMM_END_CHARACTER       '\n'
#define COMM_ALT_END_CHARACTER   '\r'
#define COMM_RESPONSE_CHARACTER  '<'
#define COMM_RX_BUFFER_LEN       128
#define COMM_TX_BUFFER_LEN       256

typedef enum comm_cmd {
    CMD_FAN_ALL_GET_RPM    = 0x00,
    CMD_FAN_GET_RPM        = 0x01,
    CMD_FAN_SET_PWM        = 0x02,
    CMD_FAN_SET_ALL_PWM    = 0x03,
    CMD_FAN_SET_RPM        = 0x04,
    CMD_HW_INFO            = 0x05,
    CMD_FW_INFO            = 0x06,
    CMD_JUMP_TO_BOOTLOADER = 0x07,
    CMD_GET_SN             = 0x08,
    CMD_GET_TEMP           = 0x09,
    CMD_TEMP_DIAG          = 0x0A,   /* 温度诊断（bring-up 用，插件不依赖它） */
    CMD_HOST_MASK          = 0x0B,   /* 上位机申明接手哪几路（2 字节位图，小端） */
    CMD_STATE_GET          = 0x0C,   /* 回读实际输出占空比与接管位图（供上位机对齐缓存） */
} comm_cmd_t;

void host_comm_init(void);
void host_comm_receive_data(const uint8_t *pData, uint32_t nDataLen);
void host_comm_tick(void);

#endif
