/*
 * SPDX-FileCopyrightText: 2024-2026 Espressif Systems (Shanghai) CO LTD
 * SPDX-License-Identifier: LicenseRef-Included
 *
 * Verbatim baseline from espressif/esp-zigbee-sdk v2.1.1 (1c634c9)
 * examples/zigbee_gateway/main/zigbee_rcp.h
 */
#pragma once

#include "esp_err.h"
#include "esp_rcp_update.h"

esp_err_t esp_zigbee_rcp_init(esp_rcp_update_config_t *config);

void esp_zigbee_rcp_deinit(void);

esp_err_t esp_zigbee_rcp_update(void);
