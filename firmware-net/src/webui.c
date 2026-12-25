/* SPDX-License-Identifier: MIT */
#include "webui.h"
#include "fan_profile.h"
#include "preset_store.h"    /* 预设列表：PRESET_COUNT / PRESET_NAME_LEN */
#include "fan_io.h"          /* 转速诊断（边沿数 / TACH 周期）*/
#include "msc_auto.h"        /* 网页打开 / 改 IP 时更新 U 盘自动显隐记录 */
#include "msc_disk.h"        /* 改设备名后重建 U 盘映像（卷标跟着设备名变） */
#include "msc_files.h"       /* 网页「下载安装包」下发的 zip */
#include "history.h"         /* 每通道 60 分钟转速历史（RAM 环形缓冲） */
#include "usbnet.h"
#include "board.h"
#include "ds18b20.h"         /* 两路探头温度：看板顶部同时显示 BRT / RMT */

#include "lwip/tcp.h"
#include "pico/stdlib.h"
#include "pico/time.h"
#include "pico/bootrom.h"    /* 网页「进入刷机模式」：跳 ROM 的 USB 引导 */
#include "hardware/watchdog.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "webui_page.h"

_Static_assert(WEB_PAGE_GZ_LEN + 179 <= TCP_SND_BUF,
               "网页 gzip 后超出 TCP_SND_BUF：删掉页面内容，或把 TCP_SND_BUF 调大");

#define HTTP_PORT        80

#define WEB_MAX_CONN     10

#define REQ_BUF_SIZE     4096

#define JSON_BUF_SIZE    4096
#define HEAD_BUF_SIZE    256
#define REPLY_BUF_SIZE   192

#define WEB_CONN_IDLE_MS 330000u

#define WEB_REQ_STALL_MS 1500u

#define WEB_ACCEPT_QUIET_MS 15000u

#define WEB_WRITE_STUCK_MS  1200u
#define WEB_WINDOW_STALL_MS 20000u

#define WEB_ACK_GRACE_MS 6000u


#define WEB_WRITE_CHUNK  TCP_MSS

/* ---- 一个 HTTP 连接 ---- */
typedef struct {
    struct tcp_pcb *pcb;
    char     req[REQ_BUF_SIZE];
    char     json[JSON_BUF_SIZE];
    char     head[HEAD_BUF_SIZE];
    char     reply[REPLY_BUF_SIZE];  /* /api/control 的回复体 */
    uint16_t req_len;
    const char *resp;                /* 响应体（指向上面某块常驻缓冲） */
    uint32_t resp_len;
    uint32_t queued;                 /* 已排入 tcp 队列的 body 字节数 */
    uint16_t hdr_len;
    uint8_t  hdr_sent;
    uint8_t  want_close;             /* 对端发了 FIN / 出错，由 poll 执行关闭 */
    uint8_t  close_after;            /* 响应体发完后由本端关闭（Connection: close） */
    uint8_t  served;                 /* 这条连接是否成功处理过至少一个请求 */
    uint32_t acc_ms;                 /* accept 时刻（判"连上但从不发请求"用） */
    uint32_t last_active_ms;         /* 最后一次收到数据 */
    uint32_t last_progress_ms;       /* 最后一次有新字节排进发送队列 */
} http_conn_t;

static http_conn_t s_conns[WEB_MAX_CONN];

static uint32_t s_hist_buf[HIST_BUCKET_MAX];


static uint32_t s_accepts, s_rejects, s_kills, s_fins, s_recycles;

static bool     s_reboot_armed;
static bool     s_bootsel;               /* 重启时直接跳 ROM 的 USB 引导，不回到固件 */
static uint32_t s_reboot_at;

static void webui_arm_reboot(void)
{
    if (s_reboot_armed) return;          /* 连点两次不要一直往后推 */
    s_reboot_armed = true;
    s_reboot_at = to_ms_since_boot(get_absolute_time()) + 800u;
}

static void webui_arm_bootsel(void)
{
    s_bootsel = true;
    webui_arm_reboot();
}


static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static const char *http_status_line(int code)
{
    switch (code) {
        case 200: return "200 OK";
        case 400: return "400 Bad Request";
        case 404: return "404 Not Found";
        default:  return "500 Internal Server Error";
    }
}

static http_conn_t *conn_of(void *arg)
{
    return (http_conn_t *)arg;
}

/* 清连接状态。只碰本地结构，绝不碰 pcb —— err 回调里 pcb 可能已被 lwIP 释放。 */
static void conn_reset(http_conn_t *c)
{
    c->pcb               = NULL;
    c->req_len           = 0;
    c->req[0]            = '\0';
    c->resp              = NULL;
    c->resp_len          = 0;
    c->queued            = 0;
    c->hdr_len           = 0;
    c->hdr_sent          = 0;
    c->want_close        = 0;
    c->close_after       = 0;
    c->served            = 0;
    c->acc_ms            = 0;
    c->last_active_ms    = 0;
    c->last_progress_ms  = 0;
}

static struct tcp_pcb *conn_detach(http_conn_t *c)
{
    struct tcp_pcb *pcb = c->pcb;
    c->pcb = NULL;
    if (!pcb) return NULL;
    tcp_arg(pcb, NULL);
    tcp_recv(pcb, NULL);
    tcp_sent(pcb, NULL);
    tcp_err(pcb, NULL);
    return pcb;
}

static void conn_finish(http_conn_t *c)
{
    struct tcp_pcb *pcb = conn_detach(c);
    conn_reset(c);
    if (!pcb) return;
    if (tcp_close(pcb) != ERR_OK) {
        /* 队列已空还关不掉（极少见），直接拆。数据已经 ACK 过，不会截断。 */
        tcp_abort(pcb);
    }
}

/* 强制关闭：对端不读 / 长时间无进展 / 请求非法 / 槽位要腾。 */
static void conn_kill(http_conn_t *c)
{
    s_kills++;
    struct tcp_pcb *pcb = conn_detach(c);
    conn_reset(c);
    if (pcb) tcp_abort(pcb);
}

