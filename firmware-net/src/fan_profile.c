/* SPDX-License-Identifier: MIT */
#include "fan_profile.h"
#include "fan_io.h"
#include "usbnet.h"
#include "usb_descriptors.h"
#include "board.h"
#include "ds18b20.h"

#include "pico/stdlib.h"
#include "cfg_store.h"
#include "preset_store.h"
#include "msc_disk.h"        /* 载入预设后重建 U 盘卷标/地址文件 */

#include <string.h>
#include <stdio.h>           /* snprintf：预设名兜底 / 导出编码 */

/* ---- 身份指针（由 main 传入 usbnet/usbd 的静态串）---- */
const char *g_dev_sn = "000000000000";
const char *g_dev_hostname = "TFC-0000";
const char *g_dev_ip = "192.168.100.1";

/* ---- 全局配置 ---- */
profile_ch_t g_prof[PROFILE_CH_MAX];
uint8_t g_prof_count = PROFILE_CH_MAX;

char g_dev_name[DEVICE_NAME_LEN];

const char *device_name(void)
{
    return g_dev_name[0] ? g_dev_name : DEVICE_MODEL;
}

/* 心跳灯开关（整机一个，跟曲线一起存进配置记录）。main.c 只读它。 */
bool g_led_on = true;

void profile_led_set(bool on)
{
    g_led_on = on;
}

uint8_t g_msc_mode = MSC_MODE_ONCE;

void profile_msc_set(uint8_t mode)
{
    if (mode < MSC_MODE_MAX) g_msc_mode = mode;
}

/* 设备 IP 第三段：0 = UID 派生默认，100..229 = 手动指定 */
uint8_t g_ip_net3 = 0;
bool profile_set_ip_net3(uint8_t net3)
{
    if (net3 != 0u && (net3 < 100u || net3 > 229u)) return false;
    g_ip_net3 = net3;
    fan_profile_request_save();    /* 主循环落地，这里只置标志 */
    return true;
}

uint8_t g_ui_pref = 0;

void profile_ui_set(uint8_t pref)
{
    g_ui_pref = pref & 0x3Fu;
}

/* 转速丢失去抖：记录"开始在计时"的时刻，0 = 未计时 */
static uint32_t s_tach_bad_since[PROFILE_CH_MAX];
static uint32_t s_tach_lost_start[PROFILE_CH_MAX];

/* 空槽位探测：见过一次转速就永久认定"这路有风扇"（拔掉后走转速丢失，不退回未接） */
static uint8_t  s_seen_spin[PROFILE_CH_MAX];
static uint32_t s_boot_ms;                 /* 探测期/宽限期的起点 */

/* 上位机接管位图 + 保活时钟（见 fan_profile.h 的说明） */
static uint16_t s_host_mask;      /* bit i = 第 i 路当前由上位机接管 */
static uint32_t s_host_rx_ms;     /* 最后收到串口帧的时刻 */
static bool     s_host_rx_seen;

#define CFG_IMP_PRESET_N   (PRESET_COUNT - PRESET_USER_FIRST)
static preset_cfg_t  s_imp_cfg[CFG_IMP_PRESET_N];
static char          s_imp_name[CFG_IMP_PRESET_N][PRESET_NAME_LEN];
static uint8_t       s_imp_n;         /* 这次解析出几组（0 = 文件里没有预设） */

static void load_defaults(void)
{
    static const uint8_t dt[PROFILE_CURVE_POINTS] = { 20, 40, 60, 70, 80, 90, 100 };
    static const uint8_t dd[PROFILE_CURVE_POINTS] = { 40, 40, 65, 65, 65, 95, 100 };

    for (int i = 0; i < PROFILE_CH_MAX; i++) {
        profile_ch_t *c = &g_prof[i];
        c->temp_src      = PROFILE_SRC_BOARD;
        c->ctrl          = PROFILE_CTRL_CURVE;
        c->alarm_on      = 0;                /* 出厂不报转速丢失（风扇本身不带测速的很多） */
        c->duty_manual   = 50;
        c->duty_failsafe = 45;               /* 失效兜底默认值 */
        c->duty_start    = 35;               /* 低于 35% 不判"转速丢失" */
        memcpy(c->curve_t, dt, sizeof(dt));
        memcpy(c->curve_d, dd, sizeof(dd));
        memset(c->name, 0, sizeof(c->name)); /* 空 = 网页显示"通道 N" */
        /* 实时段清零 */
        c->host_on = 0;
        c->duty_host = 0;
        c->absent = 0;
        c->tach_lost = 0;
        c->lost_s = 0;
        c->rpm = 0;
        c->temp_c_x10 = -999;
        c->active_src = PROFILE_SRC_BOARD;
        c->duty_out = 0;
        c->curve_t10 = PROFILE_HYST_NONE;
        c->curve_duty = 0;
        c->slew_x10 = 0;
    }
    g_led_on = true;                          /* 心跳灯出厂开启 */
    g_msc_mode = MSC_MODE_ONCE;               /* U盘出厂「每台电脑一次」 */
    g_ip_net3 = 0;                            /* IP 回到 UID 派生默认 */
    g_dev_name[0] = '\0';                     /* 名称回到型号（device_name() 兜底） */
    g_ui_pref = 0;                            /* 界面回到 中文 / 浅色 / Intel 蓝 */
}

