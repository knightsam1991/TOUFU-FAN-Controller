/* SPDX-License-Identifier: MIT */
#ifndef HISTORY_H
#define HISTORY_H

#include <stdint.h>

#define HIST_SLOT_MS     2000u                  /* 采样间隔 2 s */
#define HIST_POINTS      1800u                  /* 60 min / 2 s */
#define HIST_BUCKET_MAX  180u                   /* 单次请求最多返回的点数 */

#define HIST_RPM(v)      ((uint16_t)((v) & 0x1FFFu))
#define HIST_DUTY(v)     ((uint8_t)(((v) >> 13) & 0x7Fu))
#define HIST_T10(v)      ((uint16_t)(((v) >> 20) & 0xFFFu))
#define HIST_T10_NONE    0xFFFu

void history_tick(void);

uint16_t history_bucket(uint8_t ch, uint32_t *out, uint16_t max_pts, uint16_t *pt_ms);

/* 已有多少点（0..HIST_POINTS） */
uint16_t history_points(void);

#endif
