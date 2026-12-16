/* SPDX-License-Identifier: MIT */
#include <tusb.h>
#include "usb_descriptors.h"
#include "usbnet.h"
#include "rom_id.h"
#include "fan_profile.h"     /* g_msc_mode：枚举时决定要不要暴露 MSC 接口 */
#include "msc_auto.h"        /* g_msc_expose：按电脑自动显隐的结果 */

#define DESC_STR_MAX 40

#define USBD_VID 0x1209
#define USBD_PID 0x7E57

/* NCM 描述符宏长度 = 8(IAD)+9+5+5+13+6+7+9+9+7+7 = 85 */
#define USBD_DESC_BASE_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN + TUD_CDC_NCM_DESC_LEN)
#define USBD_DESC_LEN      (USBD_DESC_BASE_LEN + TUD_MSC_DESC_LEN)
#define USBD_MAX_POWER_MA 500

#define USBD_ITF_CDC_0 0
#define USBD_ITF_NCM   2
#define USBD_ITF_MSC   4
#define USBD_ITF_MAX   5

/* CDC ACM 端点 */
#define USBD_CDC_0_EP_CMD 0x81
#define USBD_CDC_0_EP_OUT 0x01
#define USBD_CDC_0_EP_IN  0x82
#define USBD_CDC_CMD_MAX_SIZE 8
#define USBD_CDC_IN_OUT_MAX_SIZE 64

/* NCM 端点（编号与 CDC 完全错开；NCM 数据端点必须独立编号） */
#define USBD_NET_EP_CMD 0x83
#define USBD_NET_EP_OUT 0x04
#define USBD_NET_EP_IN  0x84

/* MSC 端点（编号 5，与 CDC/NCM 全错开；全速 bulk 64 字节） */
#define USBD_MSC_EP_OUT 0x05
#define USBD_MSC_EP_IN  0x85
#define USBD_MSC_EP_SIZE 64

#define USBD_STR_0 0x00
#define USBD_STR_MANUF 0x01
#define USBD_STR_PRODUCT 0x02
#define USBD_STR_SERIAL 0x03
#define USBD_STR_CDC 0x04
#define USBD_STR_NCM 0x05
#define USBD_STR_MAC 0x06
#define USBD_STR_MSC 0x07
#define USBD_STR_SERIAL_LEN 17

static const tusb_desc_device_t usbd_desc_device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0201,               /* NCM 需要 USB 2.1（BOS descriptor） */
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USBD_VID,
    .idProduct = USBD_PID,
    .bcdDevice = 0x0200,
    .iManufacturer = USBD_STR_MANUF,
    .iProduct = USBD_STR_PRODUCT,
    .iSerialNumber = USBD_STR_SERIAL,
    .bNumConfigurations = 1,
};

/* 两套配置描述符：MSC 开 / 关。接口数不同所以长度不同，不能靠运行时改字节。 */
static const uint8_t usbd_desc_cfg_nomsc[USBD_DESC_BASE_LEN] = {
    TUD_CONFIG_DESCRIPTOR(1, 4, USBD_STR_0, USBD_DESC_BASE_LEN,
        TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, USBD_MAX_POWER_MA),
    /* CDC ACM: control IF0 + data IF1（IAD 由宏自动生成） */
    TUD_CDC_DESCRIPTOR(USBD_ITF_CDC_0, USBD_STR_CDC, USBD_CDC_0_EP_CMD,
        USBD_CDC_CMD_MAX_SIZE, USBD_CDC_0_EP_OUT, USBD_CDC_0_EP_IN,
        USBD_CDC_IN_OUT_MAX_SIZE),
    /* CDC-NCM: control IF2 + data IF3（alt 0/1），带 MAC 字符串 */
    TUD_CDC_NCM_DESCRIPTOR(USBD_ITF_NCM, USBD_STR_NCM, USBD_STR_MAC,
        USBD_NET_EP_CMD, 64, USBD_NET_EP_OUT, USBD_NET_EP_IN,
        CFG_TUD_NET_ENDPOINT_SIZE, CFG_TUD_NET_MTU),
};