static void curve_hyst_reset(profile_ch_t *c)
{
    c->curve_t10  = PROFILE_HYST_NONE;
    c->curve_duty = 0;
}

static uint8_t duty_slew(profile_ch_t *c, uint8_t target, uint32_t dt_ms)
{
    int tgt  = (int)target * 10;                              /* 0.1% 单位 */
    int step = (int)(dt_ms * PROFILE_SLEW_PCT_S / 100u);      /* 100ms → 0.8% */
    if (step < 1) step = 1;

    if (c->slew_x10 < tgt) {
        c->slew_x10 = (int16_t)((c->slew_x10 + step > tgt) ? tgt : c->slew_x10 + step);
    } else if (c->slew_x10 > tgt) {
        c->slew_x10 = (int16_t)((c->slew_x10 - step < tgt) ? tgt : c->slew_x10 - step);
    }
    return (uint8_t)(c->slew_x10 / 10);
}

int profile_fix(profile_ch_t *c)
{
    if (!c) return 0;
    curve_hyst_reset(c);      /* 曲线被改写，锚点立刻作废 */
    int changed = 0;
    for (int i = 0; i < PROFILE_CURVE_POINTS; i++) {
        int lo = (i == 0) ? PROFILE_CURVE_TMIN
                          : (c->curve_t[i - 1] + PROFILE_CURVE_TGAP);
        if (c->curve_t[i] < lo) { c->curve_t[i] = (uint8_t)lo; changed++; }
    }
    for (int i = PROFILE_CURVE_POINTS - 1; i >= 0; i--) {
        int hi = (i == PROFILE_CURVE_POINTS - 1) ? PROFILE_CURVE_TMAX
                    : (c->curve_t[i + 1] - PROFILE_CURVE_TGAP);
        if (c->curve_t[i] > hi) { c->curve_t[i] = (uint8_t)hi; changed++; }
    }
    for (int i = 1; i < PROFILE_CURVE_POINTS; i++) {
        if (c->curve_d[i] < c->curve_d[i - 1]) {
            c->curve_d[i] = c->curve_d[i - 1];
            changed++;
        }
    }
    return changed;
}

/* 曲线插值：t10 为 0.1℃ */
static uint8_t curve_at10(const profile_ch_t *c, int t10)
{
    const int n = PROFILE_CURVE_POINTS;
    if (t10 <= c->curve_t[0] * 10)       return c->curve_d[0];
    if (t10 >= c->curve_t[n - 1] * 10)   return c->curve_d[n - 1];
    for (int i = 0; i < n - 1; i++) {
        int a = c->curve_t[i] * 10, b = c->curve_t[i + 1] * 10;
        if (t10 >= a && t10 <= b) {
            int da = c->curve_d[i], db = c->curve_d[i + 1];
            if (b == a) return (uint8_t)db;
            return (uint8_t)(da + (int)((long)(db - da) * (t10 - a) / (b - a)));
        }
    }
    return c->curve_d[n - 1];
}

/* 带滞环的曲线求值：温度没走出带宽就沿用上一次的输出 */
static uint8_t curve_duty_hyst(profile_ch_t *c, int t10)
{
    if (c->curve_t10 != PROFILE_HYST_NONE) {
        int d = t10 - (int)c->curve_t10;
        if (d < 0) d = -d;
        if (d < PROFILE_HYST_C10) return c->curve_duty;
    }
    c->curve_t10  = (int16_t)t10;
    c->curve_duty = curve_at10(c, t10);
    return c->curve_duty;
}

static profile_src_t resolve_src(const profile_ch_t *c, bool *ok, int16_t *out_x10)
{
    bool board_ok = ds18b20_is_valid(0);
    bool remote_ok = (NUM_TEMP_SENSORS > 1) ? ds18b20_is_valid(1) : false;
    profile_src_t want = (profile_src_t)c->temp_src;

    profile_src_t effective;
    if (want == PROFILE_SRC_FAILSAFE) {
        effective = PROFILE_SRC_FAILSAFE;
    } else if (want == PROFILE_SRC_BOARD) {
        effective = board_ok ? PROFILE_SRC_BOARD
                   : (remote_ok ? PROFILE_SRC_REMOTE : PROFILE_SRC_FAILSAFE);
    } else {
        effective = remote_ok ? PROFILE_SRC_REMOTE
                   : (board_ok ? PROFILE_SRC_BOARD : PROFILE_SRC_FAILSAFE);
    }

    *ok = false;
    *out_x10 = 0;
    if (effective == PROFILE_SRC_BOARD && board_ok) {
        *ok = true;
        *out_x10 = (int16_t)(ds18b20_get_temp(0) * 10 / 16);   /* raw ×16 → 0.1℃ */
    } else if (effective == PROFILE_SRC_REMOTE && remote_ok) {
        *ok = true;
        *out_x10 = (int16_t)(ds18b20_get_temp(1) * 10 / 16);
    }
    return effective;
}

