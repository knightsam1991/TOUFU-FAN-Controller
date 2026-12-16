/* SPDX-License-Identifier: MIT */
#ifndef _CFG_STORE_H_
#define _CFG_STORE_H_

#include <stdint.h>
#include "fan_profile.h"        /* profile_ch_t / PROFILE_CH_MAX / PROFILE_CURVE_POINTS */

#define CFG_SECTOR_BYTES    4096u
#define CFG_RSVD_BYTES      (128u * 1024u)      /* 末尾整个保留区 */
#define CFG_PROG_BYTES      1024u               /* 一条记录占多大（也是写粒度） */

#define CFG_REC_PER_SECTOR  (CFG_SECTOR_BYTES / CFG_PROG_BYTES)     /* 4  */
#define CFG_LOG_SECTORS     30u
#define CFG_LOG_RECS        (CFG_LOG_SECTORS * CFG_REC_PER_SECTOR)  /* 120 */

#define CFG_MAGIC           0x54464331u         /* "TFC1" */
#define CFG_VERSION         5u                  /* v5：追加 dev_name；v4 记录仍可读，见下 */
#define CFG_VERSION_V4      4u
#define CFG_ERASED_WORD     0xFFFFFFFFu

/* 记录头，正好 16 字节（4+4+2+2+2+2，无空洞） */
typedef struct {
    uint32_t magic;         /* CFG_MAGIC */
    uint32_t seq;           /* 单调递增；大的那个是新的。也等于"累计保存次数" */
    uint16_t version;       /* CFG_VERSION */
    uint16_t payload_len;   /* = sizeof(payload)，长度对不上直接判无效 */
    uint16_t payload_crc;   /* CRC16-CCITT-FALSE(payload) */
    uint16_t hdr_crc;       /* CRC16-CCITT-FALSE(头的前 14 字节) */
} cfg_hdr_t;

typedef struct {
    uint8_t temp_src;                        /* 温度输入三态 */
    uint8_t ctrl;                            /* 控制方式两态 */
    uint8_t alarm_on;                        /* 转速丢失是否报警 */
    uint8_t duty_manual;                     /* 手动固定占空比 % */
    uint8_t duty_failsafe;                   /* 失效兜底占空比 % */
    uint8_t duty_start;                      /* 起转占空比 %（≤ 它不判丢转速） */
    uint8_t curve_t[PROFILE_CURVE_POINTS];   /* 温度轴 ℃，递增 */
    uint8_t curve_d[PROFILE_CURVE_POINTS];   /* 占空比轴 %，单调不减 */
    char    name[PROFILE_NAME_LEN];          /* 通道名 UTF-8，'\0' 结尾 */
} profile_cfg_ch_t;

typedef struct {
    uint8_t ch_count;
    uint8_t led_on;         /* 心跳灯开关（1 = 闪）。整机一个，不属于某一路。 */
    uint8_t ip_net3;
    uint8_t flags;
    profile_cfg_ch_t ch[PROFILE_CH_MAX];
    char    dev_name[DEVICE_NAME_LEN]; /* 设备名 UTF-8，'\0' 结尾；空 = 显示设备型号 */
} profile_cfg_t;

typedef struct {
    uint8_t ch_count;
    uint8_t led_on;
    uint8_t ip_net3;
    uint8_t rsv[1];         /* v5 里叫 flags；v4 记录这里是 0 = 单次 / 中文 / 浅色 / Intel */
    profile_cfg_ch_t ch[PROFILE_CH_MAX];
} profile_cfg_v4_t;

/* 返回码 */
#define CFG_OK          0
#define CFG_ERR_NO_CFG  (-1)    /* 日志里一条有效记录都没有（首次上电） */
#define CFG_ERR_IO      (-2)    /* 擦或写失败，或者写完回读对不上 */
#define CFG_ERR_RANGE   (-3)    /* 偏移越界 / 布局配错了 */

/* 初始化：算保留区起点。必须在使用 load/save 之前调一次。 */
int      cfg_store_init(void);

int      cfg_store_load(profile_cfg_t *out);

int      cfg_store_save(const profile_cfg_t *in);

/* 最新那条的 seq（= 累计保存次数）。没读过/没写过时是 0。 */
uint32_t cfg_store_seq(void);

int      cfg_store_layout_check(uint32_t bin_end_off);

uint16_t cfg_crc16(const void *data, uint32_t len);

#endif /* _CFG_STORE_H_ */