static void conn_recycle(http_conn_t *c)
{
    c->resp             = NULL;
    c->resp_len         = 0;
    c->queued           = 0;
    c->hdr_len          = 0;
    c->hdr_sent         = 0;
    c->want_close       = 0;
    c->last_progress_ms = 0;
    c->last_active_ms   = to_ms_since_boot(get_absolute_time());
    s_recycles++;
}

static int tx_space(http_conn_t *c)
{
    int space = (int)tcp_sndbuf(c->pcb);
    if (space <= 0 || space > (int)TCP_SND_BUF) return 0;
    return space;
}

static bool http_step(http_conn_t *c, uint32_t now)
{
    if (!c->pcb) return false;

    bool wrote = false;

    /* --- 响应头：必须整块一次排进去，绝不半截拼接 --- */
    if (!c->hdr_sent) {
        int space = tx_space(c);
        if (space <= 0) return false;
        if (space < (int)c->hdr_len) return false;   /* 空间不够一个头，等 ACK 腾 */

        err_t e = tcp_write(c->pcb, c->head, c->hdr_len, TCP_WRITE_FLAG_COPY);
        if (e != ERR_OK) return false;
        c->hdr_sent = 1;
        c->last_progress_ms = now;
        wrote = true;
    }

    for (int guard = 0; guard < 32 && c->queued < c->resp_len; guard++) {
        int space = tx_space(c);
        if (space <= 0) break;

        uint32_t chunk = c->resp_len - c->queued;
        if (chunk > WEB_WRITE_CHUNK) chunk = WEB_WRITE_CHUNK;
        if (chunk > (uint32_t)space) chunk = (uint32_t)space;

        err_t e = tcp_write(c->pcb, c->resp + c->queued, (uint16_t)chunk,
                            TCP_WRITE_FLAG_COPY);
        if (e != ERR_OK) break;
        c->queued += chunk;
        c->last_progress_ms = now;
        wrote = true;
    }

    return wrote;
}

static err_t http_send_ex(http_conn_t *c, const void *body, uint32_t len, int code,
                          const char *content_type, bool gz)
{
    if (!c->pcb || !body) return ERR_ARG;

    int hlen = snprintf(c->head, sizeof(c->head),
        "HTTP/1.1 %s\r\n"
        "Content-Type: %s; charset=utf-8\r\n"
        "Content-Length: %lu\r\n"
        "%s"
        "Cache-Control: no-store\r\n"
        "Connection: keep-alive\r\n"
        "Keep-Alive: timeout=60\r\n"
        "\r\n",
        http_status_line(code), content_type ? content_type : "text/html",
        (unsigned long)len,
        gz ? "Content-Encoding: gzip\r\n" : "");
    if (hlen <= 0 || hlen >= (int)sizeof(c->head)) return ERR_MEM;

    c->hdr_len  = (uint16_t)hlen;
    c->hdr_sent = 0;
    c->resp     = (const char *)body;
    c->resp_len = len;
    c->queued   = 0;
    c->close_after      = 0;
    c->last_progress_ms = to_ms_since_boot(get_absolute_time());

    return ERR_OK;
}

static err_t http_send(http_conn_t *c, const char *body, uint32_t len, int code,
                       const char *content_type)
{
    return http_send_ex(c, body, len, code, content_type, false);
}

/* 二进制下载：Content-Type 不带 charset，另加 Content-Disposition 让浏览器存盘 */
static err_t http_send_download(http_conn_t *c, const uint8_t *body, uint32_t len,
                                const char *content_type, const char *filename)
{
    if (!c->pcb || !body) return ERR_ARG;

    int hlen = snprintf(c->head, sizeof(c->head),
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %lu\r\n"
        "Content-Disposition: attachment; filename=\"%s\"\r\n"
        "Cache-Control: no-store\r\n"
        "Connection: close\r\n"
        "\r\n",
        content_type, (unsigned long)len, filename);
    if (hlen <= 0 || hlen >= (int)sizeof(c->head)) return ERR_MEM;

    c->hdr_len  = (uint16_t)hlen;
    c->hdr_sent = 0;
    c->resp     = (const char *)body;
    c->resp_len = len;
    c->queued   = 0;
    c->close_after      = 1;          /* 头里写了 Connection: close，发完真的关 */
    c->last_progress_ms = to_ms_since_boot(get_absolute_time());

    return ERR_OK;
}

static void json_esc(char *dst, size_t cap, const char *src)
{
    size_t n = 0;
    for (; *src && n + 2u < cap; src++) {
        uint8_t b = (uint8_t)*src;
        if (b < 0x20u || b == 0x7Fu) continue;
        if (b == '"' || b == '\\') dst[n++] = '\\';
        dst[n++] = (char)b;
    }
    dst[n] = '\0';
}

static int16_t sensor_temp_x10(uint8_t idx)
{
    if (idx >= NUM_TEMP_SENSORS || !ds18b20_is_valid(idx)) return -999;
    return (int16_t)(ds18b20_get_temp(idx) * 10 / 16);
}

/* ---- 温度通道诊断（GET /api/tdiag）：探头是没接、CRC 错，还是读到了默认值 ---- */

static const char *temp_reason_text(uint8_t r, bool en)
{
    switch (r) {
    case TEMP_OK:        return en ? "OK" : "正常";
    case TEMP_NO_DEVICE: return en ? "No device response (not connected / poor contact)"
                                   : "无器件应答（没接 / 接触不良）";
    case TEMP_BUS_LOW:   return en ? "Bus stuck low (short circuit)" : "总线被拉死在低（短路）";
    case TEMP_CRC:       return en ? "CRC check failed (reading may be unreliable)"
                                   : "CRC 校验失败（读数可能不可靠）";
    case TEMP_RANGE:     return en ? "Out of range (-60 to 150 °C)" : "数值超出 -60~150℃";
    case TEMP_NODATA:    return en ? "Read all 00 / FF (bus floating)" : "读回全 00 / 全 FF（总线悬空）";
    default:             return en ? "Unknown" : "未知";
    }
}

