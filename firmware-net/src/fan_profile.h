/* SPDX-License-Identifier: MIT */
#ifndef _FAN_PROFILE_H_
#define _FAN_PROFILE_H_

#include <stdint.h>
#include <stdbool.h>
#include "board.h"

#define PROFILE_CURVE_POINTS   7
#define PROFILE_CURVE_TMIN     20
#define PROFILE_CURVE_TMAX     100
#define PROFILE_CURVE_TGAP     2
#define PROFILE_CH_MAX         BOARD_FAN_COUNT

#define PROFILE_NAME_LEN       64

#define PROFILE_KICK_MAX       60

#define PROFILE_TACH_LOST_MS    2000u   /* 有输出却读不到脉冲，去抖 2s 才置位 */
#define PROFILE_TACH_MIN_RPM    60      /* 低于此转速视为无脉冲 */
#define PROFILE_STARTUP_GRACE_MS 1000u  /* 开机头 1s 不判定 */

#define PROFILE_PROBE_MS        4000u
#define PROFILE_PROBE_DUTY      50u

#define PROFILE_PROBE_SETTLE_MS 5000u

#define PROFILE_HYST_C10        15
#define PROFILE_HYST_NONE       (-32768)   /* curve_t10 无效（还没算过 / 刚改过配置） */

#define PROFILE_SLEW_PCT_S      8

typedef enum {
    PROFILE_SRC_BOARD = 0,   /* 跟板载 GX1832D */
    PROFILE_SRC_REMOTE,      /* 跟远程 DS18B20 */
    PROFILE_SRC_FAILSAFE,    /* 固定兜底 */
} profile_src_t;

/* 控制方式（仅决定占空比来源，温度源由 temp_src 决定） */
typedef enum {
    PROFILE_CTRL_CURVE = 0,  /* 自动曲线 */
    PROFILE_CTRL_MANUAL,     /* 手动固定 */
} profile_ctrl_t;

/* 实际输出听谁的（优先级由高到低） */
typedef enum {
    PROFILE_OWNER_HOST = 0,  /* 上位机下发 */
    PROFILE_OWNER_MANUAL,    /* 本地手动固定 */
    PROFILE_OWNER_FAILSAFE,  /* 失效兜底（含探头丢失的自动降级） */
    PROFILE_OWNER_CURVE,     /* 本地自动曲线 */
} profile_owner_t;

/* 行显示态：判据只看"有没有转速"和"有没有接过风扇"，报警开关只决定要不要染色。
 * 顺序即优先级，网页端按同一顺序渲染。 */
typedef enum {
    PROFILE_ROW_OK = 0,      /* 正常：不挂标签 */
    PROFILE_ROW_STALL,       /* 转速丢失 + 报警开：红 */
    PROFILE_ROW_MUTED,       /* 转速丢失 + 报警关：灰，只提示不报警 */
    PROFILE_ROW_ABSENT,      /* 未接风扇：开机探测期给过 50% 也没见过脉冲 */
} profile_row_t;

typedef struct {
    /* ---- 配置（进 flash） ---- */
    uint8_t temp_src;                          /* profile_src_t：用户声明的温度输入 */
    uint8_t ctrl;                              /* profile_ctrl_t */
    uint8_t alarm_on;                          /* 1 = 转速丢失时报警（只影响报不报警） */
    uint8_t duty_manual;                       /* 手动固定占空比 0..100 */
    uint8_t duty_failsafe;                     /* 失效兜底固定占空比 0..100 */
    uint8_t duty_start;                        /* 起转占空比 0..60：≤ 它不判"转速丢失" */
    uint8_t curve_t[PROFILE_CURVE_POINTS];     /* 温度轴 ℃，递增 */
    uint8_t curve_d[PROFILE_CURVE_POINTS];     /* 占空比轴 %，单调不减 */
    char    name[PROFILE_NAME_LEN];            /* 通道名（UTF-8，'\0' 结尾；空 = 显示通道号） */

    /* ---- 实时（不进 flash） ---- */
    uint8_t  host_on;                          /* 1 = 上位机正接管（本地设定全让位） */
    uint8_t  duty_host;                        /* 上位机下发的占空比 % */
    uint8_t  absent;                           /* 1 = 未接风扇（探测期给过 50% 仍无脉冲） */
    uint8_t  tach_lost;                        /* 有输出却读不到脉冲（去抖后置位） */
    uint16_t lost_s;                           /* 转速丢失已持续秒数 */
    uint16_t rpm;                              /* 实测转速，真实值 */
    int16_t  temp_c_x10;                       /* 生效温度 0.1℃；<0 表示无效 */
    uint8_t  active_src;                       /* 实际生效的温度源（派生量，不写回 temp_src） */
    uint8_t  duty_out;                         /* 当前实际下发的占空比 % */
    int16_t  curve_t10;
    uint8_t  curve_duty;
    int16_t  slew_x10;
} profile_ch_t;

/* 全局配置（10 路） */
extern profile_ch_t g_prof[PROFILE_CH_MAX];
extern uint8_t g_prof_count;