/* 四级仲裁：上位机 > 手动 > 失效兜底 > 曲线 */
uint8_t profile_calc_duty_ex(int ch, uint8_t *owner)
{
    if (ch < 0 || ch >= PROFILE_CH_MAX) {
        if (owner) *owner = PROFILE_OWNER_CURVE;
        return 0;
    }
    profile_ch_t *c = &g_prof[ch];

    /* ① 上位机接管：本地设定整个让位 */
    if (c->host_on) {
        if (owner) *owner = PROFILE_OWNER_HOST;
        return c->duty_host;
    }

    /* ② 手动固定 */
    if (c->ctrl == PROFILE_CTRL_MANUAL) {
        if (owner) *owner = PROFILE_OWNER_MANUAL;
        return c->duty_manual;
    }

    /* ③/④ 自动曲线：先解析温度源（含自动降级） */
    bool ok = false;
    int16_t t10 = 0;
    profile_src_t eff = resolve_src(c, &ok, &t10);
    c->active_src = (uint8_t)eff;
    c->temp_c_x10 = ok ? t10 : -999;

    if (!ok || eff == PROFILE_SRC_FAILSAFE) {
        if (owner) *owner = PROFILE_OWNER_FAILSAFE;
        return c->duty_failsafe;
    }
    if (t10 < 0) t10 = 0;
    if (owner) *owner = PROFILE_OWNER_CURVE;
    return curve_duty_hyst(c, t10);
}

uint8_t profile_row_state(int ch)
{
    if (ch < 0 || ch >= PROFILE_CH_MAX) return PROFILE_ROW_OK;
    profile_ch_t *c = &g_prof[ch];
    /* 优先级：未接风扇 > 转速丢失（报警开 / 关）> 正常。
     * "不报警"只在真的丢了转速时才有意义，正常运转的通道不该挂这个标签。 */
    if (c->absent)   return PROFILE_ROW_ABSENT;
    if (c->tach_lost) return c->alarm_on ? PROFILE_ROW_STALL : PROFILE_ROW_MUTED;
    return PROFILE_ROW_OK;
}

void profile_copy_settings(int src_ch, uint8_t mask, const uint8_t *dst, int n_dst)
{
    if (src_ch < 0 || src_ch >= PROFILE_CH_MAX) return;
    profile_ch_t *s = &g_prof[src_ch];

    for (int k = 0; k < n_dst; k++) {
        int i = dst[k];
        if (i < 0 || i >= PROFILE_CH_MAX || i == src_ch) continue;
        profile_ch_t *d = &g_prof[i];
        if (mask & PROFILE_COPY_CURVE) {
            memcpy(d->curve_t, s->curve_t, sizeof(d->curve_t));
            memcpy(d->curve_d, s->curve_d, sizeof(d->curve_d));
            d->duty_failsafe = s->duty_failsafe;   /* 兜底随曲线一起走 */
            d->duty_manual   = s->duty_manual;     /* 手动固定值一起走 */
            curve_hyst_reset(d);                   /* 目标路曲线换了，锚点作废 */
        }
        if (mask & PROFILE_COPY_TSRC)  d->temp_src = s->temp_src;
        if (mask & PROFILE_COPY_ALARM) d->alarm_on = s->alarm_on;
        if (mask & PROFILE_COPY_KICK)  d->duty_start = s->duty_start;
    }
}

void profile_host_set(int ch, uint8_t duty_percent)
{
    if (ch < 0 || ch >= PROFILE_CH_MAX) return;
    if (duty_percent > 100) duty_percent = 100;
    g_prof[ch].host_on   = 1;
    g_prof[ch].duty_host = duty_percent;
    s_host_mask |= (uint16_t)(1u << ch);
    profile_host_ping();
}

void profile_host_set_all(uint8_t duty_percent)
{
    if (duty_percent > 100) duty_percent = 100;
    uint16_t all = (uint16_t)((1u << PROFILE_CH_MAX) - 1u);
    for (int i = 0; i < PROFILE_CH_MAX; i++) {
        g_prof[i].host_on   = 1;
        g_prof[i].duty_host = duty_percent;
    }
    s_host_mask |= all;
    profile_host_ping();
}

void profile_host_claim_mask(uint16_t mask)
{
    mask &= (uint16_t)((1u << PROFILE_CH_MAX) - 1u);

    for (int i = 0; i < PROFILE_CH_MAX; i++) {
        profile_ch_t *c = &g_prof[i];
        if (mask & (uint16_t)(1u << i)) {
            if (!c->host_on && c->duty_host == 0 && c->duty_out > 0)
                c->duty_host = c->duty_out;
            c->host_on = 1;
        } else if (c->host_on) {
            c->host_on   = 0;
            c->duty_host = 0;
        }
    }
    s_host_mask = mask;
    profile_host_ping();
}

uint16_t profile_host_mask(void)
{
    return s_host_mask;
}

void profile_host_clear_all(void)
{
    for (int i = 0; i < PROFILE_CH_MAX; i++) {
        g_prof[i].host_on   = 0;
        g_prof[i].duty_host = 0;
    }
    s_host_mask    = 0;
    s_host_rx_seen = false;
}

void profile_host_ping(void)
{
    s_host_rx_ms   = to_ms_since_boot(get_absolute_time());
    s_host_rx_seen = true;
}

static volatile bool     s_save_req;
static volatile int8_t   s_save_result;     /* 0 = 还没保存过，1 = 成功，-1 = 失败 */
static volatile uint32_t s_save_seq;        /* 成功落盘后的 seq */

