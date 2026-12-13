/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 00_common
 * File         : 00_common/dtc.c
 * Version      : 0.2.0
 *
 * Brief description:
 * Fault memory implementation on the 56-word slot table (mirrors C2000_RADAR 00_common/dtc.c).
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#include "00_common/dtc.h"
#include <stddef.h>
#include <string.h>

static const uint16_t g_dtc_codes[GW_DTC_MAX_SLOTS] = {
    GW_DTC_RCP_SPINEL_TIMEOUT, GW_DTC_RCP_UPDATE_FAIL,
    GW_DTC_ZB_FORMATION_FAIL,  GW_DTC_EFR32_LINK_STALE,
    GW_DTC_EFR32_ZCL_DECODE_ERR, GW_DTC_EFR32_IAS_UNENROLLED,
    GW_DTC_ETH_W5500_LINK_DOWN,  GW_DTC_WIFI_STA_DISCONNECT,
    GW_DTC_WS_SERVER_ERR,      GW_DTC_NVS_PERSIST_ERR,
    GW_DTC_WDT_OR_PANIC_RESET, GW_DTC_DIRTY_POWER_LOSS,
    GW_DTC_HIL_UART_CRC_ERR,   GW_DTC_BSP_PIN_INVALID
};

static const char *const g_dtc_names[GW_DTC_MAX_SLOTS] = {
    "RCP_SPINEL_TIMEOUT", "RCP_UPDATE_FAIL",
    "ZB_FORMATION_FAIL",  "EFR32_LINK_STALE",
    "EFR32_ZCL_DECODE_ERR", "EFR32_IAS_UNENROLLED",
    "ETH_W5500_LINK_DOWN",  "WIFI_STA_DISCONNECT",
    "WS_SERVER_ERR",      "NVS_PERSIST_ERR",
    "WDT_OR_PANIC_RESET", "DIRTY_POWER_LOSS",
    "HIL_UART_CRC_ERR",   "BSP_PIN_INVALID"
};

static uint16_t dtc_find_index(uint16_t code)
{
    uint16_t i = 0u;

    while ((i < GW_DTC_MAX_SLOTS) && (g_dtc_codes[i] != code)) {
        i++;
    }
    return i;
}

uint16_t gw_dtc_code_bit(uint16_t code)
{
    uint16_t i = dtc_find_index(code);

    return (i < GW_DTC_MAX_SLOTS) ? (uint16_t)(1u << i) : 0u;
}

const char *gw_dtc_code_name(uint16_t code)
{
    uint16_t i = dtc_find_index(code);

    return (i < GW_DTC_MAX_SLOTS) ? g_dtc_names[i] : "UNKNOWN";
}

uint8_t gw_dtc_raise(uint16_t d[GW_DTC_WORDS],
                     uint16_t code,
                     uint16_t detail,
                     uint16_t boot_mod,
                     uint8_t  critical)
{
    uint16_t i = dtc_find_index(code);
    uint16_t *s = NULL;
    uint16_t count = 0u;

    if ((d == NULL) || (i >= GW_DTC_MAX_SLOTS)) {
        return 0u;
    }
    s = &d[i * GW_DTC_SLOT_WORDS];
    if (s[0] == GW_DTC_NONE) {
        s[0] = code;
        s[1] = 0u;
        s[2] = (uint16_t)((boot_mod & 0x00FFu) << 8u);
        s[3] = (uint16_t)(detail & 0x00FFu);
    } else if (((s[1] & GW_DTC_FLAG_ACTIVE) != 0u) &&
               ((critical == 0u) || ((s[1] & GW_DTC_FLAG_CRITICAL) != 0u))) {
        return 0u;
    }

    count = (uint16_t)(s[1] & 0x00FFu);
    if (((s[1] & GW_DTC_FLAG_ACTIVE) == 0u) && (count < GW_DTC_COUNT_MAX)) {
        count++;
    }
    s[1] = (uint16_t)((s[1] & GW_DTC_FLAG_CRITICAL) | GW_DTC_FLAG_ACTIVE |
                      ((critical != 0u) ? GW_DTC_FLAG_CRITICAL : 0u) | count);
    s[2] = (uint16_t)((s[2] & 0xFF00u) | (boot_mod & 0x00FFu));
    return 1u;
}

uint8_t gw_dtc_clear_active(uint16_t d[GW_DTC_WORDS], uint16_t code)
{
    uint16_t i = dtc_find_index(code);

    if ((d == NULL) || (i >= GW_DTC_MAX_SLOTS) ||
        ((d[(i * GW_DTC_SLOT_WORDS) + 1u] & GW_DTC_FLAG_ACTIVE) == 0u)) {
        return 0u;
    }
    d[(i * GW_DTC_SLOT_WORDS) + 1u] &= (uint16_t)~GW_DTC_FLAG_ACTIVE;
    return 1u;
}

uint8_t gw_dtc_deactivate_all(uint16_t d[GW_DTC_WORDS])
{
    uint16_t i = 0u;
    uint8_t changed = 0u;

    for (i = 0u; i < GW_DTC_MAX_SLOTS; i++) {
        if (gw_dtc_clear_active(d, g_dtc_codes[i]) != 0u) {
            changed = 1u;
        }
    }
    return changed;
}

void gw_dtc_clear_all(uint16_t d[GW_DTC_WORDS])
{
    if (d != NULL) {
        (void)memset(d, 0, GW_DTC_WORDS * sizeof(d[0]));
    }
}

void gw_dtc_get_status(const uint16_t d[GW_DTC_WORDS], gw_dtc_status_t *out)
{
    uint16_t i = 0u;

    if (out == NULL) {
        return;
    }
    (void)memset(out, 0, sizeof(*out));
    if (d == NULL) {
        return;
    }
    for (i = 0u; i < GW_DTC_MAX_SLOTS; i++) {
        const uint16_t *s = &d[i * GW_DTC_SLOT_WORDS];

        if (s[0] == GW_DTC_NONE) {
            continue;
        }
        out->stored_count++;
        out->latched_mask |= (uint16_t)(1u << i);
        out->total_events = (uint16_t)(out->total_events + (s[1] & 0x00FFu));
        if ((s[1] & GW_DTC_FLAG_ACTIVE) != 0u) {
            out->active_count++;
            out->active_mask |= (uint16_t)(1u << i);
        }
        if ((s[1] & GW_DTC_FLAG_CRITICAL) != 0u) {
            out->critical_count++;
        }
    }
    out->confirmed_count = out->stored_count;
    out->mil_on = ((out->active_count > 0u) || (out->critical_count > 0u)) ? 1u : 0u;
}

uint8_t gw_dtc_get_slot(const uint16_t d[GW_DTC_WORDS], uint16_t idx, gw_dtc_slot_t *out)
{
    const uint16_t *s = NULL;

    if ((d == NULL) || (out == NULL) || (idx >= GW_DTC_MAX_SLOTS)) {
        return 0u;
    }
    s = &d[idx * GW_DTC_SLOT_WORDS];
    if (s[0] == GW_DTC_NONE) {
        return 0u;
    }
    out->code = s[0];
    out->count = (uint16_t)(s[1] & 0x00FFu);
    out->flags = (uint16_t)(s[1] & (GW_DTC_FLAG_ACTIVE | GW_DTC_FLAG_CRITICAL));
    out->first_boot = (uint16_t)(s[2] >> 8u);
    out->boot_mod = (uint16_t)(s[2] & 0x00FFu);
    out->detail = (uint16_t)(s[3] & 0x00FFu);
    return 1u;
}