static const char *build_tdiag_text(char *buf, size_t cap, bool en)
{
    int n = 0;
    for (uint8_t i = 0; i < NUM_TEMP_SENSORS; i++) {
        temp_diag_t g;
        ds18b20_get_diag(i, &g);
        bool    online = ds18b20_is_valid(i);
        int16_t raw    = ds18b20_get_temp(i);

        char tv[24];
        if (online) {
            int t10 = (int)raw * 10 / 16;
            const char *sign = (t10 < 0) ? "-" : "";
            int a = (t10 < 0) ? -t10 : t10;
            snprintf(tv, sizeof(tv), "%s%d.%d", sign, a / 10, a % 10);
        } else {
            snprintf(tv, sizeof(tv), "—");
        }

        const char *crc = g.crc_ok ? (en ? "OK" : "正确")
                        : g.crc_nonstandard ? (en ? "Non-standard" : "非标准")
                        : (en ? "Error" : "错误");

        int w;
        if (en) {
            w = snprintf(buf + n, cap - (size_t)n,
                "Channel %u (%s)\r\n"
                "  Online: %s\r\n"
                "  Temperature: %s °C\r\n"
                "  Device present: %s    CRC: %s\r\n"
                "  Raw 9 bytes: %02X %02X %02X %02X %02X %02X %02X %02X %02X\r\n"
                "  Status: %s\r\n\r\n",
                i, (i == 0) ? "BRT onboard" : "RMT external",
                online ? "Yes" : "No",
                tv,
                g.presence ? "Yes" : "No",
                crc,
                g.bytes[0], g.bytes[1], g.bytes[2], g.bytes[3], g.bytes[4],
                g.bytes[5], g.bytes[6], g.bytes[7], g.bytes[8],
                temp_reason_text(g.reason, true));
        } else {
            w = snprintf(buf + n, cap - (size_t)n,
                "通道 %u（%s）\r\n"
                "  在线：%s\r\n"
                "  温度：%s ℃\r\n"
                "  器件应答：%s    CRC：%s\r\n"
                "  原始 9 字节：%02X %02X %02X %02X %02X %02X %02X %02X %02X\r\n"
                "  状态：%s\r\n\r\n",
                i, (i == 0) ? "BRT 板载" : "RMT 外接",
                online ? "是" : "否",
                tv,
                g.presence ? "有" : "无",
                crc,
                g.bytes[0], g.bytes[1], g.bytes[2], g.bytes[3], g.bytes[4],
                g.bytes[5], g.bytes[6], g.bytes[7], g.bytes[8],
                temp_reason_text(g.reason, false));
        }
        if (w < 0 || (size_t)(n + w) >= cap) break;
        n += w;
    }
    return buf;
}

static const char *build_status_json(char *buf, size_t cap)
{
    char item[384];                     /* 一路最坏约 300 B（含 32 B 名称），留余量 */
    char escname[2 * PROFILE_NAME_LEN + 1];
    /* 先用这块缓冲转义设备名写进头，循环里再复用它转义通道名 —— 不另占栈。 */
    json_esc(escname, sizeof(escname), device_name());

    int n = snprintf(buf, cap,
        "{\"host\":\"%s\",\"ip\":\"%s\",\"sn\":\"%s\",\"model\":\"%s\",\"name\":\"%s\","
        "\"fans\":%u,\"led\":%u,\"ipnet3\":%u,\"msc\":%u,\"ui\":%u,"
        "\"seq\":%lu,\"sok\":%d,"
        "\"tb\":%d,\"tr\":%d,\"ch\":[",
        g_dev_hostname, g_dev_ip, g_dev_sn, DEVICE_MODEL, escname,
        (unsigned)g_prof_count,
        (unsigned)(g_led_on ? 1 : 0),         (unsigned)g_ip_net3,
        (unsigned)msc_ui_mode(),              (unsigned)g_ui_pref,
        (unsigned long)fan_profile_saved_seq(), fan_profile_save_result(),
        (int)sensor_temp_x10(0), (int)sensor_temp_x10(1));
    if (n < 0 || (size_t)n >= cap) { snprintf(buf, cap, "{}"); return buf; }

    /* 钳制通道数：g_prof_count 来自硬件上报，编译器证明不了它 <= 数组长度 */
    int nch = (g_prof_count > PROFILE_CH_MAX) ? PROFILE_CH_MAX : (int)g_prof_count;

    for (int i = 0; i < nch; i++) {
        profile_ch_t *c = &g_prof[i];
        uint8_t owner = PROFILE_OWNER_CURVE;
        profile_calc_duty_ex(i, &owner);      /* 只为取 owner；顺带刷新滞环缓存，与控制环同口径 */
        json_esc(escname, sizeof(escname), c->name);
        int w = snprintf(item, sizeof(item),
            "%s{\"i\":%d,\"rpm\":%u,\"t\":%d,\"duty\":%u,\"src\":%u,\"asrc\":%u,"
            "\"ctrl\":%u,\"own\":%u,\"row\":%u,\"al\":%u,\"tl\":%u,\"ls\":%u,"
            "\"fs\":%u,\"manual\":%u,\"kick\":%u,\"name\":\"%s\","
            "\"eg\":%lu,\"per\":%lu,"
            "\"ct\":[%u,%u,%u,%u,%u,%u,%u],\"cd\":[%u,%u,%u,%u,%u,%u,%u]}",
            (i == 0 ? "" : ","), i, (unsigned)c->rpm, (int)c->temp_c_x10,
            (unsigned)c->duty_out, (unsigned)c->temp_src, (unsigned)c->active_src,
            (unsigned)c->ctrl, (unsigned)owner, (unsigned)profile_row_state(i),
            (unsigned)c->alarm_on, (unsigned)c->tach_lost, (unsigned)c->lost_s,
            (unsigned)c->duty_failsafe, (unsigned)c->duty_manual,
            (unsigned)c->duty_start, escname,
            (unsigned long)fan_io_get_edges((uint8_t)i),
            (unsigned long)fan_io_get_period_us((uint8_t)i),
            c->curve_t[0], c->curve_t[1], c->curve_t[2], c->curve_t[3],
            c->curve_t[4], c->curve_t[5], c->curve_t[6],
            c->curve_d[0], c->curve_d[1], c->curve_d[2], c->curve_d[3],
            c->curve_d[4], c->curve_d[5], c->curve_d[6]);
        if (w < 0) break;
        if (w >= (int)sizeof(item)) w = (int)sizeof(item) - 1;   /* 不该发生 */
        if ((size_t)n + (size_t)w + 3u > cap) break;             /* 留 3 B 给 "]}'\0" */
        memcpy(buf + n, item, (size_t)w);
        n += w;
    }
    snprintf(buf + n, cap - (size_t)n, "]}");
    return buf;
}

