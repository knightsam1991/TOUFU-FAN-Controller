/* SPDX-License-Identifier: MIT */
#ifndef _USB_DESCRIPTORS_H_
#define _USB_DESCRIPTORS_H_

// 初始化 USB 序列号（使用芯片唯一 UID）
void usbd_serial_init(void);
const char* usbd_get_serial(void);

#endif
