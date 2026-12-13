/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 00_common
 * File         : 00_common/debug_monitor.c
 * Version      : 0.2.0
 *
 * Brief description:
 * Sequence-locked observability storage and microsecond per-stage profiler (mirrors C2000_RADAR
 * 00_common/debug_monitor.c; zero-init .bss safe).
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#include "00_common/debug_monitor.h"
#include <stddef.h>

volatile gw_debug_monitor_t g_gw_debug_monitor;
volatile uint32_t g_gw_prof_last_us[GW_PROF_SLOTS];
volatile uint32_t g_gw_prof_max_us[GW_PROF_SLOTS];

static const char *const g_prof_names[GW_PROF_SLOTS] = {
    "ZCL_REPORT",
    "IAS_NOTIF",
    "WS_FORMAT",
    "WS_BROADCAST",
    "UART_MUX",
    "NVS_COMMIT",
    "TEST_REPORT",
    "LOOP_TICK"
};

void gw_debug_monitor_begin(void)
{
    g_gw_debug_monitor.seq++;
}

void gw_debug_monitor_end(void)
{
    g_gw_debug_monitor.seq++;
}

void gw_debug_monitor_count_loop(void)
{
    g_gw_debug_monitor.loop_seq++;
}

uint8_t gw_debug_monitor_read_coherent(gw_debug_monitor_t *out, uint16_t max_retries)
{
    uint16_t attempt = 0u;
    uint16_t limit = (max_retries == 0u) ? 4u : max_retries;

    if (out == NULL) {
        return 0u;
    }

    for (attempt = 0u; attempt < limit; attempt++) {
        uint32_t s1 = g_gw_debug_monitor.seq;
        uint32_t s2 = 0u;

        if ((s1 & 1UL) != 0UL) {
            continue;
        }
        out->seq                 = s1;
        out->loop_seq            = g_gw_debug_monitor.loop_seq;
        out->zcl_rx_seq          = g_gw_debug_monitor.zcl_rx_seq;
        out->ws_tx_seq           = g_gw_debug_monitor.ws_tx_seq;
        out->uart_rx_seq         = g_gw_debug_monitor.uart_rx_seq;
        out->pub_tick_ms         = g_gw_debug_monitor.pub_tick_ms;
        out->free_heap_bytes     = g_gw_debug_monitor.free_heap_bytes;
        out->min_free_heap_bytes = g_gw_debug_monitor.min_free_heap_bytes;
        out->zb_pan_id           = g_gw_debug_monitor.zb_pan_id;
        out->efr32_short_addr    = g_gw_debug_monitor.efr32_short_addr;
        out->dtc_active_mask     = g_gw_debug_monitor.dtc_active_mask;
        out->dtc_latched_mask    = g_gw_debug_monitor.dtc_latched_mask;
        out->hr_bpm_x10          = g_gw_debug_monitor.hr_bpm_x10;
        out->rr_rpm_x10          = g_gw_debug_monitor.rr_rpm_x10;
        out->zb_formed           = g_gw_debug_monitor.zb_formed;
        out->zb_channel          = g_gw_debug_monitor.zb_channel;
        out->rcp_ready           = g_gw_debug_monitor.rcp_ready;
        out->eth_link_up         = g_gw_debug_monitor.eth_link_up;
        out->wifi_link_up        = g_gw_debug_monitor.wifi_link_up;
        out->ws_clients          = g_gw_debug_monitor.ws_clients;
        out->efr32_occupied      = g_gw_debug_monitor.efr32_occupied;
        out->efr32_quality       = g_gw_debug_monitor.efr32_quality;
        out->efr32_lqi           = g_gw_debug_monitor.efr32_lqi;
        out->efr32_rssi_dbm      = g_gw_debug_monitor.efr32_rssi_dbm;
        out->dtc_mil_on          = g_gw_debug_monitor.dtc_mil_on;
        out->reserved            = 0u;

        s2 = g_gw_debug_monitor.seq;
        if (s1 == s2) {
            return 1u;
        }
    }
    return 0u;
}

void gw_prof_reset(void)
{
    uint16_t i = 0u;

    for (i = 0u; i < GW_PROF_SLOTS; i++) {
        g_gw_prof_last_us[i] = 0UL;
        g_gw_prof_max_us[i] = 0UL;
    }
}

void gw_prof_record_us(uint16_t slot, uint32_t elapsed_us)
{
    if (slot < GW_PROF_SLOTS) {
        g_gw_prof_last_us[slot] = elapsed_us;
        if (elapsed_us > g_gw_prof_max_us[slot]) {
            g_gw_prof_max_us[slot] = elapsed_us;
        }
    }
}

const char *gw_prof_slot_name(uint16_t slot)
{
    return (slot < GW_PROF_SLOTS) ? g_prof_names[slot] : "UNKNOWN";
}