/* 设备身份显示（Web 页头用） */
extern const char *g_dev_sn;
extern const char *g_dev_hostname;
extern const char *g_dev_ip;

#define DEVICE_MODEL                    "TOUFU FAN"
#define DEVICE_NAME_LEN                 PROFILE_NAME_LEN
extern char g_dev_name[DEVICE_NAME_LEN];
const char *device_name(void);          /* 永远非空：未设置时返回 DEVICE_MODEL */
void profile_set_device_name(const char *name);   /* 置名并请求落盘；空串 = 回到型号 */

extern bool g_boot_wdt;

/* 初始化：从 flash 载入（无效则用默认曲线） */
void fan_profile_init(void);

/* 主循环调用，内部按 100ms 节拍执行控制环 + 转速丢失检测 */
void fan_profile_tick(void);

bool profile_probe_holdoff(void);


/* 立即同步落盘（会关中断几十 ms）。只在主循环里调，不要在回调里调。 */
bool fan_profile_save(void);

/* 请求落盘：只置标志，真正的写 Flash 在 fan_profile_poll() 里做。 */
void fan_profile_request_save(void);

/* 主循环调用（放在 fan_profile_tick 之后）：有请求就执行落盘。 */
void fan_profile_poll(void);

/* 最近一次落盘结果：0 = 还没保存过，1 = 成功，-1 = 失败 */
int      fan_profile_save_result(void);

/* 成功落盘后的 seq（累计保存次数），页面用它确认"这次真的写进去了" */
uint32_t fan_profile_saved_seq(void);

/* 恢复出厂默认（改内存 + 请求落盘，不在这里擦 Flash） */
void fan_profile_factory_reset(void);

const char *fan_profile_export_text(bool with_presets);

bool fan_profile_import_text(const char *text, bool *out_changed, uint8_t *out_presets);

bool fan_profile_preset_import(int src, int dst);

/* 暂存的第 src 组预设的名字（给网页回显）；越界返回 NULL。 */
const char *fan_profile_preset_import_name(int src);

bool fan_profile_flash_busy(void);

enum {
    PRESET_BI_DEFAULT = 0,   /* 出厂曲线 */
    PRESET_BI_SILENT,        /* 静音 */
    PRESET_BI_BALANCED,      /* 均衡 */
    PRESET_BI_PERFORMANCE,   /* 性能 */
    PRESET_BI_FULL,          /* 全速：全部通道手动 100% */
    PRESET_BI_COUNT
};

/* 是不是内置槽（0..PRESET_BI_COUNT-1）。 */
bool fan_profile_preset_is_builtin(int idx);

/* 内置槽的英文兜底名（网页按索引做本地化，这里只给 /api/presets 一个可读值）。 */
const char *fan_profile_preset_builtin_name(int idx);

bool fan_profile_preset_builtin_load(int idx);

/* 把当前配置存到第 idx 组（5..9）；名字可为 NULL。异步落盘。 */
bool fan_profile_preset_save(int idx, const char *name);

bool fan_profile_preset_load(int idx, bool *out_changed);

/* 删除第 idx 组（异步擦除）。 */
void fan_profile_preset_erase(int idx);

/* 取第 idx 组摘要（有没有数据、名字）。 */
void fan_profile_preset_info(int idx, bool *used, char *name, size_t name_cap);

int profile_fix(profile_ch_t *c);

uint8_t profile_calc_duty_ex(int ch, uint8_t *owner);

void profile_set_name(int ch, const char *name);

#define PROFILE_COPY_CURVE  0x01
#define PROFILE_COPY_TSRC   0x02
#define PROFILE_COPY_ALARM  0x04
#define PROFILE_COPY_KICK   0x08
void profile_copy_settings(int src_ch, uint8_t mask, const uint8_t *dst, int n_dst);

extern bool g_led_on;
void profile_led_set(bool on);

extern uint8_t g_ip_net3;

/* 设置 IP 第三段并请求落盘。非法值（非 0 且不在 100..229）返回 false 且不改。 */
bool profile_set_ip_net3(uint8_t net3);

typedef enum {
    MSC_MODE_OFF    = 0,
    MSC_MODE_ONCE   = 1,
    MSC_MODE_ALWAYS = 2,
    MSC_MODE_MAX
} msc_mode_t;

extern uint8_t g_msc_mode;
void profile_msc_set(uint8_t mode);

extern uint8_t g_ui_pref;
void profile_ui_set(uint8_t pref);

#define PROFILE_HOST_HOLD_MS  10000u   /* 串口静默超过 10s 才认为上位机走了 */

void profile_host_set(int ch, uint8_t duty_percent);
void profile_host_set_all(uint8_t duty_percent);
void profile_host_clear_all(void);
void profile_host_ping(void);          /* 收到任意串口帧 → 只刷新保活计时 */

void profile_host_claim_mask(uint16_t mask);

/* 当前接管位图（网页 /t 的 hm 字段用） */
uint16_t profile_host_mask(void);

/* 行显示态（正常 / 转速丢失 / 不报警） */
uint8_t profile_row_state(int ch);

#endif /* _FAN_PROFILE_H_ */