/* g_prof[] → 一条记录（只含配置字段，实时量不落盘） */
static void build_cfg(profile_cfg_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->ch_count = g_prof_count;
    cfg->led_on   = g_led_on ? 1 : 0;
    cfg->ip_net3  = g_ip_net3;
    cfg->flags    = (uint8_t)((g_msc_mode + 1u) | (unsigned)(g_ui_pref << 2));
    memcpy(cfg->dev_name, g_dev_name, DEVICE_NAME_LEN);
    for (int i = 0; i < PROFILE_CH_MAX; i++)
        memcpy(&cfg->ch[i], &g_prof[i], sizeof(profile_cfg_ch_t));
}

static void sanitize_name_n(char *s, size_t cap)
{
    if (cap == 0u) return;
    size_t i = 0;
    while (i + 1u < cap && s[i]) {
        uint8_t b = (uint8_t)s[i];
        if (b < 0x20u || b == 0x7Fu) break;
        i++;
    }
    s[i] = '\0';
    while (i > 0u && s[i - 1u] == ' ') s[--i] = '\0';
}

static void sanitize_name(char *s)
{
    sanitize_name_n(s, PROFILE_NAME_LEN);
}

/* 通道名/设备名共用：超长按 UTF-8 字符边界截，剔除控制字符。 */
static void copy_name(char *dst, size_t cap, const char *name)
{
    if (!name || cap == 0u) { dst[0] = '\0'; return; }
    size_t n = strlen(name);
    if (n > cap - 1u) {
        n = cap - 1u;
        while (n > 0u && ((uint8_t)name[n] & 0xC0u) == 0x80u) n--;
    }
    memcpy(dst, name, n);
    dst[n] = '\0';
    sanitize_name_n(dst, cap);
}

void profile_set_device_name(const char *name)
{
    copy_name(g_dev_name, DEVICE_NAME_LEN, name);
    fan_profile_request_save();    /* 主循环落地；这里可能在 TCP 回调里 */
}

void profile_set_name(int ch, const char *name)
{
    if (ch < 0 || ch >= PROFILE_CH_MAX) return;
    copy_name(g_prof[ch].name, PROFILE_NAME_LEN, name);
}

static void apply_cfg(const profile_cfg_t *cfg)
{
    for (int i = 0; i < PROFILE_CH_MAX; i++) {
        const profile_cfg_ch_t *s = &cfg->ch[i];
        profile_ch_t           *d = &g_prof[i];

        memset(d, 0, sizeof(*d));                  /* 实时段清零 */
        memcpy(d, s, sizeof(profile_cfg_ch_t));    /* 配置段整段搬 */

        d->temp_src      = (s->temp_src < 3) ? s->temp_src : 0;
        d->ctrl          = (s->ctrl < 2) ? s->ctrl : 0;
        d->alarm_on      = s->alarm_on ? 1 : 0;
        d->duty_manual   = (s->duty_manual   <= 100) ? s->duty_manual   : 45;
        d->duty_failsafe = (s->duty_failsafe <= 100) ? s->duty_failsafe : 45;
        d->duty_start    = (s->duty_start <= PROFILE_KICK_MAX) ? s->duty_start : 35;
        sanitize_name(d->name);

        profile_fix(d);

        d->temp_c_x10 = -999;
        d->duty_out   = 0;
    }
    g_led_on = cfg->led_on ? true : false;

    switch (cfg->flags & 0x03u) {
    case 1u: g_msc_mode = MSC_MODE_OFF;    break;
    case 3u: g_msc_mode = MSC_MODE_ALWAYS; break;
    default: g_msc_mode = MSC_MODE_ONCE;   break;   /* 0 / 2 / 0xFF / 越界 */
    }

    {
        uint8_t ui = (uint8_t)((cfg->flags >> 2) & 0x3Fu);
        if ((ui & 0x0Fu) >= 12u) ui &= 0x30u;
        g_ui_pref = ui;
    }

    g_ip_net3 = (cfg->ip_net3 == 0u ||
                 (cfg->ip_net3 >= 100u && cfg->ip_net3 <= 229u))
                    ? cfg->ip_net3 : 0u;

    /* 设备名：老记录（v4）没有这个字段，load 时已补 0 = 未设置 = 型号 */
    memcpy(g_dev_name, cfg->dev_name, DEVICE_NAME_LEN);
    sanitize_name_n(g_dev_name, DEVICE_NAME_LEN);
}

void fan_profile_init(void)
{
    g_dev_sn        = usbd_get_serial();
    g_dev_hostname  = usbnet_hostname();
    g_dev_ip        = usbnet_ip_str();
    g_prof_count    = fan_io_get_fan_count();

    s_boot_ms = to_ms_since_boot(get_absolute_time());
    memset(s_seen_spin, 0, sizeof(s_seen_spin));
    memset(s_tach_bad_since, 0, sizeof(s_tach_bad_since));
    memset(s_tach_lost_start, 0, sizeof(s_tach_lost_start));

    cfg_store_init();
    preset_store_init();

    extern uint8_t __flash_binary_end[];
    uint32_t bin_end = (uint32_t)((uintptr_t)__flash_binary_end - (uintptr_t)XIP_BASE);
    cfg_store_layout_check(bin_end);
    preset_store_layout_check(bin_end);

    profile_cfg_t cfg;
    int rc = cfg_store_load(&cfg);
    if (rc == CFG_OK) {
        apply_cfg(&cfg);
        s_save_seq    = cfg_store_seq();
        s_save_result = 1;
    } else {
        load_defaults();
        s_save_seq    = 0;
        s_save_result = 0;
    }

    usbnet_set_ip(g_ip_net3);
    g_dev_ip = usbnet_ip_str();
}