static const uint8_t usbd_desc_cfg_msc[USBD_DESC_LEN] = {
    TUD_CONFIG_DESCRIPTOR(1, USBD_ITF_MAX, USBD_STR_0, USBD_DESC_LEN,
        TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, USBD_MAX_POWER_MA),
    TUD_CDC_DESCRIPTOR(USBD_ITF_CDC_0, USBD_STR_CDC, USBD_CDC_0_EP_CMD,
        USBD_CDC_CMD_MAX_SIZE, USBD_CDC_0_EP_OUT, USBD_CDC_0_EP_IN,
        USBD_CDC_IN_OUT_MAX_SIZE),
    TUD_CDC_NCM_DESCRIPTOR(USBD_ITF_NCM, USBD_STR_NCM, USBD_STR_MAC,
        USBD_NET_EP_CMD, 64, USBD_NET_EP_OUT, USBD_NET_EP_IN,
        CFG_TUD_NET_ENDPOINT_SIZE, CFG_TUD_NET_MTU),
    /* MSC: 单接口 IF4，bulk IN/OUT（只读盘由回调拒绝写） */
    TUD_MSC_DESCRIPTOR(USBD_ITF_MSC, USBD_STR_MSC,
        USBD_MSC_EP_OUT, USBD_MSC_EP_IN, USBD_MSC_EP_SIZE),
};

#define BOS_TOTAL_LEN      (TUD_BOS_DESC_LEN + TUD_BOS_MICROSOFT_OS_DESC_LEN)
#define MS_OS_20_DESC_LEN  0xB2

static const uint8_t usbd_desc_bos[] = {
    TUD_BOS_DESCRIPTOR(BOS_TOTAL_LEN, 1),
    TUD_BOS_MS_OS_20_DESCRIPTOR(MS_OS_20_DESC_LEN, 1),
};

static const uint8_t usbd_desc_ms_os_20[] = {
    /* Set header: length, type, windows version, total length (10 B) */
    U16_TO_U8S_LE(0x000A), U16_TO_U8S_LE(MS_OS_20_SET_HEADER_DESCRIPTOR),
        U32_TO_U8S_LE(0x06030000), U16_TO_U8S_LE(MS_OS_20_DESC_LEN),
    /* Configuration subset header (8 B) */
    U16_TO_U8S_LE(0x0008), U16_TO_U8S_LE(MS_OS_20_SUBSET_HEADER_CONFIGURATION),
        0, 0, U16_TO_U8S_LE(MS_OS_20_DESC_LEN - 0x0A),
    /* Function subset header: first interface = NCM (8 B) */
    U16_TO_U8S_LE(0x0008), U16_TO_U8S_LE(MS_OS_20_SUBSET_HEADER_FUNCTION),
        USBD_ITF_NCM, 0, U16_TO_U8S_LE(MS_OS_20_DESC_LEN - 0x0A - 0x08),
    /* Compatible ID (20 B): 8-byte "WINNCM" + 8-byte sub-ID */
    U16_TO_U8S_LE(0x0014), U16_TO_U8S_LE(MS_OS_20_FEATURE_COMPATBLE_ID),
        'W', 'I', 'N', 'N', 'C', 'M', 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    /* Registry property: DeviceInterfaceGUIDs (132 B) */
    U16_TO_U8S_LE(MS_OS_20_DESC_LEN - 0x0A - 0x08 - 0x08 - 0x14),
        U16_TO_U8S_LE(MS_OS_20_FEATURE_REG_PROPERTY),
    U16_TO_U8S_LE(0x0007), U16_TO_U8S_LE(0x002A),
        'D', 0x00, 'e', 0x00, 'v', 0x00, 'i', 0x00, 'c', 0x00, 'e', 0x00,
        'I', 0x00, 'n', 0x00, 't', 0x00, 'e', 0x00, 'r', 0x00, 'f', 0x00,
        'a', 0x00, 'c', 0x00, 'e', 0x00, 'G', 0x00, 'U', 0x00, 'I', 0x00,
        'D', 0x00, 's', 0x00, 0x00, 0x00,
    U16_TO_U8S_LE(0x0050),
        '{', 0x00, '1', 0x00, '2', 0x00, '3', 0x00, '4', 0x00, '5', 0x00,
        '6', 0x00, '7', 0x00, '8', 0x00, '-', 0x00,
        '0', 0x00, 'D', 0x00, '0', 0x00, '8', 0x00, '-', 0x00,
        '4', 0x00, '3', 0x00, 'F', 0x00, 'D', 0x00, '-', 0x00,
        '8', 0x00, 'B', 0x00, '3', 0x00, 'E', 0x00, '-', 0x00,
        '1', 0x00, '2', 0x00, '7', 0x00, 'C', 0x00, 'A', 0x00,
        '8', 0x00, 'A', 0x00, 'F', 0x00, 'F', 0x00, 'F', 0x00, '9', 0x00,
        'D', 0x00, '}', 0x00, 0x00, 0x00, 0x00, 0x00,
};

