/*
 * SPDX-FileCopyrightText: 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 *
 * Board LED & Button Controller for ESP Thread BR / Zigbee GW V1.2:
 *   - S3_GPIO6 (R18 0R -> H2_GPIO12 -> D10 Green LED on H2_GPIO22): Zigbee / EFR32 / Permit-Join
 *   - S3_GPIO5 (R19 0R -> H2_GPIO4  -> D11 Blue LED  on H2_GPIO25): LAN W5500 / Wi-Fi / DTC MIL
 *   - S3_GPIO0 (SW4 BOOT2 button): short press = Permit Join 180 s, long press (>=2.5 s) = Clear DTCs
 */
#pragma once

#include <stdint.h>
#include "esp_err.h"

typedef enum {
    EXO_LED_MODE_AUTO  = 0,
    EXO_LED_MODE_ON    = 1,
    EXO_LED_MODE_OFF   = 2,
    EXO_LED_MODE_BLINK = 3,
} exo_led_mode_t;

esp_err_t exo_board_io_start(void);
void exo_board_io_set_mode(exo_led_mode_t mode);
exo_led_mode_t exo_board_io_get_mode(void);
const char *exo_board_io_mode_name(exo_led_mode_t mode);
void exo_board_io_notify_permit_join(uint8_t seconds);
void exo_board_io_pulse_activity(void);
