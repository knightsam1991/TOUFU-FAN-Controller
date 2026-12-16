/* SPDX-License-Identifier: MIT */
#ifndef _MSC_AUTO_H_
#define _MSC_AUTO_H_

#include <stdint.h>
#include <stdbool.h>

#include "fan_profile.h"     /* g_msc_mode / msc_mode_t */

/* 本次开机是否暴露 MSC 接口，usb_descriptors.c 在枚举时读 */
extern bool g_msc_expose;

uint8_t msc_ui_mode(void);

/* 上电初始化：读 Flash 记录，算出 g_msc_expose 初值 */
void msc_auto_init(void);

void msc_auto_on_dhcp_client(const uint8_t mac[6], const char *host);

/* 网页被打开时调用（webui.c 的 GET /） */
void msc_auto_mark_web_opened(void);

/* 强制下次开机显示一次（改 IP / 网页手动打开 U 盘开关时调用） */
void msc_auto_force_show_next(void);

/* 恢复出厂：清空电脑身份与所有标志，打回"从没看过"的初始态 */
void msc_auto_factory_reset(void);

/* 主循环：异步落盘 + 换电脑后的延迟重启 */
void msc_auto_poll(void);

#endif /* _MSC_AUTO_H_ */
