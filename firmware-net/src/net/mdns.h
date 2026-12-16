/* SPDX-License-Identifier: MIT */
#ifndef TOUFU_MDNS_H
#define TOUFU_MDNS_H

#include <stdint.h>
#include <stdbool.h>
#include "lwip/err.h"
#include "lwip/ip_addr.h"

#ifdef __cplusplus
extern "C" {
#endif

err_t mdns_init(const char *host, const ip4_addr_t *addr);

/* IP 变了但没重启设备时同步过去，免得还在应答旧地址。 */
void mdns_set_addr(const ip4_addr_t *addr);

void mdns_poll(void);

#ifdef __cplusplus
}
#endif

#endif /* TOUFU_MDNS_H */
