/* SPDX-License-Identifier: MIT */
#ifndef _TUSB_CONFIG_H_
#define _TUSB_CONFIG_H_

#include <tusb_option.h>

#define CFG_TUSB_RHPORT0_MODE OPT_MODE_DEVICE

/* ---- CDC 虚拟串口：保留给 FanControl 插件（0x00–0x09 协议不变） ---- */
#define CFG_TUD_CDC 1
#define CFG_TUD_CDC_RX_BUFSIZE 256
#define CFG_TUD_CDC_TX_BUFSIZE 256

#define CFG_TUD_ECM_RNDIS 0
#define CFG_TUD_NCM       1
#define CFG_TUD_NET_MTU   1514

/* NCM Transfer Block 大小，必须 >> MTU。取 2*MTU+100，够放 2 个满帧。 */
#define CFG_TUD_NCM_IN_NTB_MAX_SIZE  (2 * CFG_TUD_NET_MTU + 100)
#define CFG_TUD_NCM_OUT_NTB_MAX_SIZE (2 * CFG_TUD_NET_MTU + 100)

#define CFG_TUD_NCM_OUT_NTB_N 4
#define CFG_TUD_NCM_IN_NTB_N  4

/* 调试日志关掉，避免占用 UART 带宽 */
#define CFG_TUD_NCM_LOG_LEVEL 0

#define CFG_TUD_MSC             1
#define CFG_TUD_MSC_EP_BUFSIZE  512

/* CFG_TUD_NET_ENDPOINT_SIZE 由 net_device.h 自动定义（全速=64），勿重复定义。 */

#endif
