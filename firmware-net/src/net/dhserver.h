/* SPDX-License-Identifier: MIT */


#ifndef DHSERVER_H
#define DHSERVER_H

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "lwip/err.h"
#include "lwip/udp.h"
#include "netif/etharp.h"

typedef struct dhcp_entry
{
	uint8_t    mac[6];
	ip4_addr_t addr;
	uint32_t   lease;
} dhcp_entry_t;

typedef struct dhcp_config
{
	ip4_addr_t    router;
	uint16_t      port;
	ip4_addr_t    dns;
	const char   *domain;
	int           num_entry;
	dhcp_entry_t *entries;
} dhcp_config_t;

#ifdef __cplusplus
extern "C" {
#endif
err_t dhserv_init(const dhcp_config_t *c);
void dhserv_free(void);

bool dhserv_last_mac(uint8_t out[6]);
bool dhserv_last_hostname(char out[32]);
#ifdef __cplusplus
}
#endif

#endif /* DHSERVER_H */
