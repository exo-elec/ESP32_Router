/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 00_common
 * File         : 00_common/persist_store.h
 * Version      : 0.2.0
 *
 * Brief description:
 * Versioned, CRC-32/IEEE + 0x5A5A/0xA5A5 commit-sentinel A/B persistent record engine modeled
 * directly on C2000_RADAR 00_common/flash_persist.h:
 *   - Identity   ("GI", v1): board ID, hardware rev, auto-detected Flash/PSRAM MB, serial/asset.
 *   - Lifecycle  ("GL", v1): boot count, dirty power-loss detection, FW upgrade counter, UTC clock.
 *   - Diagnostics("GD", v1): 14-slot SAE J1939-style DTC fault memory persisted across reboots.
 *   - Config     ("GC", v1): non-secret operational settings (channel, WS port, net mode, mDNS).
 *
 * Pure C89, zero heap, SDK-free -- target NVS A/B persistence lives in firmware/zigbee_gateway.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#ifndef EXO_S3H2_PERSIST_STORE_H
#define EXO_S3H2_PERSIST_STORE_H

#include <stddef.h>
#include <stdint.h>

#include "00_common/debug_monitor.h"
#include "00_common/dtc.h"
#include "00_common/fw_version.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Record magic codes and atomic commit sentinels (matching C2000_RADAR 0x5A5A / 0xA5A5). */
#define GW_PERSIST_MAGIC_IDENTITY     0x4749u /* "GI" */
#define GW_PERSIST_MAGIC_LIFE         0x474Cu /* "GL" */
#define GW_PERSIST_MAGIC_DIAG         0x4744u /* "GD" */
#define GW_PERSIST_MAGIC_CFG          0x4743u /* "GC" */
#define GW_PERSIST_COMMIT_MAGIC       0x5A5Au
#define GW_PERSIST_COMMIT_INV         0xA5A5u

#define GW_PERSIST_STR_LEN            16u

/* Portable reset reason codes (mapped from esp_reset_reason_t on target). */
#define GW_RESET_REASON_UNKNOWN       0u
#define GW_RESET_REASON_POWERON       1u
#define GW_RESET_REASON_EXT           2u
#define GW_RESET_REASON_SW            3u
#define GW_RESET_REASON_PANIC         4u
#define GW_RESET_REASON_INT_WDT       5u
#define GW_RESET_REASON_TASK_WDT      6u
#define GW_RESET_REASON_WDT           7u
#define GW_RESET_REASON_DEEPSLEEP     8u
#define GW_RESET_REASON_BROWNOUT      9u
#define GW_RESET_REASON_USB           10u
#define GW_RESET_REASON_JTAG          11u

/* Persistent network preference modes (credentials never stored in Git). */
#define GW_NET_MODE_AUTO              0u /* W5500 Ethernet primary, runtime Wi-Fi STA available */
#define GW_NET_MODE_ETH_ONLY          1u
#define GW_NET_MODE_WIFI_ONLY         2u

/* A/B slot selector result. */
#define GW_PERSIST_SLOT_NONE          0u
#define GW_PERSIST_SLOT_A             1u
#define GW_PERSIST_SLOT_B             2u

typedef struct {
    uint16_t magic;
    uint16_t schema_ver;
    uint32_t seq;
    uint16_t board_id;
    uint8_t  hw_rev_major;
    uint8_t  hw_rev_minor;
    uint8_t  flash_mb;
    uint8_t  psram_mb;
    uint8_t  chip_rev_major;
    uint8_t  chip_rev_minor;
    uint32_t provisioned_utc;
    char     serial[GW_PERSIST_STR_LEN];
    char     asset[GW_PERSIST_STR_LEN];
    uint32_t crc32;
    uint16_t commit_magic;
    uint16_t commit_inv;
} gw_persist_identity_t;

typedef struct {
    uint16_t magic;
    uint16_t schema_ver;
    uint32_t seq;
    uint32_t boot_count;
    uint32_t total_uptime_s;
    uint32_t total_zcl_rx;
    uint32_t total_ws_tx;
    uint32_t last_utc_s;
    uint32_t last_build_stamp;
    uint16_t last_fw_packed;
    uint16_t fw_upgrade_count;
    uint8_t  last_reset_reason;
    uint8_t  clean_shutdown;
    uint8_t  utc_synced;
    uint8_t  reserved;
    uint32_t crc32;
    uint16_t commit_magic;
    uint16_t commit_inv;
} gw_persist_life_t;

typedef struct {
    uint16_t magic;
    uint16_t schema_ver;
    uint32_t seq;
    uint16_t dtc_words[GW_DTC_WORDS];
    uint32_t crc32;
    uint16_t commit_magic;
    uint16_t commit_inv;
} gw_persist_diag_t;