bool fan_profile_save(void)
{
    /* 静态缓冲：整条记录不走栈，program 时从 RAM 读也更直观 */
    static profile_cfg_t cfg;

    build_cfg(&cfg);
    bool ok = (cfg_store_save(&cfg) == CFG_OK);
    if (ok) s_save_seq = cfg_store_seq();
    s_save_result = ok ? 1 : -1;
    return ok;
}

void fan_profile_request_save(void)
{
    s_save_req = true;
}

void fan_profile_poll(void)
{
    /* 预设擦/写排队在这里真正执行（关中断几十 ms）；同一拍不再叠 cfg 保存的擦写 */
    bool preset_work = preset_store_poll();
    if (!s_save_req) return;
    if (preset_work) return;  /* 这一拍刚动过 Flash：cfg 保存推到下一拍，避免连续两段关中断擦写 */
    s_save_req = false;
    fan_profile_save();
}

bool fan_profile_flash_busy(void)
{
    return s_save_req || preset_store_busy();
}

int fan_profile_save_result(void)
{
    return (int)s_save_result;
}

uint32_t fan_profile_saved_seq(void)
{
    return s_save_seq;
}

void fan_profile_factory_reset(void)
{
    load_defaults();
    preset_store_erase_all_req();
    /* 走异步落盘：这里很可能在 HTTP 回调栈里，直接擦会卡住正在传的页面 */
    s_save_req = true;
}

#define CFG_XFER_MAGIC     "TFC1"
#define CFG_XFER_VER       1u
#define CFG_XFER_HDR_BYTES 8u          /* magic4 + ver2 + len2 */
#define CFG_XFER_CRC_BYTES 2u
#define CFG_XFER_CFG_END   (CFG_XFER_HDR_BYTES + (uint32_t)sizeof(profile_cfg_t))
#define CFG_XFER_PRESET_ENT (1u + 1u + PRESET_NAME_LEN + (uint32_t)sizeof(preset_cfg_t))
#define CFG_XFER_RAW_MAX   (CFG_XFER_CFG_END + 1u \
                            + CFG_IMP_PRESET_N * CFG_XFER_PRESET_ENT \
                            + CFG_XFER_CRC_BYTES)
#define CFG_XFER_TEXT_MAX  (8u + (CFG_XFER_RAW_MAX + 2u) / 3u * 4u + 1u)

/* 导出/导入共用的二进制块缓冲：单线程，导出编码完才返回 text，中间不会被导入插队 */
static uint8_t       s_xfer_raw[CFG_XFER_RAW_MAX];

