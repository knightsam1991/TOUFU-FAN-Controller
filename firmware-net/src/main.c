/* SPDX-License-Identifier: MIT */
#include "pico/stdlib.h"
#include "pico/bootrom.h"
#include "hardware/watchdog.h"
#include <tusb.h>
#include "usb_descriptors.h"
#include "usbnet.h"
#include "fan_io.h"
#include "fan_profile.h"
#include "history.h"
#include "webui.h"
#include "msc_disk.h"
#include "msc_auto.h"
#include "host_comm.h"
#include "board.h"      /* 引脚与功能开关统一由 board.h 定义 */

#if BOARD_HAS_TEMP_SENSORS
#include "ds18b20.h"
#endif

void tud_cdc_rx_cb(uint8_t itf)
{
    (void)itf;
    static uint8_t buf[128];
    while (tud_cdc_n_available(0)) {
        uint32_t n = tud_cdc_n_read(0, buf, sizeof(buf));
        if (n) host_comm_receive_data(buf, n);
    }
}

void tud_cdc_line_coding_cb(uint8_t itf, cdc_line_coding_t const *p_line_coding)
{
    (void)itf;
    if (p_line_coding->bit_rate == 1200) reset_usb_boot(0, 0);
}

static void led_init(void)
{
    gpio_init(BOARD_LED_GPIO);
    gpio_set_dir(BOARD_LED_GPIO, GPIO_OUT);
    gpio_put(BOARD_LED_GPIO, 1);
}

/* 上次复位是不是看门狗干的（开机时判定一次，给心跳灯和 /t 用） */
bool g_boot_wdt;

static void led_heartbeat_tick(void)
{
    /* step: 0=亮60ms 1=灭140ms 2=亮60ms 3=灭1400ms */
    static const uint16_t hb_ms[4]  = { 60, 140, 60, 1400 };
    static const bool     hb_lvl[4] = { true, false, true, false };
    static uint8_t  step   = 0;
    static uint32_t t_last = 0;      /* 0 = 首次调用时对齐到当前时刻 */

    uint32_t now = to_ms_since_boot(get_absolute_time());

    if (!g_led_on) {
        gpio_put(BOARD_LED_GPIO, 0);
        step   = 0;
        t_last = 0;
        return;
    }

    if (g_boot_wdt && now < 3000u) {
        gpio_put(BOARD_LED_GPIO, (now / 80u) & 1u);
        t_last = now;                /* 快闪结束后让心跳重新对齐 */
        return;
    }

    if (t_last == 0u) t_last = now;

    if ((int32_t)(now - t_last) < (int32_t)hb_ms[step]) return;

    t_last = now;
    step   = (uint8_t)((step + 1u) & 3u);
    gpio_put(BOARD_LED_GPIO, hb_lvl[step]);
}

int main(void)
{
    bool wdt_caused = watchdog_caused_reboot();
    bool web_cmd    = (watchdog_hw->scratch[7] == BOARD_BOOT_MARK_REBOOT);
    watchdog_hw->scratch[7] = 0;
    g_boot_wdt = wdt_caused && !web_cmd;
    watchdog_enable(8000, true);

    led_init();              /* 常亮，先给一个"活着"的确定状态 */

    fan_io_init();           /* 10 路 25 kHz PWM + TACH 边沿中断，上电按错峰软启动抬到默认占空比 */
#if BOARD_HAS_TEMP_SENSORS
    ds18b20_init();          /* 双 1-Wire：GPIO6 GX1832D / GPIO7 DS18B20 */
#endif
    host_comm_init();

    usbd_serial_init();      /* 内部派生 SN + 网络身份（IP/MAC/域名），须在 tusb_init 前 */
    fan_profile_init();      /* 从 flash 载入曲线配置 */
    msc_auto_init();         /* 按"哪台电脑看过网页"算出本次要不要暴露 MSC */
    msc_disk_init();         /* 构造 MSC 只读盘映像（须在 fan_profile_init 之后） */
    tusb_init();

    webui_init();            /* 启动 HTTP server */

    while (1) {
        host_comm_tick();    /* 内含 tud_task()：驱动 CDC 串口 + NCM 网卡两端点 */
        usbnet_poll();       /* 处理网卡收帧 + lwIP 超时 */
        webui_poll();        /* HTTP 响应续发 */
        msc_auto_poll();     /* U 盘自动显隐：异步落盘 + 换电脑后延迟重启 */
        fan_profile_tick();  /* 100ms 控制环：按曲线算占空比并下发 */
        history_tick();      /* 每通道转速历史：100ms 累计，2s 压一个点 */
        fan_profile_poll();  /* 网页点了保存 → 在这里真正写 Flash（不在 TCP 回调里擦） */
#if BOARD_HAS_TEMP_SENSORS
        ds18b20_tick();
#endif
        fan_io_tick();       /* 内部自带 10ms 软启动 / 50ms 转速刷新节拍，随便高频调用 */
        led_heartbeat_tick();
        watchdog_update();   /* 喂狗：能走到这一行就说明主循环没卡死 */

        tight_loop_contents();
    }
    return 0;
}
