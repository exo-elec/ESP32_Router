/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 00_common
 * File         : 00_common/debug_monitor.h
 * Version      : 0.2.0
 *
 * Brief description:
 * Single-symbol, sequence-locked runtime observability struct + per-stage microsecond profiler,
 * modeled directly on C2000_RADAR 00_common/debug_monitor.h:
 *   - Kept completely separate from persisted configuration (never burns flash endurance).
 *   - Always compiled identically in debug and production builds.
 *   - seq is odd while an update is in progress and even when settled; readers retry until
 *     two reads of seq match and are even, guaranteeing a tear-free snapshot without locks.
 *   - Zero-init .bss safe: zero is a valid initial state (seq = 0 even).
 *
 * Strict C89, zero heap, SDK-free.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#ifndef EXO_S3H2_DEBUG_MONITOR_H
#define EXO_S3H2_DEBUG_MONITOR_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Per-stage profiler slots (microseconds). */
#define GW_PROF_SLOT_ZCL_REPORT    0u
#define GW_PROF_SLOT_IAS_NOTIF     1u
#define GW_PROF_SLOT_WS_FORMAT     2u
#define GW_PROF_SLOT_WS_BROADCAST  3u
#define GW_PROF_SLOT_UART_MUX      4u
#define GW_PROF_SLOT_NVS_COMMIT    5u
#define GW_PROF_SLOT_TEST_REPORT   6u
#define GW_PROF_SLOT_LOOP_TICK     7u
#define GW_PROF_SLOTS              8u

/* Field order matches C2000_RADAR discipline: liveness counters first ("what stopped moving?"). */
typedef struct {
    uint32_t seq;                 /* sequence lock: odd = updating, even = settled */
    uint32_t loop_seq;            /* 1 Hz supervisor heartbeat counter */
    uint32_t zcl_rx_seq;          /* valid ZCL attribute / IAS frames received */
    uint32_t ws_tx_seq;           /* WebSocket JSON frames broadcast */
    uint32_t uart_rx_seq;         /* J4 HIL UART frames decoded */
    uint32_t pub_tick_ms;         /* uptime ms at last publish */
    uint32_t free_heap_bytes;     /* current ESP32-S3 free DRAM */
    uint32_t min_free_heap_bytes; /* lifetime low-water heap mark */

    uint16_t zb_pan_id;           /* formed Zigbee 3.0 PAN ID */
    uint16_t efr32_short_addr;    /* last joined EFR32 node short address */
    uint16_t dtc_active_mask;     /* active DTC bitmask */
    uint16_t dtc_latched_mask;    /* latched DTC bitmask */
    uint16_t hr_bpm_x10;          /* latest EFR32 heart rate (0.1 BPM) */
    uint16_t rr_rpm_x10;          /* latest EFR32 respiration rate (0.1 RPM) */

    uint8_t  zb_formed;           /* 1 = Coordinator PAN formed */
    uint8_t  zb_channel;          /* 802.15.4 channel (11..26) */
    uint8_t  rcp_ready;           /* 1 = ESP32-H2 Spinel RCP online */
    uint8_t  eth_link_up;         /* 1 = W5500 Ethernet has IPv4 */
    uint8_t  wifi_link_up;        /* 1 = Wi-Fi STA has IPv4 */
    uint8_t  ws_clients;          /* active WebSocket clients */
    uint8_t  efr32_occupied;      /* latest EFR32 occupancy */
    uint8_t  efr32_quality;       /* latest EFR32 signal quality (0..100) */
    uint8_t  efr32_lqi;           /* latest EFR32 radio LQI (0..255) */
    int8_t   efr32_rssi_dbm;      /* latest EFR32 radio RSSI (dBm) */
    uint8_t  dtc_mil_on;          /* 1 = MIL active */
    uint8_t  reserved;
} gw_debug_monitor_t;

extern volatile gw_debug_monitor_t g_gw_debug_monitor;
extern volatile uint32_t g_gw_prof_last_us[GW_PROF_SLOTS];
extern volatile uint32_t g_gw_prof_max_us[GW_PROF_SLOTS];

void gw_debug_monitor_begin(void);
void gw_debug_monitor_end(void);
void gw_debug_monitor_count_loop(void);

/* Tear-free snapshot reader. Returns 1 on coherent read, 0 if writer held lock > max_retries. */
uint8_t gw_debug_monitor_read_coherent(gw_debug_monitor_t *out, uint16_t max_retries);

/* Profiler helpers (microsecond elapsed samples). */
void gw_prof_reset(void);
void gw_prof_record_us(uint16_t slot, uint32_t elapsed_us);
const char *gw_prof_slot_name(uint16_t slot);

#ifdef __cplusplus
}
#endif

#endif /* EXO_S3H2_DEBUG_MONITOR_H */