static int json_int(const char *json, const char *key, int def)
{
    char pat[24];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return def;
    p = strchr(p, ':');
    if (!p) return def;
    p++;
    while (*p == ' ') p++;
    return (int)strtol(p, NULL, 10);
}

static int q_int(const char *req, const char *key, int def)
{
    const char *line_end = strstr(req, "\r\n");
    const char *p = strchr(req, '?');
    if (!p || (line_end && p > line_end)) return def;
    p = strstr(p, key);
    if (!p || (line_end && p > line_end)) return def;
    return (int)strtol(p + strlen(key), NULL, 10);
}

/* 查询串里是否出现某个 "key=value" 片段（只在请求行内查找） */
static bool q_has(const char *req, const char *key)
{
    const char *line_end = strstr(req, "\r\n");
    const char *p = strchr(req, '?');
    if (!p || (line_end && p > line_end)) return false;
    p = strstr(p, key);
    return p != NULL && (!line_end || p < line_end);
}

/* 返回 true = 找到该键；false = 未传（此时 out[] 全填 def） */
static bool json_int_array(const char *json, const char *key, int *out, int max, int def)
{
    for (int i = 0; i < max; i++) out[i] = def;
    char pat[24];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return false;
    p = strchr(p, '[');
    if (!p) return false;
    p++;
    for (int i = 0; i < max; i++) {
        while (*p == ' ' || *p == ',') p++;
        if (*p == ']' || *p == '\0') break;
        out[i] = (int)strtol(p, (char **)&p, 10);
    }
    return true;
}

