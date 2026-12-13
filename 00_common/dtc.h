/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 00_common
 * File         : 00_common/dtc.h
 * Version      : 0.2.0
 *
 * Brief description:
 * Persistent Diagnostic Trouble Codes (DTC) modeled directly on C2000_RADAR 00_common/dtc.h
 * (SAE J1939-inspired active / previously-active fault memory with fixed per-code slots,
 * occurrence counter saturated at 126, critical MIL latching, and first-occurrence freeze frame).
 *
 * Strict C89, zero heap, SDK-free.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#ifndef EXO_S3H2_DTC_H
#define EXO_S3H2_DTC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Fixed-slot table layout (identical word layout to C2000_RADAR):
 *   Slot words: [0] code, [1] flags | count, [2] (first_boot << 8) | last_boot, [3] detail byte. */
#define GW_DTC_MAX_SLOTS              14u
#define GW_DTC_SLOT_WORDS             4u
#define GW_DTC_WORDS                  (GW_DTC_MAX_SLOTS * GW_DTC_SLOT_WORDS)
#define GW_DTC_COUNT_MAX              126u

/* Per-slot flags (stored in word [1] upper byte). */
#define GW_DTC_FLAG_ACTIVE            0x0100u
#define GW_DTC_FLAG_CRITICAL          0x0200u

/* Standardized 16-bit ESP32_Router DTC codes (0x1100..0x1600 namespace -- disjoint from C2000 0x0100..0x0700). */
#define GW_DTC_NONE                   0x0000u
#define GW_DTC_RCP_SPINEL_TIMEOUT     0x1101u /* ESP32-H2 Spinel UART link stall / reset */
#define GW_DTC_RCP_UPDATE_FAIL        0x1102u /* ESP32-H2 AUTO_UPDATE_RCP flash or version error */
#define GW_DTC_ZB_FORMATION_FAIL      0x1201u /* Zigbee 3.0 coordinator formation failed */
#define GW_DTC_EFR32_LINK_STALE       0x1202u /* EFR32_Zigbee > 65 s fail-closed link timeout */
#define GW_DTC_EFR32_ZCL_DECODE_ERR   0x1203u /* Malformed ZCL attribute report / non-finite float */
#define GW_DTC_EFR32_IAS_UNENROLLED   0x1204u /* EFR32 EP5 IAS Zone alert or enrollment fault */
#define GW_DTC_ETH_W5500_LINK_DOWN    0x1301u /* W5500 Sub-Ethernet PHY / SPI link down */
#define GW_DTC_WIFI_STA_DISCONNECT    0x1302u /* Wi-Fi STA disconnected / AP auth failure */
#define GW_DTC_WS_SERVER_ERR          0x1303u /* WebSocket / HTTP port 8765 bind or TX drop */
#define GW_DTC_NVS_PERSIST_ERR        0x1401u /* NVS A/B CRC recovery or flash write failure */
#define GW_DTC_WDT_OR_PANIC_RESET     0x1402u /* Watchdog, panic, or brownout abnormal reset */
#define GW_DTC_DIRTY_POWER_LOSS       0x1403u /* Previous boot lacked clean shutdown marker */
#define GW_DTC_HIL_UART_CRC_ERR       0x1501u /* J4 EFR32 HIL UART0 frame / CRC error */
#define GW_DTC_BSP_PIN_INVALID        0x1601u /* BSP V1.2 pinout / strapping validation fault */

typedef struct {
    uint16_t mil_on;          /* 1 while any fault is active or any critical fault is latched */
    uint16_t active_mask;     /* bitmask of currently active faults */
    uint16_t latched_mask;    /* bitmask of all recorded faults since last dtc-clear */
    uint16_t total_events;    /* sum of occurrence counts across all slots */
    uint16_t stored_count;    /* number of populated slots */
    uint16_t active_count;    /* number of currently active slots */
    uint16_t confirmed_count; /* equals stored_count */
    uint16_t critical_count;  /* number of stored critical slots */
} gw_dtc_status_t;

typedef struct {
    uint16_t code;       /* GW_DTC_* code */
    uint16_t count;      /* 1..GW_DTC_COUNT_MAX */
    uint16_t flags;      /* GW_DTC_FLAG_* */
    uint16_t boot_mod;   /* boot_count & 0xFF at most recent activation */
    uint16_t first_boot; /* boot_count & 0xFF at first activation since clear */
    uint16_t detail;     /* freeze-frame detail byte at first occurrence */
} gw_dtc_slot_t;

/* Single-bit mask of a defined code, or 0 for GW_DTC_NONE / unknown code. */
uint16_t gw_dtc_code_bit(uint16_t code);

/* Short symbolic name for CLI/JSON diagnostics ("UNKNOWN" if unrecognized). */
const char *gw_dtc_code_name(uint16_t code);

/* Mark fault active. Returns 1 if the table changed, 0 otherwise. */
uint8_t gw_dtc_raise(uint16_t d[GW_DTC_WORDS],
                     uint16_t code,
                     uint16_t detail,
                     uint16_t boot_mod,
                     uint8_t  critical);

/* Clear ACTIVE bit (fault becomes previously-active / latched). Returns 1 if changed. */
uint8_t gw_dtc_clear_active(uint16_t d[GW_DTC_WORDS], uint16_t code);

/* Boot transition: clear ACTIVE bit on every slot while retaining latched history. Returns 1 if changed. */
uint8_t gw_dtc_deactivate_all(uint16_t d[GW_DTC_WORDS]);

/* Wipe all stored DTC slots (explicit dtc-clear command). */
void gw_dtc_clear_all(uint16_t d[GW_DTC_WORDS]);

/* Compute aggregate status (MIL, active/latched masks, counts). */
void gw_dtc_get_status(const uint16_t d[GW_DTC_WORDS], gw_dtc_status_t *out);

/* Read slot idx (0..GW_DTC_MAX_SLOTS-1). Returns 1 if populated, 0 if unused. */
uint8_t gw_dtc_get_slot(const uint16_t d[GW_DTC_WORDS], uint16_t idx, gw_dtc_slot_t *out);

#ifdef __cplusplus
}
#endif

#endif /* EXO_S3H2_DTC_H */
