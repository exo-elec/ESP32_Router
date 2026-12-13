/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 00_common
 * File         : 00_common/persist_store.c
 * Version      : 0.2.0
 *
 * Brief description:
 * Versioned CRC-32 + 0x5A5A/0xA5A5 commit-sentinel A/B persistent store and JSON formatters.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#include "00_common/persist_store.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

static void copy_zstr(char *dst, size_t dst_cap, const char *src)
{
    size_t i = 0u;

    if ((dst == NULL) || (dst_cap == 0u)) {
        return;
    }
    if (src != NULL) {
        while ((i + 1u < dst_cap) && (src[i] != '\0')) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

uint32_t gw_persist_crc32(const uint8_t *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFUL;
    size_t i = 0u;

    if (data == NULL) {
        return 0UL;
    }
    for (i = 0u; i < len; i++) {
        uint8_t bit = 0u;

        crc ^= (uint32_t)data[i];
        for (bit = 0u; bit < 8u; bit++) {
            if ((crc & 1UL) != 0UL) {
                crc = (crc >> 1u) ^ 0xEDB88320UL;
            } else {
                crc >>= 1u;
            }
        }
    }
    return ~crc;
}

const char *gw_reset_reason_name(uint8_t reason)
{
    switch (reason) {
    case GW_RESET_REASON_POWERON:   return "POWERON";
    case GW_RESET_REASON_EXT:       return "EXT";
    case GW_RESET_REASON_SW:        return "SW";
    case GW_RESET_REASON_PANIC:     return "PANIC";
    case GW_RESET_REASON_INT_WDT:   return "INT_WDT";
    case GW_RESET_REASON_TASK_WDT:  return "TASK_WDT";
    case GW_RESET_REASON_WDT:       return "WDT";
    case GW_RESET_REASON_DEEPSLEEP: return "DEEPSLEEP";
    case GW_RESET_REASON_BROWNOUT:  return "BROWNOUT";
    case GW_RESET_REASON_USB:       return "USB";
    case GW_RESET_REASON_JTAG:      return "JTAG";
    default:                        return "UNKNOWN";
    }
}

static uint8_t is_abnormal_reset(uint8_t reason)
{
    return ((reason == GW_RESET_REASON_PANIC) ||
            (reason == GW_RESET_REASON_INT_WDT) ||
            (reason == GW_RESET_REASON_TASK_WDT) ||
            (reason == GW_RESET_REASON_WDT) ||
            (reason == GW_RESET_REASON_BROWNOUT)) ? 1u : 0u;
}

void gw_persist_identity_defaults(gw_persist_identity_t *rec)
{
    if (rec == NULL) {
        return;
    }
    (void)memset(rec, 0, sizeof(*rec));
    rec->board_id = ESP32_ROUTER_BOARD_ID_DEFAULT;
    rec->hw_rev_major = (uint8_t)ESP32_ROUTER_HW_REV_MAJOR;
    rec->hw_rev_minor = (uint8_t)ESP32_ROUTER_HW_REV_MINOR;
    rec->flash_mb = 4u;
    rec->psram_mb = 2u;
    copy_zstr(rec->serial, sizeof(rec->serial), "UNPROVISIONED");
    copy_zstr(rec->asset, sizeof(rec->asset), "EXO-GW-V12");
    gw_persist_seal_identity(rec);
}

void gw_persist_life_defaults(gw_persist_life_t *rec)
{
    if (rec == NULL) {
        return;
    }
    (void)memset(rec, 0, sizeof(*rec));
    rec->last_fw_packed = ESP32_ROUTER_FW_VER_PACKED;
    rec->last_build_stamp = ESP32_ROUTER_BUILD_STAMP_U32;
    rec->clean_shutdown = 1u;
    gw_persist_seal_life(rec);
}

void gw_persist_diag_defaults(gw_persist_diag_t *rec)
{
    if (rec == NULL) {
        return;
    }
    (void)memset(rec, 0, sizeof(*rec));
    gw_persist_seal_diag(rec);
}

void gw_persist_cfg_defaults(gw_persist_cfg_t *rec)
{
    if (rec == NULL) {
        return;
    }
    (void)memset(rec, 0, sizeof(*rec));
    rec->ws_port = ESP32_ROUTER_WS_PORT_DEFAULT;
    rec->auto_permit_join_s = 180u;
    rec->preferred_channel = 13u;
    rec->net_mode = GW_NET_MODE_AUTO;
    rec->hil_uart_enabled = 1u;
    copy_zstr(rec->mdns_host, sizeof(rec->mdns_host), "exo-zb-gw");
    gw_persist_seal_cfg(rec);
}

void gw_persist_state_init(gw_persist_state_t *st)
{
    if (st == NULL) {
        return;
    }
    (void)memset(st, 0, sizeof(*st));
    gw_persist_identity_defaults(&st->id);
    gw_persist_life_defaults(&st->life);
    gw_persist_diag_defaults(&st->diag);
    gw_persist_cfg_defaults(&st->cfg);
    st->id_next_slot = GW_PERSIST_SLOT_A;
    st->life_next_slot = GW_PERSIST_SLOT_A;
    st->diag_next_slot = GW_PERSIST_SLOT_A;
    st->cfg_next_slot = GW_PERSIST_SLOT_A;
}

void gw_persist_seal_identity(gw_persist_identity_t *rec)
{
    if (rec == NULL) {
        return;
    }
    rec->magic = GW_PERSIST_MAGIC_IDENTITY;
    rec->schema_ver = (uint16_t)GW_PERSIST_IDENTITY_VERSION;
    rec->seq++;
    rec->serial[GW_PERSIST_STR_LEN - 1u] = '\0';
    rec->asset[GW_PERSIST_STR_LEN - 1u] = '\0';
    rec->commit_magic = GW_PERSIST_COMMIT_MAGIC;
    rec->commit_inv = GW_PERSIST_COMMIT_INV;
    rec->crc32 = gw_persist_crc32((const uint8_t *)rec, offsetof(gw_persist_identity_t, crc32));
}

void gw_persist_seal_life(gw_persist_life_t *rec)
{
    if (rec == NULL) {
        return;
    }
    rec->magic = GW_PERSIST_MAGIC_LIFE;
    rec->schema_ver = (uint16_t)GW_PERSIST_LIFE_VERSION;
    rec->seq++;
    rec->commit_magic = GW_PERSIST_COMMIT_MAGIC;
    rec->commit_inv = GW_PERSIST_COMMIT_INV;
    rec->crc32 = gw_persist_crc32((const uint8_t *)rec, offsetof(gw_persist_life_t, crc32));
}

void gw_persist_seal_diag(gw_persist_diag_t *rec)
{
    if (rec == NULL) {
        return;
    }
    rec->magic = GW_PERSIST_MAGIC_DIAG;
    rec->schema_ver = (uint16_t)GW_PERSIST_DIAG_VERSION;
    rec->seq++;
    rec->commit_magic = GW_PERSIST_COMMIT_MAGIC;
    rec->commit_inv = GW_PERSIST_COMMIT_INV;
    rec->crc32 = gw_persist_crc32((const uint8_t *)rec, offsetof(gw_persist_diag_t, crc32));
}

void gw_persist_seal_cfg(gw_persist_cfg_t *rec)
{
    if (rec == NULL) {
        return;
    }
    rec->magic = GW_PERSIST_MAGIC_CFG;
    rec->schema_ver = (uint16_t)GW_PERSIST_CFG_VERSION;
    rec->seq++;
    rec->mdns_host[GW_PERSIST_STR_LEN - 1u] = '\0';
    rec->commit_magic = GW_PERSIST_COMMIT_MAGIC;
    rec->commit_inv = GW_PERSIST_COMMIT_INV;
    rec->crc32 = gw_persist_crc32((const uint8_t *)rec, offsetof(gw_persist_cfg_t, crc32));
}

uint8_t gw_persist_verify_identity(const gw_persist_identity_t *rec)
{
    uint32_t expected = 0UL;

    if (rec == NULL) {
        return 0u;
    }
    if ((rec->magic != GW_PERSIST_MAGIC_IDENTITY) ||
        (rec->schema_ver != (uint16_t)GW_PERSIST_IDENTITY_VERSION) ||
        (rec->commit_magic != GW_PERSIST_COMMIT_MAGIC) ||
        (rec->commit_inv != GW_PERSIST_COMMIT_INV)) {
        return 0u;
    }
    expected = gw_persist_crc32((const uint8_t *)rec, offsetof(gw_persist_identity_t, crc32));
    return (rec->crc32 == expected) ? 1u : 0u;
}

uint8_t gw_persist_verify_life(const gw_persist_life_t *rec)
{
    uint32_t expected = 0UL;

    if (rec == NULL) {
        return 0u;
    }
    if ((rec->magic != GW_PERSIST_MAGIC_LIFE) ||
        (rec->schema_ver != (uint16_t)GW_PERSIST_LIFE_VERSION) ||
        (rec->commit_magic != GW_PERSIST_COMMIT_MAGIC) ||
        (rec->commit_inv != GW_PERSIST_COMMIT_INV)) {
        return 0u;
    }
    expected = gw_persist_crc32((const uint8_t *)rec, offsetof(gw_persist_life_t, crc32));
    return (rec->crc32 == expected) ? 1u : 0u;
}

uint8_t gw_persist_verify_diag(const gw_persist_diag_t *rec)
{
    uint32_t expected = 0UL;

    if (rec == NULL) {
        return 0u;
    }
    if ((rec->magic != GW_PERSIST_MAGIC_DIAG) ||
        (rec->schema_ver != (uint16_t)GW_PERSIST_DIAG_VERSION) ||
        (rec->commit_magic != GW_PERSIST_COMMIT_MAGIC) ||
        (rec->commit_inv != GW_PERSIST_COMMIT_INV)) {
        return 0u;
    }
    expected = gw_persist_crc32((const uint8_t *)rec, offsetof(gw_persist_diag_t, crc32));
    return (rec->crc32 == expected) ? 1u : 0u;
}

uint8_t gw_persist_verify_cfg(const gw_persist_cfg_t *rec)
{
    uint32_t expected = 0UL;

    if (rec == NULL) {
        return 0u;
    }
    if ((rec->magic != GW_PERSIST_MAGIC_CFG) ||
        (rec->schema_ver != (uint16_t)GW_PERSIST_CFG_VERSION) ||
        (rec->commit_magic != GW_PERSIST_COMMIT_MAGIC) ||
        (rec->commit_inv != GW_PERSIST_COMMIT_INV)) {
        return 0u;
    }
    expected = gw_persist_crc32((const uint8_t *)rec, offsetof(gw_persist_cfg_t, crc32));
    return (rec->crc32 == expected) ? 1u : 0u;
}

uint8_t gw_persist_select_ab(uint8_t a_present, uint8_t a_valid, uint32_t a_seq,
                             uint8_t b_present, uint8_t b_valid, uint32_t b_seq,
                             uint8_t *out_recovered)
{
    uint8_t recovered = 0u;
    uint8_t pick = GW_PERSIST_SLOT_NONE;

    if ((a_present != 0u) && (a_valid == 0u)) {
        recovered = 1u;
    }
    if ((b_present != 0u) && (b_valid == 0u)) {
        recovered = 1u;
    }
    if ((a_valid != 0u) && (b_valid != 0u)) {
        pick = (b_seq > a_seq) ? GW_PERSIST_SLOT_B : GW_PERSIST_SLOT_A;
    } else if (a_valid != 0u) {
        pick = GW_PERSIST_SLOT_A;
    } else if (b_valid != 0u) {
        pick = GW_PERSIST_SLOT_B;
    } else {
        pick = GW_PERSIST_SLOT_NONE;
    }
    if (out_recovered != NULL) {
        *out_recovered = recovered;
    }
    return pick;
}

uint8_t gw_persist_on_boot(gw_persist_state_t *st, uint8_t reset_reason, uint8_t crc_recovered)
{
    uint8_t diag_changed = 0u;
    uint16_t boot_mod = 0u;

    if (st == NULL) {
        return 0u;
    }
    if (gw_dtc_deactivate_all(st->diag.dtc_words) != 0u) {
        diag_changed = 1u;
    }
    st->life.boot_count++;
    boot_mod = (uint16_t)(st->life.boot_count & 0xFFUL);

    if (st->life.boot_count > 1UL) {
        if ((st->life.last_fw_packed != ESP32_ROUTER_FW_VER_PACKED) ||
            (st->life.last_build_stamp != ESP32_ROUTER_BUILD_STAMP_U32)) {
            st->life.fw_upgrade_count++;
        }
        if ((st->life.clean_shutdown == 0u) &&
            (reset_reason != GW_RESET_REASON_SW) &&
            (reset_reason != GW_RESET_REASON_USB) &&
            (reset_reason != GW_RESET_REASON_JTAG)) {
            if (gw_dtc_raise(st->diag.dtc_words, GW_DTC_DIRTY_POWER_LOSS,
                             reset_reason, boot_mod, 0u) != 0u) {
                diag_changed = 1u;
            }
        }
    }
    if (is_abnormal_reset(reset_reason) != 0u) {
        if (gw_dtc_raise(st->diag.dtc_words, GW_DTC_WDT_OR_PANIC_RESET,
                         reset_reason, boot_mod, 1u) != 0u) {
            diag_changed = 1u;
        }
    }
    if (crc_recovered != 0u) {
        if (gw_dtc_raise(st->diag.dtc_words, GW_DTC_NVS_PERSIST_ERR,
                         1u, boot_mod, 0u) != 0u) {
            diag_changed = 1u;
        }
    }

    st->life.last_reset_reason = reset_reason;
    st->life.last_fw_packed = ESP32_ROUTER_FW_VER_PACKED;
    st->life.last_build_stamp = ESP32_ROUTER_BUILD_STAMP_U32;
    st->life.clean_shutdown = 0u;
    gw_persist_seal_life(&st->life);
    if (diag_changed != 0u) {
        gw_persist_seal_diag(&st->diag);
    }
    return diag_changed;
}

void gw_persist_mark_clean_shutdown(gw_persist_state_t *st, uint32_t session_uptime_s)
{
    if (st == NULL) {
        return;
    }
    st->life.total_uptime_s += session_uptime_s;
    st->life.clean_shutdown = 1u;
    gw_persist_seal_life(&st->life);
}

uint8_t gw_persist_sync_utc(gw_persist_state_t *st, uint32_t unix_utc_s)
{
    /* Reject obviously invalid pre-2020 timestamps (1577836800 = 2020-01-01T00:00:00Z). */
    if ((st == NULL) || (unix_utc_s < 1577836800UL)) {
        return 0u;
    }
    st->life.last_utc_s = unix_utc_s;
    st->life.utc_synced = 1u;
    gw_persist_seal_life(&st->life);
    return 1u;
}

size_t gw_persist_format_info_json(const gw_persist_state_t *st,
                                   uint32_t session_uptime_s,
                                   char *out,
                                   size_t out_cap)
{
    int n = 0;

    if ((st == NULL) || (out == NULL) || (out_cap < 16u)) {
        return 0u;
    }
    n = snprintf(
        out, out_cap,
        "{\"fw\":\"%s\",\"fw_packed\":%u,\"build_stamp\":\"0x%08lX\","
        "\"branch\":\"%s\",\"board\":\"%s\",\"board_id\":\"0x%04X\","
        "\"hw_rev\":\"V%u.%u\",\"flash_mb\":%u,\"psram_mb\":%u,"
        "\"chip_rev\":\"v%u.%u\",\"serial\":\"%s\",\"asset\":\"%s\","
        "\"boot_count\":%lu,\"fw_upgrade_count\":%u,\"reset_reason\":\"%s\","
        "\"clean_shutdown\":%s,\"uptime_s\":%lu,\"total_uptime_s\":%lu,"
        "\"utc_synced\":%s,\"last_utc_s\":%lu,"
        "\"cfg\":{\"ws_port\":%u,\"channel\":%u,\"net_mode\":%u,"
        "\"auto_permit_join_s\":%u,\"mdns_host\":\"%s\"}}",
        ESP32_ROUTER_FW_VER_STR,
        (unsigned)ESP32_ROUTER_FW_VER_PACKED,
        (unsigned long)ESP32_ROUTER_BUILD_STAMP_U32,
        ESP32_ROUTER_BRANCH_NAME,
        ESP32_ROUTER_BOARD_NAME,
        (unsigned)st->id.board_id,
        (unsigned)st->id.hw_rev_major,
        (unsigned)st->id.hw_rev_minor,
        (unsigned)st->id.flash_mb,
        (unsigned)st->id.psram_mb,
        (unsigned)st->id.chip_rev_major,
        (unsigned)st->id.chip_rev_minor,
        st->id.serial,
        st->id.asset,
        (unsigned long)st->life.boot_count,
        (unsigned)st->life.fw_upgrade_count,
        gw_reset_reason_name(st->life.last_reset_reason),
        (st->life.clean_shutdown != 0u) ? "true" : "false",
        (unsigned long)session_uptime_s,
        (unsigned long)(st->life.total_uptime_s + session_uptime_s),
        (st->life.utc_synced != 0u) ? "true" : "false",
        (unsigned long)st->life.last_utc_s,
        (unsigned)st->cfg.ws_port,
        (unsigned)st->cfg.preferred_channel,
        (unsigned)st->cfg.net_mode,
        (unsigned)st->cfg.auto_permit_join_s,
        st->cfg.mdns_host);
    if ((n < 0) || ((size_t)n >= out_cap)) {
        return 0u;
    }
    return (size_t)n;
}

size_t gw_persist_format_diag_json(const gw_persist_state_t *st,
                                   char *out,
                                   size_t out_cap)
{
    gw_dtc_status_t dstat;
    size_t pos = 0u;
    int n = 0;
    uint16_t i = 0u;
    uint8_t first = 1u;

    if ((st == NULL) || (out == NULL) || (out_cap < 32u)) {
        return 0u;
    }
    gw_dtc_get_status(st->diag.dtc_words, &dstat);
    n = snprintf(
        out, out_cap,
        "{\"mil_on\":%s,\"active_mask\":%u,\"latched_mask\":%u,"
        "\"active_count\":%u,\"stored_count\":%u,\"critical_count\":%u,"
        "\"total_events\":%u,\"boot_count\":%lu,\"reset_reason\":\"%s\",\"slots\":[",
        (dstat.mil_on != 0u) ? "true" : "false",
        (unsigned)dstat.active_mask,
        (unsigned)dstat.latched_mask,
        (unsigned)dstat.active_count,
        (unsigned)dstat.stored_count,
        (unsigned)dstat.critical_count,
        (unsigned)dstat.total_events,
        (unsigned long)st->life.boot_count,
        gw_reset_reason_name(st->life.last_reset_reason));
    if ((n < 0) || ((size_t)n >= out_cap)) {
        return 0u;
    }
    pos = (size_t)n;

    for (i = 0u; i < GW_DTC_MAX_SLOTS; i++) {
        gw_dtc_slot_t slot;

        if (gw_dtc_get_slot(st->diag.dtc_words, i, &slot) == 0u) {
            continue;
        }
        n = snprintf(
            out + pos, out_cap - pos,
            "%s{\"code\":\"0x%04X\",\"name\":\"%s\",\"active\":%s,\"critical\":%s,"
            "\"count\":%u,\"first_boot\":%u,\"last_boot\":%u,\"detail\":%u}",
            (first != 0u) ? "" : ",",
            (unsigned)slot.code,
            gw_dtc_code_name(slot.code),
            ((slot.flags & GW_DTC_FLAG_ACTIVE) != 0u) ? "true" : "false",
            ((slot.flags & GW_DTC_FLAG_CRITICAL) != 0u) ? "true" : "false",
            (unsigned)slot.count,
            (unsigned)slot.first_boot,
            (unsigned)slot.boot_mod,
            (unsigned)slot.detail);
        if ((n < 0) || ((size_t)n >= (out_cap - pos))) {
            return 0u;
        }
        pos += (size_t)n;
        first = 0u;
    }

    if ((pos + 2u) >= out_cap) {
        return 0u;
    }
    out[pos++] = ']';
    out[pos++] = '}';
    out[pos] = '\0';
    return pos;
}

size_t gw_persist_format_debug_json(const gw_debug_monitor_t *mon,
                                    const uint32_t prof_last_us[GW_PROF_SLOTS],
                                    const uint32_t prof_max_us[GW_PROF_SLOTS],
                                    char *out,
                                    size_t out_cap)
{
    size_t pos = 0u;
    int n = 0;
    uint16_t i = 0u;

    if ((mon == NULL) || (out == NULL) || (out_cap < 32u)) {
        return 0u;
    }
    n = snprintf(
        out, out_cap,
        "{\"seq\":%lu,\"loop_seq\":%lu,\"zcl_rx_seq\":%lu,\"ws_tx_seq\":%lu,"
        "\"uart_rx_seq\":%lu,\"pub_tick_ms\":%lu,"
        "\"free_heap_bytes\":%lu,\"min_free_heap_bytes\":%lu,"
        "\"zb_formed\":%s,\"zb_pan_id\":\"0x%04X\",\"zb_channel\":%u,"
        "\"rcp_ready\":%s,\"eth_link_up\":%s,\"wifi_link_up\":%s,"
        "\"ws_clients\":%u,\"efr32_short_addr\":\"0x%04X\","
        "\"efr32_occupied\":%s,\"efr32_quality\":%u,\"efr32_lqi\":%u,"
        "\"efr32_rssi_dbm\":%d,\"dtc_mil_on\":%s,"
        "\"dtc_active_mask\":%u,\"dtc_latched_mask\":%u,\"prof\":[",
        (unsigned long)mon->seq,
        (unsigned long)mon->loop_seq,
        (unsigned long)mon->zcl_rx_seq,
        (unsigned long)mon->ws_tx_seq,
        (unsigned long)mon->uart_rx_seq,
        (unsigned long)mon->pub_tick_ms,
        (unsigned long)mon->free_heap_bytes,
        (unsigned long)mon->min_free_heap_bytes,
        (mon->zb_formed != 0u) ? "true" : "false",
        (unsigned)mon->zb_pan_id,
        (unsigned)mon->zb_channel,
        (mon->rcp_ready != 0u) ? "true" : "false",
        (mon->eth_link_up != 0u) ? "true" : "false",
        (mon->wifi_link_up != 0u) ? "true" : "false",
        (unsigned)mon->ws_clients,
        (unsigned)mon->efr32_short_addr,
        (mon->efr32_occupied != 0u) ? "true" : "false",
        (unsigned)mon->efr32_quality,
        (unsigned)mon->efr32_lqi,
        (int)mon->efr32_rssi_dbm,
        (mon->dtc_mil_on != 0u) ? "true" : "false",
        (unsigned)mon->dtc_active_mask,
        (unsigned)mon->dtc_latched_mask);
    if ((n < 0) || ((size_t)n >= out_cap)) {
        return 0u;
    }
    pos = (size_t)n;

    for (i = 0u; i < GW_PROF_SLOTS; i++) {
        uint32_t last_v = (prof_last_us != NULL) ? prof_last_us[i] : 0UL;
        uint32_t max_v = (prof_max_us != NULL) ? prof_max_us[i] : 0UL;

        n = snprintf(
            out + pos, out_cap - pos,
            "%s{\"slot\":\"%s\",\"last_us\":%lu,\"max_us\":%lu}",
            (i == 0u) ? "" : ",",
            gw_prof_slot_name(i),
            (unsigned long)last_v,
            (unsigned long)max_v);
        if ((n < 0) || ((size_t)n >= (out_cap - pos))) {
            return 0u;
        }
        pos += (size_t)n;
    }

    if ((pos + 2u) >= out_cap) {
        return 0u;
    }
    out[pos++] = ']';
    out[pos++] = '}';
    out[pos] = '\0';
    return pos;
}
