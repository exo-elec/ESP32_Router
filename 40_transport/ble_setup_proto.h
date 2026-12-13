/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 40_transport
 * File         : 40_transport/ble_setup_proto.h
 * Version      : 0.6.0
 *
 * Brief description:
 * Strict-C89, zero-heap, SDK-free BLE Direct Setup GATT protocol for ESP32-S3 Gateway
 * (mirrors EFR32_Zigbee direct BLE onboarding so the mobile app pairs and provisions
 * the gateway over Bluetooth 5.0 LE before Wi-Fi/Ethernet/AWS IoT are configured).
 *
 * GATT Service UUID (128-bit):  e5000001-5333-4832-a5a5-487562536574
 *   - INFO   (Read):            e5000002-5333-4832-a5a5-487562536574
 *   - CMD    (Write):           e5000003-5333-4832-a5a5-487562536574
 *   - STATUS (Read + Notify):   e5000004-5333-4832-a5a5-487562536574
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#ifndef BLE_SETUP_PROTO_H
#define BLE_SETUP_PROTO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BLE_SETUP_OP_NONE            0u
#define BLE_SETUP_OP_WIFI            1u /* wifi|<ssid>|<password> */
#define BLE_SETUP_OP_AWS             2u /* aws|<endpoint>|<port>|<0|1> */
#define BLE_SETUP_OP_PERMIT_JOIN     3u /* permit-join|<seconds> */
#define BLE_SETUP_OP_LAN_SCAN        4u /* lan-scan */
#define BLE_SETUP_OP_STATUS          5u /* status */
#define BLE_SETUP_OP_LAN_PLUG_ADD    6u /* lan-plug-add|<proto>|<ip>|<port>|<ep>|<ver>|<name>|<dev_id>|<key> */

typedef struct {
    uint8_t  op;
    uint16_t port;
    uint8_t  flag;      /* enabled / seconds / ep */
    uint8_t  ver;       /* Tuya ver 33/34/35 */
    uint8_t  proto;     /* LAN_PLUG_PROTO_* */
    char     arg1[96];  /* ssid / endpoint / ip */
    char     arg2[64];  /* password / name */
    char     arg3[32];  /* dev_id */
    char     arg4[36];  /* local_key */
} ble_setup_cmd_t;

/* Format advertised BLE local name "Hub-GW-F490" from 6-byte factory MAC. */
size_t ble_setup_format_adv_name(const uint8_t mac6[6], char *out_buf, size_t out_cap);

/* Parse one UTF-8 BLE write command into ble_setup_cmd_t. Returns 0 on valid cmd, -1 on error. */
int ble_setup_parse_cmd(const char *raw, size_t raw_len, ble_setup_cmd_t *out_cmd);

/* Format BLE INFO / STATUS JSON snapshot (zero secrets!). */
size_t ble_setup_format_info_json(const char *device_id,
                                  const char *adv_name,
                                  const char *mdns_host,
                                  const char *fw_ver,
                                  const char *lan_ip,
                                  uint16_t    ws_port,
                                  uint8_t     eth_up,
                                  uint8_t     wifi_up,
                                  uint8_t     aws_connected,
                                  uint8_t     ble_advertising,
                                  uint8_t     ble_connected,
                                  uint16_t    zb_pan,
                                  uint8_t     zb_ch,
                                  char       *out_buf,
                                  size_t      out_cap);

#ifdef __cplusplus
}
#endif

#endif /* BLE_SETUP_PROTO_H */
