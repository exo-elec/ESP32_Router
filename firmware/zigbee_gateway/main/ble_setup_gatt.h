/*
 * SPDX-FileCopyrightText: 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 *
 * ESP32-S3 Direct BLE Setup GATT Service (NimBLE peripheral-only, zero Zigbee contention).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

esp_err_t ble_setup_gatt_start(void);
esp_err_t gw_ble_setup_set_advertising(bool enable);
void      gw_ble_setup_notify_status(void);
size_t    gw_ble_setup_format_json(char *out, size_t cap);
