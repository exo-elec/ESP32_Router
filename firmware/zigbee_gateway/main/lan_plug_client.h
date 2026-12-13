/*
 * SPDX-FileCopyrightText: 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 *
 * Non-blocking ESP32-S3 LAN Wi-Fi Smart Plug client & discovery worker:
 *   - OpenBeken / Tasmota HTTP (:80)
 *   - Shelly Gen2/3/4 Local RPC (:80)
 *   - eWeLink / Sonoff LAN & DIY Mode (:8081, plaintext + AES-128-CBC LAN v2)
 *   - Tuya Local LAN TCP (:6668, v3.3 55AA AES-ECB, v3.4 55AA HMAC-SHA256, v3.5 6699 AES-GCM)
 *   - UDP 6666/6667 + mDNS (_ewelink._tcp, _shelly._tcp) discovery
 *   - NVS persistence (CRC-32 sealed)
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "40_transport/lan_plug_proto.h"

esp_err_t lan_plug_client_start(void);
size_t    gw_lan_plugs_format_json(char *out, size_t cap);

uint8_t   gw_lan_plug_add(uint8_t proto,
                          const char *ip,
                          uint16_t port,
                          uint8_t endpoint,
                          uint8_t proto_ver,
                          const char *name,
                          const char *dev_id,
                          const char *local_key);

esp_err_t gw_lan_plug_delete(uint8_t slot_id);
esp_err_t gw_lan_plug_cmd(uint8_t slot_id, uint8_t action);
esp_err_t gw_lan_plug_scan(void);
void      gw_lan_plugs_get_masks(uint8_t *out_exist_mask, uint8_t *out_power_mask);