TU_VERIFY_STATIC(sizeof(usbd_desc_ms_os_20) == MS_OS_20_DESC_LEN, "MS OS 2.0 descriptor size mismatch");

static char usbd_serial[USBD_STR_SERIAL_LEN] = "000000000000";

static const char *const usbd_desc_str[] = {
    [USBD_STR_MANUF]   = "TouFu DIY",
    [USBD_STR_PRODUCT] = "TouFuFanController",
    [USBD_STR_SERIAL]  = usbd_serial,
    [USBD_STR_CDC]     = "Board CDC",
    [USBD_STR_NCM]     = "FanController NCM",
    [USBD_STR_MSC]     = "Control Page",
};

const uint8_t *tud_descriptor_device_cb(void)
{
    return (const uint8_t *)&usbd_desc_device;
}

const uint8_t *tud_descriptor_configuration_cb(uint8_t index)
{
    (void)index;
    return (g_msc_mode != MSC_MODE_OFF && g_msc_expose)
               ? usbd_desc_cfg_msc : usbd_desc_cfg_nomsc;
}

const uint8_t *tud_descriptor_bos_cb(void)
{
    return usbd_desc_bos;
}

/* MS OS 2.0 compatible ID 请求（vendor control transfer, wIndex=7） */
bool tud_vendor_control_xfer_cb(uint8_t rhport, uint8_t stage, tusb_control_request_t const *request)
{
    if (stage != CONTROL_STAGE_SETUP) return true;
    if (request->bmRequestType_bit.type == TUSB_REQ_TYPE_VENDOR &&
        request->bRequest == 1 && request->wIndex == 7) {
        uint16_t total_len;
        memcpy(&total_len, usbd_desc_ms_os_20 + 8, 2);
        return tud_control_xfer(rhport, request, (void *)(uintptr_t)usbd_desc_ms_os_20, total_len);
    }
    return false;
}

const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
    static uint16_t desc_str[DESC_STR_MAX];
    uint8_t len;
    (void)langid;

    if (index == USBD_STR_0) {
        desc_str[1] = 0x0409;
        len = 1;
    } else if (index == USBD_STR_MAC) {
        /* MAC 地址：12 个 hex 字符，直接来自 usbnet 的全局数组 */
        static const char HEX[] = "0123456789ABCDEF";
        for (len = 0; len < 6; len++) {
            desc_str[1 + len * 2]     = HEX[(tud_network_mac_address[len] >> 4) & 0xF];
            desc_str[1 + len * 2 + 1] = HEX[tud_network_mac_address[len] & 0xF];
        }
        len = 12;
    } else {
        const char *str;
        if (index >= sizeof(usbd_desc_str) / sizeof(usbd_desc_str[0]))
            return NULL;
        str = usbd_desc_str[index];
        if (str == NULL) return NULL;
        for (len = 0; len < DESC_STR_MAX - 1 && str[len]; ++len)
            desc_str[1 + len] = str[len];
    }

    desc_str[0] = (TUSB_DESC_STRING << 8) | (2 * len + 2);
    return desc_str;
}

void usbd_serial_init(void)
{
    rom_id_init();
    const uint8_t *id = rom_id_bytes();
    snprintf(usbd_serial, USBD_STR_SERIAL_LEN, "%02X%02X%02X%02X%02X%02X%02X%02X",
        id[0], id[1], id[2], id[3], id[4], id[5], id[6], id[7]);
    usbnet_init(id);   /* 用同一个 ID 派生网络身份 */
}

const char *usbd_get_serial(void)
{
    return usbd_serial;
}