static const char b64_tab[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static int b64_val(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

/* 把 raw[len] base64 编码到 out，返回写出长度（不含结尾 '\0'） */
static size_t b64_encode(const uint8_t *raw, size_t len, char *out, size_t cap)
{
    size_t n = 0;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = (uint32_t)raw[i] << 16;
        if (i + 1 < len) v |= (uint32_t)raw[i + 1] << 8;
        if (i + 2 < len) v |= raw[i + 2];
        if (n + 4 >= cap) break;
        out[n++] = b64_tab[(v >> 18) & 0x3F];
        out[n++] = b64_tab[(v >> 12) & 0x3F];
        out[n++] = (i + 1 < len) ? b64_tab[(v >> 6) & 0x3F] : '=';
        out[n++] = (i + 2 < len) ? b64_tab[v & 0x3F] : '=';
    }
    out[n] = '\0';
    return n;
}

/* base64 解码，返回解出的字节数；失败返回 -1 */
static int b64_decode(const char *in, size_t len, uint8_t *out, size_t cap)
{
    size_t n = 0;
    int    acc = 0, bits = 0;
    for (size_t i = 0; i < len; i++) {
        char c = in[i];
        if (c == '=') break;
        if (c == '\r' || c == '\n' || c == ' ' || c == '\t') continue;
        int v = b64_val(c);
        if (v < 0) return -1;
        acc = (acc << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (n >= cap) return -1;
            out[n++] = (uint8_t)((acc >> bits) & 0xFF);
        }
    }
    return (int)n;
}

const char *fan_profile_export_text(bool with_presets)
{
    /* 两块 static：base64 编码时源和目标是同时存在的，省不掉 */
    static char    text[CFG_XFER_TEXT_MAX];
    uint8_t *raw = s_xfer_raw;

    profile_cfg_t cfg;
    build_cfg(&cfg);

    memcpy(raw, CFG_XFER_MAGIC, 4);
    raw[4] = (uint8_t)CFG_XFER_VER;
    raw[5] = 0u;
    raw[6] = (uint8_t)((uint32_t)sizeof(cfg) & 0xFFu);
    raw[7] = (uint8_t)(((uint32_t)sizeof(cfg) >> 8) & 0xFFu);
    memcpy(raw + CFG_XFER_HDR_BYTES, &cfg, sizeof(cfg));

    uint32_t off = CFG_XFER_CFG_END;
    uint32_t pn_off = off;            /* pn 先占位，数完回填 */
    raw[off++] = 0u;
    if (with_presets) {
        uint8_t pn = 0;
        for (uint8_t i = 0; i < (uint8_t)CFG_IMP_PRESET_N; i++) {
            int  slot = (int)PRESET_USER_FIRST + (int)i;
            preset_cfg_t pc;
            char nm[PRESET_NAME_LEN];
            /* 空槽不写进文件：导入侧只看到真实存在的预设，不用再判空 */
            if (!preset_store_load(slot, &pc, nm, sizeof(nm))) continue;
            size_t nl = strlen(nm);
            if (nl >= PRESET_NAME_LEN) nl = PRESET_NAME_LEN - 1u;
            raw[off++] = (uint8_t)slot;
            raw[off++] = (uint8_t)nl;
            memcpy(raw + off, nm, nl);
            off += (uint32_t)nl;
            memcpy(raw + off, &pc, sizeof(pc));
            off += (uint32_t)sizeof(pc);
            pn++;
        }
        raw[pn_off] = pn;
    }

    uint16_t crc = cfg_crc16(raw, off);
    raw[off++] = (uint8_t)(crc & 0xFF);
    raw[off++] = (uint8_t)(crc >> 8);

    memcpy(text, "TFC1:", 5);
    b64_encode(raw, off, text + 5, sizeof(text) - 5);
    return text;
}

bool fan_profile_import_text(const char *text, bool *out_changed, uint8_t *out_presets)
{
    if (out_changed) *out_changed = false;
    if (out_presets) *out_presets = 0u;
    s_imp_n = 0u;                       /* 上一次的暂存作废 */
    if (!text || strncmp(text, "TFC1:", 5) != 0) return false;

    uint8_t *raw = s_xfer_raw;
    int n = b64_decode(text + 5, strlen(text + 5), raw, sizeof(s_xfer_raw));
    if (n < (int)(CFG_XFER_CFG_END + 1u + CFG_XFER_CRC_BYTES)) return false;
    if (memcmp(raw, CFG_XFER_MAGIC, 4) != 0) return false;

    uint16_t ver = (uint16_t)(raw[4] | ((uint16_t)raw[5] << 8));
    if (ver != CFG_XFER_VER) return false;
    uint16_t len = (uint16_t)(raw[6] | ((uint16_t)raw[7] << 8));
    if (len != (uint16_t)sizeof(profile_cfg_t)) return false;

    /* CRC 覆盖到结尾之前的所有字节，长度由解码结果决定（预设块是变长的） */
    uint32_t end = (uint32_t)n - CFG_XFER_CRC_BYTES;
    uint16_t want_crc = (uint16_t)(raw[end] | ((uint16_t)raw[end + 1u] << 8));
    if (cfg_crc16(raw, end) != want_crc) return false;

    profile_cfg_t cfg;
    memcpy(&cfg, raw + CFG_XFER_HDR_BYTES, sizeof(cfg));

    /* ---- 预设块：先完整解析一遍，任何一个字节不对就整份拒绝 ---- */
    uint32_t off = CFG_XFER_CFG_END;
    if (off >= end) return false;
    uint8_t pn = raw[off++];
    if (pn > (uint8_t)CFG_IMP_PRESET_N) return false;
    for (uint8_t i = 0; i < pn; i++) {
        if (off + 2u > end) return false;
        uint8_t slot = raw[off++];
        uint8_t nl   = raw[off++];
        if (slot < PRESET_USER_FIRST || slot >= PRESET_COUNT) return false;
        if (nl >= PRESET_NAME_LEN) return false;
        if (off + (uint32_t)nl + (uint32_t)sizeof(preset_cfg_t) > end) return false;
        memset(s_imp_name[i], 0, PRESET_NAME_LEN);
        memcpy(s_imp_name[i], raw + off, nl);
        off += (uint32_t)nl;
        memcpy(&s_imp_cfg[i], raw + off, sizeof(preset_cfg_t));
        off += (uint32_t)sizeof(preset_cfg_t);
    }
    if (off != end) return false;          /* 尾巴多出字节 → 不是我们写的 */
    s_imp_n = pn;

    /* 记下旧值，apply_cfg 收敛后再比，避免老格式 flags 误判 */
    uint8_t old_ip = g_ip_net3;
    uint8_t old_msc = g_msc_mode;

    apply_cfg(&cfg);

    /* IP 与 U盘模式改了必须重启才生效 */
    bool need_reboot = (g_ip_net3 != old_ip) || (g_msc_mode != old_msc);
    /* 导入的 IP 要应用到网卡（apply_cfg 只改内存里的 g_ip_net3） */
    usbnet_set_ip(g_ip_net3);
    g_dev_ip = usbnet_ip_str();
    msc_disk_init();                  /* 设备名可能不同 → 重建 U 盘映像 */

    fan_profile_request_save();       /* 主循环落地，这里只置标志 */
    if (out_changed) *out_changed = need_reboot;
    if (out_presets) *out_presets = pn;
    return true;
}

static void preset_name_or_default(char *dst, size_t cap, const char *src, int slot)
{
    if (!src || !*src) {
        snprintf(dst, cap, "预设%d", slot + 1);
        return;
    }
    size_t n = strlen(src);
    if (n > cap - 1u) {
        n = cap - 1u;
        while (n > 0u && ((uint8_t)src[n] & 0xC0u) == 0x80u) n--;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

bool fan_profile_preset_import(int src, int dst)
{
    if (src < 0 || src >= (int)s_imp_n) return false;
    if (dst < (int)PRESET_USER_FIRST || dst >= (int)PRESET_COUNT) return false;
    char nm[PRESET_NAME_LEN];
    preset_name_or_default(nm, sizeof(nm), s_imp_name[src], dst);
    return preset_store_save_req(dst, &s_imp_cfg[src], nm);
}

const char *fan_profile_preset_import_name(int src)
{
    if (src < 0 || src >= (int)s_imp_n) return NULL;
    return s_imp_name[src];
}


static const uint8_t s_bi_curve_d[PRESET_BI_COUNT][PROFILE_CURVE_POINTS] = {
    { 40,  40,  65,  65,  65,  95, 100 },  /* 默认：出厂曲线 */
    { 20,  25,  40,  50,  65,  85, 100 },  /* 静音 */
    { 20,  35,  55,  70,  85,  95, 100 },  /* 均衡 */
    { 20,  50,  70,  85,  95, 100, 100 },  /* 性能 */
    { 100, 100, 100, 100, 100, 100, 100 }, /* 全速 */
};

static const char *const s_bi_name[PRESET_BI_COUNT] = {
    "Default", "Silent", "Balanced", "Performance", "Full speed"
};

bool fan_profile_preset_is_builtin(int idx)
{
    return idx >= 0 && idx < (int)PRESET_BI_COUNT;
}

const char *fan_profile_preset_builtin_name(int idx)
{
    return fan_profile_preset_is_builtin(idx) ? s_bi_name[idx] : "";
}

bool fan_profile_preset_builtin_load(int idx)
{
    if (!fan_profile_preset_is_builtin(idx)) return false;

    static const uint8_t dt[PROFILE_CURVE_POINTS] = { 20, 40, 60, 70, 80, 90, 100 };
    const bool full = (idx == (int)PRESET_BI_FULL);

    for (int i = 0; i < PROFILE_CH_MAX; i++) {
        profile_ch_t *c = &g_prof[i];
        c->ctrl          = full ? PROFILE_CTRL_MANUAL : PROFILE_CTRL_CURVE;
        c->duty_manual   = full ? 100u : 50u;
        c->duty_failsafe = 45;
        c->duty_start    = 35;
        memcpy(c->curve_t, dt, sizeof(dt));
        memcpy(c->curve_d, s_bi_curve_d[idx], sizeof(s_bi_curve_d[idx]));
        curve_hyst_reset(c);        /* 曲线整条换了，锚点作废 */
    }
    fan_profile_request_save();
    return true;
}

bool fan_profile_preset_save(int idx, const char *name)
{
    if (fan_profile_preset_is_builtin(idx)) return false;   /* 内置槽不可覆盖 */

    static preset_cfg_t cfg;
    for (int i = 0; i < PROFILE_CH_MAX; i++) {
        const profile_ch_t *s = &g_prof[i];
        preset_ch_t        *d = &cfg.ch[i];
        d->temp_src      = s->temp_src;
        d->ctrl          = s->ctrl;
        d->alarm_on      = s->alarm_on;
        d->duty_manual   = s->duty_manual;
        d->duty_failsafe = s->duty_failsafe;
        d->duty_start    = s->duty_start;
        memcpy(d->curve_t, s->curve_t, PROFILE_CURVE_POINTS);
        memcpy(d->curve_d, s->curve_d, PROFILE_CURVE_POINTS);
    }
    char nm[PRESET_NAME_LEN];
    preset_name_or_default(nm, sizeof(nm), name, idx);
    return preset_store_save_req(idx, &cfg, nm);
}

bool fan_profile_preset_load(int idx, bool *out_changed)
{
    if (out_changed) *out_changed = false;
    if (fan_profile_preset_is_builtin(idx)) return false;   /* 内置槽走 builtin_load */

    static preset_cfg_t cfg;
    char name[PRESET_NAME_LEN];
    if (!preset_store_load(idx, &cfg, name, sizeof(name))) return false;

    for (int i = 0; i < PROFILE_CH_MAX; i++) {
        const preset_ch_t *s = &cfg.ch[i];
        profile_ch_t      *d = &g_prof[i];

        d->temp_src      = (s->temp_src < 3) ? s->temp_src : 0;
        d->ctrl          = (s->ctrl < 2) ? s->ctrl : 0;
        d->alarm_on      = s->alarm_on ? 1 : 0;
        d->duty_manual   = (s->duty_manual   <= 100) ? s->duty_manual   : 45;
        d->duty_failsafe = (s->duty_failsafe <= 100) ? s->duty_failsafe : 45;
        d->duty_start    = (s->duty_start <= PROFILE_KICK_MAX) ? s->duty_start : 35;
        memcpy(d->curve_t, s->curve_t, PROFILE_CURVE_POINTS);
        memcpy(d->curve_d, s->curve_d, PROFILE_CURVE_POINTS);
        profile_fix(d);                 /* 曲线合法性 + 清滞环锚点 */
    }

    fan_profile_request_save();
    /* 预设不再改 IP / U 盘模式，永远不用重启 */
    if (out_changed) *out_changed = false;
    return true;
}

void fan_profile_preset_erase(int idx)
{
    if (fan_profile_preset_is_builtin(idx)) return;         /* 内置槽不可删 */
    preset_store_erase_req(idx);
}

void fan_profile_preset_info(int idx, bool *used, char *name, size_t name_cap)
{
    preset_info_t info;
    preset_store_info(idx, &info);
    if (used) *used = info.used;
    if (name && name_cap) {
        size_t n = strlen(info.name);
        if (n >= name_cap) n = name_cap - 1u;
        memcpy(name, info.name, n);
        name[n] = '\0';
    }
}

bool profile_probe_holdoff(void)
{
    uint32_t now = to_ms_since_boot(get_absolute_time());
    return (uint32_t)(now - s_boot_ms) <
           (PROFILE_PROBE_MS + PROFILE_PROBE_SETTLE_MS);
}

void fan_profile_tick(void)
{
    static uint32_t last = 0;
    uint32_t now = to_ms_since_boot(get_absolute_time());
    uint32_t dt_ms = 100u;
    if (last != 0 && (now - last) < 100u) return;
    if (last != 0) dt_ms = now - last;      /* 给斜坡用的真实拍间隔 */
    last = now;
    if (dt_ms > 500u) dt_ms = 500u;

    int nch = (g_prof_count > PROFILE_CH_MAX) ? PROFILE_CH_MAX : (int)g_prof_count;
    if (nch < 0) nch = 0;

    /* 刷新每路 RPM 快照 */
    for (int i = 0; i < PROFILE_CH_MAX; i++)
        g_prof[i].rpm = fan_io_get_rpm((uint8_t)i);

    /* ---- 上位机保活超时 → 交还本地 ---- */
    if (s_host_rx_seen &&
        (uint32_t)(now - s_host_rx_ms) >= PROFILE_HOST_HOLD_MS) {
        profile_host_clear_all();   /* 内部会把 s_host_rx_seen 置回 false */
    }

    /* 探测期 / 启动宽限都相对"控制环开跑"计，不用上电时刻 */
    bool probing = (uint32_t)(now - s_boot_ms) < PROFILE_PROBE_MS;
    bool grace   = (uint32_t)(now - s_boot_ms) < PROFILE_STARTUP_GRACE_MS;

    for (int i = 0; i < nch; i++) {
        uint8_t owner = PROFILE_OWNER_CURVE;
        uint8_t duty = profile_calc_duty_ex(i, &owner);
        if (duty > 100) duty = 100;

        if (owner == PROFILE_OWNER_HOST || owner == PROFILE_OWNER_MANUAL) {
            bool ok = false; int16_t t10 = 0;
            profile_src_t eff = resolve_src(&g_prof[i], &ok, &t10);
            g_prof[i].active_src = (uint8_t)eff;
            g_prof[i].temp_c_x10 = ok ? t10 : -999;
        }

        if (owner != PROFILE_OWNER_HOST && (probing || g_prof[i].absent))
            duty = PROFILE_PROBE_DUTY;

        if (owner == PROFILE_OWNER_CURVE && !probing && !g_prof[i].absent)
            duty = duty_slew(&g_prof[i], duty, dt_ms);
        else
            g_prof[i].slew_x10 = (int16_t)(duty * 10);

        g_prof[i].duty_out = duty;   /* 记录实际下发值（含 50% 探测） */

        if (owner != PROFILE_OWNER_HOST)
            fan_io_set_pwm((uint8_t)i, duty);

        /* ---- 先确认"这路到底有没有风扇" ---- */
        if (g_prof[i].rpm >= PROFILE_TACH_MIN_RPM) {
            s_seen_spin[i]     = 1;      /* 单向：见过一次就永久认定有风扇 */
            g_prof[i].absent   = 0;
        }
        if (!probing && !s_seen_spin[i]) g_prof[i].absent = 1;

        /* ---- 再判转速丢失 ---- */
        if (probing || g_prof[i].absent) {
            /* 探测期 / 空槽位：本来就没脉冲，报"丢失"是噪音 */
            s_tach_bad_since[i]  = 0;
            g_prof[i].tach_lost  = 0;
            s_tach_lost_start[i] = 0;
            g_prof[i].lost_s     = 0;
        } else if (!grace && duty > g_prof[i].duty_start &&
                   g_prof[i].rpm < PROFILE_TACH_MIN_RPM) {
            if (s_tach_bad_since[i] == 0u) s_tach_bad_since[i] = now ? now : 1u;
            if (!g_prof[i].tach_lost &&
                (uint32_t)(now - s_tach_bad_since[i]) >= PROFILE_TACH_LOST_MS) {
                g_prof[i].tach_lost  = 1;
                s_tach_lost_start[i] = now;
            }
            if (g_prof[i].tach_lost) {
                uint32_t secs = (uint32_t)(now - s_tach_lost_start[i]) / 1000u;
                g_prof[i].lost_s = (uint16_t)(secs > 0xFFFFu ? 0xFFFFu : secs);
            }
        } else {
            s_tach_bad_since[i]  = 0;
            g_prof[i].tach_lost  = 0;
            s_tach_lost_start[i] = 0;
            g_prof[i].lost_s     = 0;
        }
    }
}
