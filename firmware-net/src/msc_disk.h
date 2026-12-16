/* SPDX-License-Identifier: MIT */
#ifndef _MSC_DISK_H_
#define _MSC_DISK_H_

/* 构造磁盘映像。必须在 usbnet_init() 之后调用（要用 hostname / IP）。 */
void msc_disk_init(void);

#endif /* _MSC_DISK_H_ */
