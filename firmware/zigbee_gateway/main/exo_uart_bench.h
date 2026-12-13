/*
 * SPDX-FileCopyrightText: 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 *
 * Optional J4 UART0 (GPIO43 TX / GPIO44 RX) wired EFR32 HIL bench interface + USB2 CLI.
 */
#pragma once

#include "esp_err.h"

esp_err_t exo_uart_bench_start(void);
esp_err_t exo_uart_bench_send_ping(void);
esp_err_t exo_uart_bench_send_get_version(void);