typedef struct {
    uint16_t magic;
    uint16_t schema_ver;
    uint32_t seq;
    uint16_t ws_port;
    uint16_t auto_permit_join_s;
    uint8_t  preferred_channel;
    uint8_t  net_mode;
    uint8_t  hil_uart_enabled;
    uint8_t  reserved;
    char     mdns_host[GW_PERSIST_STR_LEN];
    uint32_t crc32;
    uint16_t commit_magic;
    uint16_t commit_inv;
} gw_persist_cfg_t;

/* Aggregate RAM mirror of all four versioned persistent records. */
typedef struct {
    gw_persist_identity_t id;
    gw_persist_life_t     life;
    gw_persist_diag_t     diag;
    gw_persist_cfg_t      cfg;
    uint8_t               id_next_slot;
    uint8_t               life_next_slot;
    uint8_t               diag_next_slot;
    uint8_t               cfg_next_slot;
} gw_persist_state_t;

/* IEEE 802.3 CRC-32 helper (polynomial 0xEDB88320). */
uint32_t gw_persist_crc32(const uint8_t *data, size_t len);

/* Human-readable reset reason name. */
const char *gw_reset_reason_name(uint8_t reason);

/* Initialize defaults for each record (valid magic/ver/sentinels/CRC). */
void gw_persist_identity_defaults(gw_persist_identity_t *rec);
void gw_persist_life_defaults(gw_persist_life_t *rec);
void gw_persist_diag_defaults(gw_persist_diag_t *rec);
void gw_persist_cfg_defaults(gw_persist_cfg_t *rec);
void gw_persist_state_init(gw_persist_state_t *st);

/* Seal a record before writing (increments seq, stamps magic/ver/sentinels/CRC). */
void gw_persist_seal_identity(gw_persist_identity_t *rec);
void gw_persist_seal_life(gw_persist_life_t *rec);
void gw_persist_seal_diag(gw_persist_diag_t *rec);
void gw_persist_seal_cfg(gw_persist_cfg_t *rec);

/* Validate individual sealed records. Return 1 if intact, 0 if corrupted/mismatched. */
uint8_t gw_persist_verify_identity(const gw_persist_identity_t *rec);
uint8_t gw_persist_verify_life(const gw_persist_life_t *rec);
uint8_t gw_persist_verify_diag(const gw_persist_diag_t *rec);
uint8_t gw_persist_verify_cfg(const gw_persist_cfg_t *rec);

/* Generic A/B ping-pong record selector:
 *   Returns GW_PERSIST_SLOT_A, GW_PERSIST_SLOT_B, or GW_PERSIST_SLOT_NONE.
 *   Sets *out_recovered = 1 if one slot failed verification while the other succeeded
 *   (or if a non-empty slot was corrupt), indicating NVS/flash CRC recovery. */
uint8_t gw_persist_select_ab(uint8_t a_present, uint8_t a_valid, uint32_t a_seq,
                             uint8_t b_present, uint8_t b_valid, uint32_t b_seq,
                             uint8_t *out_recovered);

/* Apply C2000-grade boot lifecycle & fault rules:
 *   - Deactivates active bits on all persisted DTCs (history preserved).
 *   - Increments boot_count, detects FW upgrade, checks clean_shutdown (DTC_DIRTY_POWER_LOSS),
 *     and checks abnormal reset_reason (critical DTC_WDT_OR_PANIC_RESET).
 *   - Clears clean_shutdown = 0 until gw_persist_mark_clean_shutdown() is invoked.
 *   Returns 1 if diag changed and should be committed immediately. */
uint8_t gw_persist_on_boot(gw_persist_state_t *st, uint8_t reset_reason, uint8_t crc_recovered);

/* Mark intentional reboot/shutdown so next boot does not raise DTC_DIRTY_POWER_LOSS. */
void gw_persist_mark_clean_shutdown(gw_persist_state_t *st, uint32_t session_uptime_s);

/* Auto-FTIME UTC clock sync (matching C2000_HOST). Returns 1 if valid timestamp accepted. */
uint8_t gw_persist_sync_utc(gw_persist_state_t *st, uint32_t unix_utc_s);

/* Format deterministic JSON snapshots shared by USB2 CLI and HTTP REST endpoints. */
size_t gw_persist_format_info_json(const gw_persist_state_t *st,
                                   uint32_t session_uptime_s,
                                   char *out,
                                   size_t out_cap);

size_t gw_persist_format_diag_json(const gw_persist_state_t *st,
                                   char *out,
                                   size_t out_cap);

size_t gw_persist_format_debug_json(const gw_debug_monitor_t *mon,
                                    const uint32_t prof_last_us[GW_PROF_SLOTS],
                                    const uint32_t prof_max_us[GW_PROF_SLOTS],
                                    char *out,
                                    size_t out_cap);

#ifdef __cplusplus
}
#endif

#endif /* EXO_S3H2_PERSIST_STORE_H */
