/* SPDX-License-Identifier: MIT */
#ifndef _PRESET_STORE_H_
#define _PRESET_STORE_H_

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "fan_profile.h"     /* PROFILE_CH_MAX / PROFILE_CURVE_POINTS */

#define PRESET_COUNT          10u
#define PRESET_USER_FIRST     5u      /* 0..4 内置档位（不占 Flash），5..9 用户可写 */
#define PRESET_NAME_LEN       32u     /* 预设名上限（含 '\0'），31 字节 ≈ 10 个汉字 */

typedef struct {
    uint8_t temp_src;                        /* 温度输入三态 */
    uint8_t ctrl;                            /* 控制方式两态 */
    uint8_t alarm_on;                        /* 转速丢失是否报警 */
    uint8_t duty_manual;                     /* 手动固定占空比 % */
    uint8_t duty_failsafe;                   /* 失效兜底占空比 % */
    uint8_t duty_start;                      /* 起转占空比 % */
    uint8_t curve_t[PROFILE_CURVE_POINTS];   /* 温度轴 ℃，递增 */
    uint8_t curve_d[PROFILE_CURVE_POINTS];   /* 占空比轴 %，单调不减 */
} preset_ch_t;

typedef struct {
    preset_ch_t ch[PROFILE_CH_MAX];
} preset_cfg_t;

_Static_assert(sizeof(preset_ch_t) == 20u, "preset_ch_t 必须是 20 B");

/* 预设槽位摘要（/api/presets 用）：used=0 表示空槽 */
typedef struct {
    bool  used;
    char  name[PRESET_NAME_LEN];
} preset_info_t;

/* 初始化：算基址、校验越界。必须在 load/save 之前调一次。 */
void preset_store_init(void);

/* 固件有没有长进预设区。越界就禁写（不 panic），返回 0。 */
int  preset_store_layout_check(uint32_t bin_end_off);

/* 读第 idx 个槽位的风扇参数；空槽/损坏返回 false。name 可为 NULL。 */
bool preset_store_load(int idx, preset_cfg_t *out, char *name, size_t name_cap);

/* 取槽位摘要用于列表（只读头部，快）。 */
void preset_store_info(int idx, preset_info_t *out);

/* 请求擦除第 idx 个槽位（真正擦在 poll 里）。 */
void preset_store_erase_req(int idx);

void preset_store_erase_all_req(void);

/* 还有排队/正在执行的擦写？重启前要用它等 Flash 闲下来。 */
bool preset_store_busy(void);

bool preset_store_save_req(int idx, const preset_cfg_t *cfg, const char *name);

/* 主循环调用：执行排队的擦/写。本拍真的擦/写了 Flash 返回 true（供调用方错开别的 Flash 操作）。 */
bool preset_store_poll(void);

#endif /* _PRESET_STORE_H_ */
