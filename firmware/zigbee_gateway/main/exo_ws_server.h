/*
 * SPDX-FileCopyrightText: 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 *
 * Official ESP-IDF esp_http_server WebSocket (/vitals) & REST (/api/v1/...) server interface.
 */
#pragma once

#include <stddef.h>
#include "esp_err.h"

esp_err_t exo_ws_server_start(uint16_t port);
void exo_ws_server_stop(void);
void exo_ws_server_broadcast_text(const char *json_str, size_t len);
uint8_t exo_ws_server_client_count(void);
