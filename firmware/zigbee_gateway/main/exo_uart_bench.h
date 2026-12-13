/*
 * SPDX-FileCopyrightText: 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 *
 * Optional J4 UART0 (GPIO43 TX / GPIO44 RX) wired EFR32 HIL bench interface +
 * USB2 dual-mode transport (human ASCII exo-gw> CLI + auto-detect host_frame v1 Streams 1..5).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "00_common/sync_proto.h"

esp_err_t exo_uart_bench_start(void);
esp_err_t exo_uart_bench_send_ping(void);
esp_err_t exo_uart_bench_send_get_version(void);

void exo_usb_link_set_rcp_version(const char *ver);
void exo_usb_link_publish_sync_vitals(const uint8_t frame[EFR32_SYNC_FRAME_BYTES]);
void exo_usb_link_publish_telemetry_1hz(void);
bool exo_usb_link_is_framed(void);
