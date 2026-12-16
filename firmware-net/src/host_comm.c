/* SPDX-License-Identifier: MIT */
#include "host_comm.h"
#include "fan_io.h"
#include "fan_profile.h"     /* 串口下发 PWM 时通知控制环让位 */
#include "board.h"
#if BOARD_HAS_TEMP_SENSORS
#include "ds18b20.h"
#endif
#include "usb_descriptors.h"
#include "usbnet.h"          /* HOST:/IP:（网页登录地址）*/
#include "pico/bootrom.h"
#include "pico/stdlib.h"
#include <tusb.h>
#include <string.h>

/* 行缓冲：从接收队列里拼出一行（不含行尾）再解析 */
static uint8_t  s_rx[COMM_RX_BUFFER_LEN];
static uint32_t s_rx_len = 0;
static bool     s_rx_overflow = false;

/* 接收队列：tud_cdc_rx_cb 在 tud_task() 里调用，一个 USB 包可能带多行命令。
 * 全部先入队，再由 host_comm_tick 逐行处理，避免同一包里后续字节被丢掉。 */
#define COMM_RX_QUEUE_LEN 512u
static uint8_t  s_rxq[COMM_RX_QUEUE_LEN];
static uint16_t s_rxq_head = 0;      /* 写入位置（tud 回调） */
static uint16_t s_rxq_tail = 0;      /* 读取位置（主循环） */

static uint8_t  s_tx[COMM_TX_BUFFER_LEN];
static uint32_t s_tx_len = 0;

static const char HEXC[] = "0123456789ABCDEF";

/* ---- response framing ---- */
static void tx_reset(uint8_t cmd)
{
    s_tx[0] = COMM_RESPONSE_CHARACTER;
    s_tx_len = 1;
    s_tx[s_tx_len++] = HEXC[(cmd >> 4) & 0xF];
    s_tx[s_tx_len++] = HEXC[cmd & 0xF];
    s_tx[s_tx_len++] = '|';
}

static void tx_hex_byte(uint8_t b)
{
    if (s_tx_len + 2u > COMM_TX_BUFFER_LEN - 2u) return;   /* 留 2 字节给 tx_send 的 \r\n */
    s_tx[s_tx_len++] = HEXC[(b >> 4) & 0xF];
    s_tx[s_tx_len++] = HEXC[b & 0xF];
}

static void tx_str(const char *s)
{
    while (*s && s_tx_len < COMM_TX_BUFFER_LEN - 4) s_tx[s_tx_len++] = *s++;
}

static void tx_chr(char c)
{
    if (s_tx_len < COMM_TX_BUFFER_LEN - 4) s_tx[s_tx_len++] = c;
}

static void tx_send(void)
{
    s_tx[s_tx_len++] = '\r';
    s_tx[s_tx_len++] = '\n';

    if (tud_mounted()) {
        /* CDC FIFO 可能满：tud_cdc_n_write 会只写一部分，循环写+冲+让栈跑一下，
         * 最多约 10 ms；写不完也只能丢弃（调用方不在中断上下文，可安全调 tud_task）。 */
        uint32_t off = 0;
        for (uint32_t tries = 0; off < s_tx_len && tries < 100u; tries++) {
            uint32_t w = tud_cdc_n_write(0, &s_tx[off], (uint32_t)(s_tx_len - off));
            off += w;
            tud_cdc_n_write_flush(0);
            if (off < s_tx_len) tud_task();
        }
    }
    s_tx_len = 0;
}