static bool json_str(const char *json, const char *key, char *out, size_t cap)
{
    char pat[24];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return false;
    p = strchr(p, ':');
    if (!p) return false;
    p++;
    while (*p == ' ') p++;
    if (*p != '"') return false;
    p++;

    size_t n = 0;
    while (*p && *p != '"') {
        if (*p == '\\') {
            unsigned cp;
            p++;
            switch (*p) {
            case '"':  cp = '"';  p++; break;
            case '\\': cp = '\\'; p++; break;
            case '/':  cp = '/';  p++; break;
            case 'n':  cp = '\n'; p++; break;
            case 'r':  cp = '\r'; p++; break;
            case 't':  cp = '\t'; p++; break;
            case 'u': {
                /* \uXXXX：只处理 BMP（够用了；代理对当 '?' 丢了也不影响名字） */
                unsigned v = 0;
                p++;
                for (int k = 0; k < 4 && *p; k++, p++) {
                    char h = *p;
                    v <<= 4;
                    if (h >= '0' && h <= '9')      v |= (unsigned)(h - '0');
                    else if (h >= 'a' && h <= 'f') v |= (unsigned)(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') v |= (unsigned)(h - 'A' + 10);
                    else break;
                }
                cp = (v < 0xD800u || v > 0xDFFFu) ? v : '?';
                break;
            }
            default:   cp = (uint8_t)*p; p++; break;
            }

            /* 转义出来的码点才需要编码成 UTF-8（只有 \uXXXX 会 >= 0x80） */
            if (cp < 0x80u) {
                if (n + 1u >= cap) break;
                out[n++] = (char)cp;
            } else if (cp < 0x800u) {
                if (n + 2u >= cap) break;
                out[n++] = (char)(0xC0u | (cp >> 6));
                out[n++] = (char)(0x80u | (cp & 0x3Fu));
            } else {
                if (n + 3u >= cap) break;
                out[n++] = (char)(0xE0u | (cp >> 12));
                out[n++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
                out[n++] = (char)(0x80u | (cp & 0x3Fu));
            }
        } else {
            if (n + 1u >= cap) break;
            out[n++] = *p++;
        }
    }
    out[n] = '\0';
    return true;
}

static long content_length_of(const char *req)
{
    const char *p = req;
    while ((p = strstr(p, "ontent-Length:")) != NULL) {
        if (p > req && (p[-1] == 'C' || p[-1] == 'c')) {
            return strtol(p + 14, NULL, 10);
        }
        p += 14;
    }
    return 0;
}

static int hist_arr(char *buf, size_t cap, int pos, const char *key,
                    const uint32_t *v, uint16_t n, int kind)
{
    int w = snprintf(buf + pos, cap - (size_t)pos, "\"%s\":[", key);
    if (w < 0 || pos + w >= (int)cap) return pos;
    pos += w;

    for (uint16_t i = 0; i < n; i++) {
        int val;
        if (kind == 0)      val = (int)HIST_RPM(v[i]);
        else if (kind == 1) val = (int)HIST_DUTY(v[i]);
        else {
            uint16_t t = HIST_T10(v[i]);
            val = (t == HIST_T10_NONE) ? -999 : (int)t;
        }
        w = snprintf(buf + pos, cap - (size_t)pos, (i ? ",%d" : "%d"), val);
        if (w < 0 || pos + w >= (int)cap) return pos;
        pos += w;
    }

    w = snprintf(buf + pos, cap - (size_t)pos, "],");
    if (w < 0 || pos + w >= (int)cap) return pos;
    return pos + w;
}

static bool req_complete(const char *req)
{
    const char *h = strstr(req, "\r\n\r\n");
    if (!h) return false;                 /* 头还没收齐 */
    long cl = content_length_of(req);
    size_t have = strlen(h + 4);          /* body 已收到的字节数 */
    return (long)have >= cl;
}

/* 只在请求行的方法后比对路径，不扫查询串/请求体，避免内容里恰好出现 "/api/..." 被误路由 */
static bool req_path_is(const char *req, const char *path)
{
    const char *p = strchr(req, ' ');
    size_t n;

    if (!p) return false;
    p++;
    n = strlen(path);
    return strncmp(p, path, n) == 0 && (p[n] == ' ' || p[n] == '?' || p[n] == '\0');
}

static void handle_request(http_conn_t *c)
{
    char *body = strstr(c->req, "\r\n\r\n");
    if (!body) {
        http_send(c, "bad request", 11, 400, "text/plain");
        return;
    }
    body += 4;

    /* --- GET --- */
    if (strncmp(c->req, "GET ", 4) == 0) {
        if (req_path_is(c->req, "/t")) {
            int used = 0;
            for (int i = 0; i < WEB_MAX_CONN; i++)
                if (s_conns[i].pcb) used++;

            int n = snprintf(c->reply, sizeof(c->reply),
                             "ok up=%lu u=%d n=%lu x=%lu k=%lu f=%lu rc=%lu a=%lu w=%u hm=%04lX",
                             (unsigned long)(to_ms_since_boot(get_absolute_time()) / 1000u),
                             used,
                             (unsigned long)s_accepts,
                             (unsigned long)s_rejects,
                             (unsigned long)s_kills,
                             (unsigned long)s_fins,
                             (unsigned long)s_recycles,
                             (unsigned long)g_lwip_asserts,
                             (unsigned)g_boot_wdt ? 1u : 0u,
                             (unsigned long)profile_host_mask());
            if (n < 0) {
                memcpy(c->reply, "ok", 2);
                n = 2;
            }
            if (n > (int)sizeof(c->reply) - 1) n = (int)sizeof(c->reply) - 1;
            http_send(c, c->reply, (uint16_t)n, 200, "text/plain");
            return;
        }
        if (req_path_is(c->req, "/download")) {
            /* 插件 + Linux 驱动的 zip：U 盘隐藏后从这里取 */
            http_send_download(c, MSC_BUNDLE, MSC_BUNDLE_LEN,
                               "application/zip", MSC_BUNDLE_NAME);
        } else if (req_path_is(c->req, "/api/status")) {
            const char *j = build_status_json(c->json, sizeof(c->json));
            http_send(c, j, (uint16_t)strlen(j), 200, "application/json");
        } else if (req_path_is(c->req, "/api/tdiag")) {
            const char *t = build_tdiag_text(c->json, sizeof(c->json),
                                             q_has(c->req, "lang=en"));
            http_send(c, t, (uint16_t)strlen(t), 200, "text/plain");
        } else if (req_path_is(c->req, "/api/config")) {
            const char *txt = fan_profile_export_text(q_int(c->req, "p=", 0) != 0);
            http_send(c, txt, (uint16_t)strlen(txt), 200, "text/plain");
        } else if (req_path_is(c->req, "/api/presets")) {
            int n = snprintf(c->json, sizeof(c->json), "{\"p\":[");
            for (int i = 0; i < PRESET_COUNT; i++) {
                bool used = false;
                bool builtin = fan_profile_preset_is_builtin(i);
                char nm[PRESET_NAME_LEN];
                if (builtin) {
                    used = true;
                    snprintf(nm, sizeof(nm), "%s", fan_profile_preset_builtin_name(i));
                } else {
                    fan_profile_preset_info(i, &used, nm, sizeof(nm));
                }
                char esc[2 * PRESET_NAME_LEN + 1];
                json_esc(esc, sizeof(esc), nm);
                int w = snprintf(c->json + n, sizeof(c->json) - (size_t)n,
                                 "%s{\"i\":%d,\"u\":%u,\"b\":%u,\"n\":\"%s\"}",
                                 (i == 0 ? "" : ","), i, used ? 1u : 0u,
                                 builtin ? 1u : 0u, esc);
                if (w < 0 || n + w >= (int)sizeof(c->json)) break;
                n += w;
            }
            snprintf(c->json + n, sizeof(c->json) - (size_t)n, "]}");
            http_send(c, c->json, (uint16_t)strlen(c->json), 200, "application/json");
        } else if (req_path_is(c->req, "/api/history")) {
            int ch = 0;
            const char *q = strstr(c->req, "i=");
            if (q) ch = atoi(q + 2);
            if (ch < 0 || ch >= (int)g_prof_count) ch = 0;

            uint16_t pt_ms = HIST_SLOT_MS;
            uint16_t n = history_bucket((uint8_t)ch, s_hist_buf, HIST_BUCKET_MAX, &pt_ms);

            int len = snprintf(c->json, sizeof(c->json), "{\"ms\":%u,\"n\":%u,",
                               (unsigned)pt_ms, (unsigned)n);
            if (len < 0 || len >= (int)sizeof(c->json)) len = 0;
            len = hist_arr(c->json, sizeof(c->json), len, "r", s_hist_buf, n, 0);
            len = hist_arr(c->json, sizeof(c->json), len, "d", s_hist_buf, n, 1);
            len = hist_arr(c->json, sizeof(c->json), len, "t", s_hist_buf, n, 2);

            /* hist_arr 每段都以 ',' 收尾，最后一个换成 '}' 就收口 */
            if (len > 0 && c->json[len - 1] == ',') {
                c->json[len - 1] = '}';
            } else {
                if (len < (int)sizeof(c->json) - 1) c->json[len++] = '}';
                c->json[len] = '\0';
            }
            http_send(c, c->json, (uint16_t)strlen(c->json), 200, "application/json");
        } else if (req_path_is(c->req, "/")) {
            msc_auto_mark_web_opened();

            if (strstr(c->req, "gzip")) {
                http_send_ex(c, WEB_PAGE_GZ, (uint16_t)WEB_PAGE_GZ_LEN, 200,
                             "text/html", true);
            } else {
                http_send(c, WEB_PAGE, (uint32_t)(sizeof(WEB_PAGE) - 1), 200, "text/html");
            }
        } else {
            http_send(c, "not found", 9, 404, "text/plain");
        }
        return;
    }

    /* --- POST --- */
    if (strncmp(c->req, "POST ", 5) == 0) {
        if (req_path_is(c->req, "/api/config")) {
            bool changed = false;
            uint8_t pn = 0;
            bool ok = fan_profile_import_text(body, &changed, &pn);
            int len = snprintf(c->reply, sizeof(c->reply),
                               "{\"ok\":%s,\"changed\":%u,\"p\":%u}",
                               ok ? "true" : "false", changed ? 1u : 0u,
                               (unsigned)(ok ? pn : 0u));
            http_send(c, c->reply, (uint16_t)len, 200, "application/json");
            return;
        }

        if (req_path_is(c->req, "/api/save")) {
            int ch = json_int(body, "ch", -1);
            if (ch < 0 || ch >= g_prof_count) {
                http_send(c, "{\"ok\":false}", 12, 400, "application/json");
                return;
            }
            profile_ch_t *pc = &g_prof[ch];
            int t[PROFILE_CURVE_POINTS], d[PROFILE_CURVE_POINTS];

            if (json_int_array(body, "t", t, PROFILE_CURVE_POINTS, -1)) {
                for (int i = 0; i < PROFILE_CURVE_POINTS; i++)
                    if (t[i] >= 0)
                        pc->curve_t[i] = (uint8_t)clampi(t[i], PROFILE_CURVE_TMIN,
                                                         PROFILE_CURVE_TMAX);
            }
            if (json_int_array(body, "d", d, PROFILE_CURVE_POINTS, -1)) {
                for (int i = 0; i < PROFILE_CURVE_POINTS; i++)
                    if (d[i] >= 0) pc->curve_d[i] = (uint8_t)clampi(d[i], 0, 100);
            }

            int v;
            v = json_int(body, "ctrl", -1);
            if (v >= 0) pc->ctrl = (uint8_t)(v ? PROFILE_CTRL_MANUAL : PROFILE_CTRL_CURVE);
            v = json_int(body, "src", -1);
            if (v >= 0) pc->temp_src = (uint8_t)clampi(v, 0, 2);
            v = json_int(body, "manual", -1);
            if (v >= 0) pc->duty_manual = (uint8_t)clampi(v, 0, 100);
            v = json_int(body, "fs", -1);
            if (v >= 0) pc->duty_failsafe = (uint8_t)clampi(v, 0, 100);
            v = json_int(body, "alarm", -1);
            if (v >= 0) pc->alarm_on = (uint8_t)(v ? 1 : 0);
            v = json_int(body, "kick", -1);
            if (v >= 0) pc->duty_start = (uint8_t)clampi(v, 0, PROFILE_KICK_MAX);

            /* 名称：没带这个键就保持原样（老页面只提交曲线时不至于把名字清空） */
            char nm[PROFILE_NAME_LEN];
            if (json_str(body, "name", nm, sizeof(nm))) profile_set_name(ch, nm);

            profile_fix(pc);
            fan_profile_request_save();      /* 主循环落地，这里立即返回 */

            /* 带上"写入前"的 seq，页面靠它判断这次到底写进去没有 */
            int len = snprintf(c->reply, sizeof(c->reply),
                               "{\"ok\":true,\"queued\":1,\"seq\":%lu}",
                               (unsigned long)fan_profile_saved_seq());
            http_send(c, c->reply, (uint16_t)len, 200, "application/json");
            return;
        }

        if (req_path_is(c->req, "/api/control")) {
            int v = json_int(body, "v", 0);
            const char *msg = NULL;

            if (strstr(body, "\"cmd\":\"copy\"")) {
                /* src / mask / dst[]：把源通道配置复制到目标通道 */
                int src = json_int(body, "src", -1);
                int mask = json_int(body, "mask", PROFILE_COPY_CURVE | PROFILE_COPY_TSRC | PROFILE_COPY_ALARM);
                int tmp[PROFILE_CH_MAX];
                uint8_t dst[PROFILE_CH_MAX];
                int nd = 0;
                if (json_int_array(body, "dst", tmp, PROFILE_CH_MAX, -1)) {
                    for (int i = 0; i < PROFILE_CH_MAX; i++)
                        if (tmp[i] >= 0 && tmp[i] < g_prof_count) dst[nd++] = (uint8_t)tmp[i];
                }
                profile_copy_settings(src, (uint8_t)mask, dst, nd);
                fan_profile_request_save();    /* 复制也要落盘，否则掉电就没了 */
                msg = "copied";
            } else if (strstr(body, "\"cmd\":\"reset\"")) {
                fan_profile_factory_reset();   /* 参数异步落盘（少见操作） */
                msc_auto_factory_reset();
                webui_arm_reboot();            /* 描述符在枚举时定型，必须重启才生效 */
                msg = "reset, rebooting";
            } else if (strstr(body, "\"cmd\":\"led\"")) {
                profile_led_set(v != 0);
                fan_profile_request_save();    /* 开关也要活过重启 */
                msg = v ? "led on" : "led off";
            } else if (strstr(body, "\"cmd\":\"ui\"")) {
                if (v < 0 || v > 63) {
                    http_send(c, "{\"ok\":false}", 12, 400, "application/json");
                    return;
                }
                profile_ui_set((uint8_t)v);
                fan_profile_request_save();
                msg = "ui set";
            } else if (strstr(body, "\"cmd\":\"name\"")) {
                char nm[DEVICE_NAME_LEN];
                if (!json_str(body, "name", nm, sizeof(nm))) {
                    http_send(c, "{\"ok\":false}", 12, 400, "application/json");
                    return;
                }
                profile_set_device_name(nm);
                msc_disk_init();
                msg = "name set";
            } else if (strstr(body, "\"cmd\":\"msc\"")) {
                if (v < 0 || v >= MSC_MODE_MAX) {
                    http_send(c, "{\"ok\":false}", 12, 400, "application/json");
                    return;
                }
                profile_msc_set((uint8_t)v);
                if (v != MSC_MODE_OFF) msc_auto_force_show_next();
                fan_profile_request_save();
                webui_arm_reboot();
                msg = (v == MSC_MODE_OFF) ? "udisk off, rebooting"
                    : (v == MSC_MODE_ALWAYS) ? "udisk always, rebooting"
                    : "udisk once, rebooting";
            } else if (strstr(body, "\"cmd\":\"ip\"")) {
                if (v < 0 || v > 255 || !profile_set_ip_net3((uint8_t)v)) {
                    http_send(c, "{\"ok\":false}", 12, 400, "application/json");
                    return;
                }
                if (g_msc_mode != MSC_MODE_OFF) msc_auto_force_show_next();
                webui_arm_reboot();
                msg = "ip set, rebooting";
            } else if (strstr(body, "\"cmd\":\"bootsel\"")) {
                webui_arm_bootsel();
                msg = "bootsel";
            } else if (strstr(body, "\"cmd\":\"reboot\"")) {
                webui_arm_reboot();
                msg = "rebooting";
            } else if (strstr(body, "\"cmd\":\"preset_save\"")) {
                int idx = json_int(body, "v", -1);
                char nm[PRESET_NAME_LEN];
                if (!json_str(body, "name", nm, sizeof(nm))) nm[0] = '\0';
                bool ok = (idx >= 0 && idx < PRESET_COUNT) &&
                          !fan_profile_preset_is_builtin(idx) &&
                          fan_profile_preset_save(idx, nm);
                int len = snprintf(c->reply, sizeof(c->reply), "{\"ok\":%s}",
                                   ok ? "true" : "false");
                http_send(c, c->reply, (uint16_t)len, 200, "application/json");
                return;
            } else if (strstr(body, "\"cmd\":\"preset_load\"")) {
                /* 载入第 v 组预设。内置档位只换曲线，不涉及 IP/U盘，无需重启。 */
                int idx = json_int(body, "v", -1);
                bool changed = false;
                bool ok = fan_profile_preset_is_builtin(idx)
                              ? fan_profile_preset_builtin_load(idx)
                              : fan_profile_preset_load(idx, &changed);
                if (ok && changed) webui_arm_reboot();
                int len = snprintf(c->reply, sizeof(c->reply),
                                   "{\"ok\":%s,\"changed\":%u}",
                                   ok ? "true" : "false", changed ? 1u : 0u);
                http_send(c, c->reply, (uint16_t)len, 200, "application/json");
                return;
            } else if (strstr(body, "\"cmd\":\"preset_import\"")) {
                int src = json_int(body, "v", -1);
                int dst = json_int(body, "w", -1);
                bool ok = fan_profile_preset_import(src, dst);
                int len = snprintf(c->reply, sizeof(c->reply), "{\"ok\":%s}",
                                   ok ? "true" : "false");
                http_send(c, c->reply, (uint16_t)len, 200, "application/json");
                return;
            } else if (strstr(body, "\"cmd\":\"preset_del\"")) {
                /* 内置槽不响应删除 */
                int idx = json_int(body, "v", -1);
                if (idx >= 0 && idx < PRESET_COUNT &&
                    !fan_profile_preset_is_builtin(idx)) {
                    fan_profile_preset_erase(idx);
                }
                int len = snprintf(c->reply, sizeof(c->reply), "{\"ok\":true}");
                http_send(c, c->reply, (uint16_t)len, 200, "application/json");
                return;
            }

            if (!msg) {
                http_send(c, "{\"ok\":false}", 12, 400, "application/json");
                return;
            }
            int len = snprintf(c->reply, sizeof(c->reply), "{\"ok\":true,\"msg\":\"%s\"}", msg);
            http_send(c, c->reply, (uint16_t)len, 200, "application/json");
            return;
        }
        http_send(c, "not found", 9, 404, "text/plain");
        return;
    }

    http_send(c, "bad request", 11, 400, "text/plain");
}

static size_t req_consumed_len(const char *req)
{
    const char *h = strstr(req, "\r\n\r\n");
    if (!h) return 0;
    long cl = content_length_of(req);
    if (cl < 0) cl = 0;
    return (size_t)(h + 4 - req) + (size_t)cl;
}

static bool serve_pending(http_conn_t *c)
{
    if (c->resp || c->req_len == 0) return false;
    if (!req_complete(c->req)) return false;

    size_t used = req_consumed_len(c->req);
    handle_request(c);
    c->served = 1;              /* 之后不再按"从没发过请求"回收它 */

    if (used > 0 && used <= (size_t)c->req_len) {
        uint16_t rest = (uint16_t)((size_t)c->req_len - used);
        if (rest) memmove(c->req, c->req + used, rest);
        c->req_len = rest;
        c->req[rest] = '\0';
    }

    if (!c->resp) return false;
    return true;
}

static err_t http_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err)
{
    http_conn_t *c = conn_of(arg);
    if (!c || c->pcb != pcb) {          /* 陈旧回调：不是当前连接，丢弃 */
        if (p) pbuf_free(p);
        return ERR_OK;
    }
    if (err != ERR_OK) {
        if (p) pbuf_free(p);
        c->want_close = 1;
        return ERR_OK;
    }
    if (!p) {                            /* 对端 FIN：交给 poll 去关 */
        s_fins++;
        c->want_close = 1;
        return ERR_OK;
    }

    tcp_recved(pcb, p->tot_len);

    if ((uint32_t)c->req_len + (uint32_t)p->tot_len >= REQ_BUF_SIZE) {
        pbuf_free(p);
        static const char too_large[] = "request too large";
        http_send(c, too_large, (uint16_t)(sizeof(too_large) - 1), 400, "text/plain");
        c->want_close = 1;
        return ERR_OK;
    }

    pbuf_copy_partial(p, c->req + c->req_len, p->tot_len, 0);
    c->req_len = (uint16_t)(c->req_len + p->tot_len);
    c->req[c->req_len] = '\0';
    pbuf_free(p);
    c->last_active_ms = to_ms_since_boot(get_absolute_time());

    serve_pending(c);
    return ERR_OK;
}

static err_t http_sent(void *arg, struct tcp_pcb *pcb, uint16_t len)
{
    http_conn_t *c = conn_of(arg);
    if (!c || c->pcb != pcb) return ERR_OK;
    (void)len;
    c->last_active_ms = to_ms_since_boot(get_absolute_time());
    return ERR_OK;
}

static void http_err(void *arg, err_t err)
{
    (void)err;
    http_conn_t *c = conn_of(arg);
    if (c) conn_reset(c);
}

static err_t http_accept(void *arg, struct tcp_pcb *newpcb, err_t err)
{
    (void)arg;
    (void)err;

    http_conn_t *slot = NULL;

    /* 先找空槽 */
    for (int i = 0; i < WEB_MAX_CONN; i++) {
        if (!s_conns[i].pcb) { slot = &s_conns[i]; break; }
    }

    if (!slot) {
        s_rejects++;
        return ERR_MEM;
    }

    s_accepts++;

    conn_reset(slot);
    slot->pcb            = newpcb;
    slot->acc_ms         = to_ms_since_boot(get_absolute_time());
    slot->last_active_ms = slot->acc_ms;
    tcp_arg(newpcb, slot);
    tcp_recv(newpcb, http_recv);
    tcp_sent(newpcb, http_sent);
    tcp_err(newpcb, http_err);
    tcp_nagle_disable(newpcb);
    tcp_setprio(newpcb, TCP_PRIO_MIN);

    newpcb->cwnd     = 16 * TCP_MSS;
    newpcb->ssthresh = 16 * TCP_MSS;

    newpcb->rto = 2;
    return ERR_OK;
}

void webui_init(void)
{
    struct tcp_pcb *pcb = tcp_new();
    if (!pcb) return;                    /* 内存池满：本次上电没有网页，但设备照常工作 */
    if (tcp_bind(pcb, IP_ADDR_ANY, HTTP_PORT) != ERR_OK) {
        tcp_close(pcb);
        return;
    }
    struct tcp_pcb *listen = tcp_listen(pcb);
    if (!listen) return;
    tcp_accept(listen, http_accept);
}

static void ensure_free_slot(uint32_t now)
{
    int used = 0;
    http_conn_t *quiet  = NULL;      /* 从没服务过请求（preconnect） */
    http_conn_t *idle_v = NULL;
    uint32_t idle_ms = 0;

    for (int i = 0; i < WEB_MAX_CONN; i++) {
        http_conn_t *c = &s_conns[i];
        if (!c->pcb) continue;
        used++;
        if (c->resp || c->req_len != 0) continue;        /* 正在干活，别动 */

        if (!c->served) { if (!quiet) quiet = c; continue; }

        uint32_t idle = (uint32_t)(now - c->last_active_ms);
        if ((int32_t)idle >= 1000 && (int32_t)idle > (int32_t)idle_ms) {
            idle_v  = c;
            idle_ms = idle;
        }
    }

    /* 留一个空槽给下一个 SYN：used == MAX 才需要动手。 */
    if (used >= WEB_MAX_CONN) {
        http_conn_t *v = quiet ? quiet : idle_v;
        if (v) conn_kill(v);
    }
}

void webui_poll(void)
{
    uint32_t now = to_ms_since_boot(get_absolute_time());

    if (s_reboot_armed && (int32_t)(now - s_reboot_at) >= 0) {
        if (fan_profile_flash_busy() && (int32_t)(now - s_reboot_at) < 3000) {
            /* 等下一轮 */
        } else {
            if (s_bootsel) {
                reset_usb_boot(0, 0);    /* 直接进 ROM：设备变成 RP2350 磁盘，网页随之断开 */
                while (1) tight_loop_contents();
            }
            watchdog_hw->scratch[7] = BOARD_BOOT_MARK_REBOOT;
            watchdog_reboot(0, 0, 0);
            while (1) tight_loop_contents();
        }
    }

    ensure_free_slot(now);

    for (int i = 0; i < WEB_MAX_CONN; i++) {
        http_conn_t *c = &s_conns[i];
        if (!c->pcb) continue;

        if (!c->want_close && c->pcb->state == CLOSE_WAIT) {
            c->want_close = 1;
        }

        if (!c->resp && c->req_len > 0 &&
            (int32_t)(now - c->last_active_ms) > (int32_t)WEB_REQ_STALL_MS) {
            static const char tmo[] = "request timeout";
            http_send(c, tmo, (uint16_t)(sizeof(tmo) - 1), 400, "text/plain");
            c->want_close = 1;
        }

        if (!c->served && !c->resp && c->req_len == 0 &&
            (int32_t)(now - c->acc_ms) > (int32_t)WEB_ACCEPT_QUIET_MS) {
            conn_kill(c);
            continue;
        }

        if (c->resp && (!c->hdr_sent || c->queued < c->resp_len)) {
            http_step(c, now);
            if (!c->pcb) continue;
            tcp_output(c->pcb);
        } else if (c->resp && tcp_sndqueuelen(c->pcb) > 0) {
            tcp_output(c->pcb);
        }

        bool done = c->resp && c->hdr_sent && c->queued >= c->resp_len &&
                    tcp_sndqueuelen(c->pcb) == 0;

        if (!done && !c->close_after && c->resp && c->hdr_sent &&
            c->queued >= c->resp_len && c->last_progress_ms &&
            (int32_t)(now - c->last_progress_ms) > (int32_t)WEB_ACK_GRACE_MS) {
            done = true;
        }

        if (c->want_close) {
            if (!c->resp || done) {
                conn_finish(c);
                continue;
            }
            if (c->last_progress_ms &&
                (int32_t)(now - c->last_progress_ms) > (int32_t)WEB_WINDOW_STALL_MS) {
                conn_kill(c);   /* 对端真不读，放弃 */
            }
            continue;
        }

        if (done) {
            if (c->close_after) {
                conn_finish(c);
                continue;
            }
            conn_recycle(c);
            serve_pending(c);
            continue;
        }

        if (c->resp && !(c->hdr_sent && c->queued >= c->resp_len)) {
            int32_t idle = c->last_progress_ms
                         ? (int32_t)(now - c->last_progress_ms) : 0;
            if (idle > (int32_t)WEB_WRITE_STUCK_MS) {
                int space = tx_space(c);
                bool could_write = c->hdr_sent ? (space >= 1)
                                               : (space >= (int)c->hdr_len);
                if (could_write) {
                    conn_kill(c);       /* (a) 有空间却写不进 */
                    continue;
                }
                if (idle > (int32_t)WEB_WINDOW_STALL_MS) {
                    conn_kill(c);       /* (b) 窗口一直不开 */
                    continue;
                }
            }
        }

        /* ---- 6. 空闲超时：keep-alive 连接长期没人用 / 浏览器异常断开 ---- */
        if (c->last_active_ms &&
            (int32_t)(now - c->last_active_ms) > (int32_t)WEB_CONN_IDLE_MS) {
            conn_kill(c);
        }
    }
}
