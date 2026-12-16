/* SPDX-License-Identifier: MIT */
#ifndef _USBNET_H_
#define _USBNET_H_

#include <stdint.h>
#include <stdbool.h>

void usbnet_init(const uint8_t uid[8]);

void usbnet_set_ip(uint8_t net3);

void usbnet_poll(void);

/* 供 USB 描述符读取 MAC（字符串描述符用） */
extern uint8_t tud_network_mac_address[6];

/* 供 DNS 解析回调 / Web UI 显示 / 插件 0x05 上报 */
const char *usbnet_hostname(void);   /* "TFC-XXXX" */
const char *usbnet_ip_str(void);     /* "192.168.X.1" */

#endif /* _USBNET_H_ */
