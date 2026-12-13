/*
 * SPDX-FileCopyrightText: 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 *
 * Power-loss-safe A/B ping-pong NVS backend for 00_common/persist_store.{h,c}
 * (mirrors C2000_RADAR flash_persist Group 10/11 persistence over ESP-IDF NVS).
 */
#pragma once

#include "esp_err.h"
#include "00_common/persist_store.h"

esp_err_t exo_persist_nvs_boot(gw_persist_state_t *st);
esp_err_t exo_persist_nvs_save_id(gw_persist_state_t *st);
esp_err_t exo_persist_nvs_save_life(gw_persist_state_t *st);
esp_err_t exo_persist_nvs_save_diag(gw_persist_state_t *st);
esp_err_t exo_persist_nvs_save_cfg(gw_persist_state_t *st);
esp_err_t exo_persist_nvs_save_all(gw_persist_state_t *st);