/* ---- command dispatch ---- */
static void process_request(uint8_t cmd, const uint8_t *pData, uint32_t nLen)
{
    tx_reset(cmd);

    switch (cmd) {
        case CMD_FAN_ALL_GET_RPM: {
            uint16_t rpms[NUM_TOTAL_FAN] = { 0 };
            fan_io_get_all_rpm(rpms, NUM_TOTAL_FAN);
            for (uint8_t i = 0; i < NUM_TOTAL_FAN; i++) {
                tx_hex_byte(i);
                tx_chr(':');
                tx_hex_byte((rpms[i] >> 8) & 0xFF);
                tx_hex_byte(rpms[i] & 0xFF);
                tx_chr(';');
            }
            break;
        }
        case CMD_FAN_GET_RPM: {
            if (nLen < 1u) { tx_str("ERR"); break; }
            uint8_t idx = pData[0];
            uint16_t rpm = fan_io_get_rpm(idx);
            tx_hex_byte(idx);
            tx_chr(':');
            tx_hex_byte((rpm >> 8) & 0xFF);
            tx_hex_byte(rpm & 0xFF);
            break;
        }
        case CMD_FAN_SET_PWM: {
            if (nLen < 2u) { tx_str("ERR"); break; }
            uint8_t idx = pData[0];
            /* 协议负载就是百分比 0..100，fan_io 内部也统一用百分比，直接下发 */
            uint8_t pct = (pData[1] > 100u) ? 100u : pData[1];
            fan_io_set_pwm(idx, pct);
            /* 置位 host_on：这一路的输出以串口为准，本地设定全让位 */
            profile_host_set(idx, pct);
            tx_hex_byte(idx);
            tx_chr(':');
            tx_hex_byte(pct);
            break;
        }
        case CMD_FAN_SET_ALL_PWM: {
            if (nLen < 1u) { tx_str("ERR"); break; }
            uint8_t pct = (pData[0] > 100u) ? 100u : pData[0];
            fan_io_set_all_pwm(pct);
            profile_host_set_all(pct);
            tx_hex_byte(pct);
            break;
        }
        case CMD_FAN_SET_RPM: {
            if (nLen < 3u) { tx_str("ERR"); break; }
            uint8_t idx = pData[0];
            uint16_t rpm = ((uint16_t)pData[1] << 8) | pData[2];
            fan_io_set_rpm(idx, rpm);
            /* SET_RPM 是开环换算，记录一个近似占空比供 Web 显示 */
            profile_host_set(idx, (uint8_t)((uint32_t)rpm * 100u / FAN_IO_RPM_MAX));
            tx_hex_byte(idx);
            tx_chr(':');
            tx_hex_byte(pData[1]);
            tx_hex_byte(pData[2]);
            break;
        }
        case CMD_HW_INFO:
            tx_str("HW_REV:03");
            tx_str("MCU:RP2354");
            tx_str("USB:NATIVE");
            tx_str("FAN_CHANNELS_TOTAL:");
            tx_hex_byte(fan_io_get_fan_count());
            tx_str("CONTROL_CHANNELS:");
            tx_hex_byte(fan_io_get_fan_count());   /* 当前每路风扇配一个控制器 */
#if BOARD_HAS_TEMP_SENSORS
            tx_str("TEMP_CHANNELS:");
            tx_hex_byte((uint8_t)BOARD_TEMP_COUNT);
#else
            tx_str("TEMP_CHANNELS:00");
#endif
            tx_str("HOST:");
            tx_str(usbnet_hostname());
            tx_str("IP:");
            tx_str(usbnet_ip_str());
            break;
        case CMD_FW_INFO:
            tx_str("FW_REV:01");
            tx_str("PROTOCOL_VERSION:03");
            break;
        case CMD_JUMP_TO_BOOTLOADER:
            tx_send();
            reset_usb_boot(0, 0);
            return;
        case CMD_GET_SN:
            tx_str(usbd_get_serial());
            break;
        case CMD_GET_TEMP: {
#if BOARD_HAS_TEMP_SENSORS
            for (uint8_t i = 0; i < NUM_TEMP_SENSORS; i++) {
                bool    online = ds18b20_is_valid(i);
                int16_t t      = ds18b20_get_temp(i);
                if (!online) t = DS18B20_INVALID;
                tx_hex_byte(i);
                tx_chr(':');
                tx_chr(online ? '1' : '0');
                tx_chr(':');
                tx_hex_byte((t >> 8) & 0xFF);
                tx_hex_byte(t & 0xFF);
                tx_chr(';');
            }
#else
            for (uint8_t i = 0; i < 2; i++) {
                tx_hex_byte(i);
                tx_chr(':');
                tx_chr('0');
                tx_chr(':');
                tx_hex_byte(0x80);
                tx_hex_byte(0x00);
                tx_chr(';');
            }
#endif
            break;
        }
        case CMD_HOST_MASK: {
            uint16_t mask = 0;
            if (nLen >= 2)
                mask = (uint16_t)pData[0] | (uint16_t)((uint16_t)pData[1] << 8);
            else if (nLen >= 1)
                mask = pData[0];
            profile_host_claim_mask(mask);
            uint16_t eff = profile_host_mask();
            tx_hex_byte((uint8_t)((eff >> 8) & 0xFF));
            tx_hex_byte((uint8_t)(eff & 0xFF));
            break;
        }
        case CMD_STATE_GET: {
            /* 回读：生效接管位图（高字节在前）+ 每路实际输出占空比。
             * 上位机用它回填缓存，避免重启 / 休眠 / 保活超时后显示与硬件不一致。 */
            uint16_t mask = profile_host_mask();
            uint8_t  n = fan_io_get_fan_count();
            if (n > PROFILE_CH_MAX) n = PROFILE_CH_MAX;
            tx_hex_byte((uint8_t)((mask >> 8) & 0xFF));
            tx_hex_byte((uint8_t)(mask & 0xFF));
            tx_chr(';');
            for (uint8_t i = 0; i < n; i++) {
                tx_hex_byte(i);
                tx_chr(':');
                tx_hex_byte(g_prof[i].duty_out);
                tx_chr(';');
            }
            break;
        }
        case CMD_TEMP_DIAG: {
#if BOARD_HAS_TEMP_SENSORS
            for (uint8_t i = 0; i < NUM_TEMP_SENSORS; i++) {
                temp_diag_t g;
                ds18b20_get_diag(i, &g);
                uint32_t rise = (g.rise_us > 0xFFFFu) ? 0xFFFFu : g.rise_us;
                tx_hex_byte(i);
                tx_chr(':');
                tx_chr(g.presence ? '1' : '0');
                tx_chr(':');
                tx_hex_byte((rise >> 8) & 0xFF);
                tx_hex_byte(rise & 0xFF);
                tx_chr(':');
                for (int j = 0; j < 9; j++) tx_hex_byte(g.bytes[j]);
                tx_chr(':');
                tx_chr(g.crc_ok ? '1' : '0');
                tx_chr(':');
                tx_chr((char)('0' + (g.reason > 9 ? 9 : g.reason)));
                tx_chr(';');
            }
#else
            tx_str("DISABLED");
#endif
            break;
        }
        default:
            tx_str("ERR");
            break;
    }
    tx_send();
}

