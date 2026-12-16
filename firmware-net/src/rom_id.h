/* SPDX-License-Identifier: MIT */
#ifndef ROM_ID_H
#define ROM_ID_H

#include <stdint.h>

/* 必须在任何 usbd_get_serial() / usbnet_init() 之前调用一次。 */
void rom_id_init(void);

/* 返回 8 字节 ID；rom_id_init() 之前内容为未定义。 */
const uint8_t *rom_id_bytes(void);

#endif /* ROM_ID_H */