/* ---- RX / framing ---- */
void host_comm_init(void)
{
    s_rx_len = 0;
    s_rx_overflow = false;
    s_rxq_head = 0;
    s_rxq_tail = 0;
}

void host_comm_receive_data(const uint8_t *pData, uint32_t nDataLen)
{
    for (uint32_t i = 0; i < nDataLen; i++) {
        uint16_t next = (uint16_t)((s_rxq_head + 1u) % COMM_RX_QUEUE_LEN);
        if (next == s_rxq_tail) return;     /* 队列满：丢弃剩余（请求-应答协议正常不会满） */
        s_rxq[s_rxq_head] = pData[i];
        s_rxq_head = next;
    }
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

/* 解析一行（s_rx[0..s_rx_len) 不含行尾）：非法 hex / 奇数字节整帧丢弃，不执行任何命令 */
static void host_comm_process_line(void)
{
    uint32_t start = (s_rx[0] == COMM_START_CHARACTER) ? 1u : 0u;
    uint32_t n = s_rx_len - start;

    if (n < 2u || (n & 1u)) return;

    uint8_t pkg[64];
    uint32_t pkg_len = 0;
    for (uint32_t i = start; i < s_rx_len && pkg_len < sizeof(pkg); i += 2u) {
        int hi = hex_val((char)s_rx[i]);
        int lo = hex_val((char)s_rx[i + 1u]);
        if (hi < 0 || lo < 0) return;
        pkg[pkg_len++] = (uint8_t)((hi << 4) | lo);
    }

    if (pkg_len >= 1u) {
        profile_host_ping();
        process_request(pkg[0], &pkg[1], pkg_len - 1u);
    }
}

void host_comm_tick(void)
{
    tud_task();

    uint32_t lines = 0;
    while (s_rxq_tail != s_rxq_head) {
        uint8_t c = s_rxq[s_rxq_tail];
        s_rxq_tail = (uint16_t)((s_rxq_tail + 1u) % COMM_RX_QUEUE_LEN);

        if (c == COMM_END_CHARACTER || c == COMM_ALT_END_CHARACTER) {
            if (!s_rx_overflow && s_rx_len > 0u) {
                host_comm_process_line();
                lines++;
            }
            s_rx_len = 0;
            s_rx_overflow = false;
            if (lines >= 8u) {
                /* 单拍最多解析 8 行，其余留到下一拍，避免连续命令饿死 USB/控制环 */
                break;
            }
            continue;
        }
        if (s_rx_overflow) continue;
        if (s_rx_len < COMM_RX_BUFFER_LEN) {
            s_rx[s_rx_len++] = c;
        } else {
            s_rx_overflow = true;           /* 超长行：整行作废，等行尾复位 */
        }
    }
}
