/*
 * SPDX-FileCopyrightText: 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 *
 * Power-loss-safe A/B NVS persistence for ESP32_Router (dev/S3H2).
 */
#include "exo_persist_nvs.h"

#include <stdio.h>
#include <string.h>

#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "nvs.h"

#include "00_common/debug_monitor.h"

static const char *TAG = "EXO_PERSIST";
static const char *NVS_NS = "exo_persist";

static uint8_t map_reset_reason(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON:   return GW_RESET_REASON_POWERON;
    case ESP_RST_EXT:       return GW_RESET_REASON_EXT;
    case ESP_RST_SW:        return GW_RESET_REASON_SW;
    case ESP_RST_PANIC:     return GW_RESET_REASON_PANIC;
    case ESP_RST_INT_WDT:   return GW_RESET_REASON_INT_WDT;
    case ESP_RST_TASK_WDT:  return GW_RESET_REASON_TASK_WDT;
    case ESP_RST_WDT:       return GW_RESET_REASON_WDT;
    case ESP_RST_DEEPSLEEP: return GW_RESET_REASON_DEEPSLEEP;
    case ESP_RST_BROWNOUT:  return GW_RESET_REASON_BROWNOUT;
    case ESP_RST_USB:       return GW_RESET_REASON_USB;
    case ESP_RST_JTAG:      return GW_RESET_REASON_JTAG;
    default:                return GW_RESET_REASON_UNKNOWN;
    }
}

static bool read_blob_exact(nvs_handle_t h, const char *key, void *dst, size_t expected_len)
{
    size_t len = expected_len;
    esp_err_t err = nvs_get_blob(h, key, dst, &len);
    return (err == ESP_OK) && (len == expected_len);
}

static esp_err_t write_blob_ab(const char *key_a, const char *key_b, uint8_t *next_slot,
                               const void *src, size_t len)
{
    int64_t t0 = esp_timer_get_time();
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    const char *key = (*next_slot == GW_PERSIST_SLOT_B) ? key_b : key_a;
    err = nvs_set_blob(h, key, src, len);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);

    if (err == ESP_OK) {
        *next_slot = (*next_slot == GW_PERSIST_SLOT_B) ? GW_PERSIST_SLOT_A : GW_PERSIST_SLOT_B;
    }
    int64_t elapsed = esp_timer_get_time() - t0;
    if (elapsed >= 0) {
        gw_prof_record_us(GW_PROF_SLOT_NVS_COMMIT, (uint32_t)elapsed);
    }
    return err;
}

static void probe_hardware_identity(gw_persist_identity_t *id)
{
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    id->chip_rev_major = (uint8_t)(chip.revision / 100);
    id->chip_rev_minor = (uint8_t)(chip.revision % 100);

    uint32_t flash_bytes = 0;
    if ((esp_flash_get_size(NULL, &flash_bytes) == ESP_OK) && (flash_bytes >= (1024u * 1024u))) {
        id->flash_mb = (uint8_t)(flash_bytes / (1024u * 1024u));
    }

    size_t spiram_bytes = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    if (spiram_bytes >= (1024u * 1024u)) {
        id->psram_mb = (uint8_t)(spiram_bytes / (1024u * 1024u));
    }

    if (strncmp(id->serial, "UNPROVISIONED", 13) == 0) {
        uint8_t mac[6] = {0};
        if (esp_read_mac(mac, ESP_MAC_BASE) == ESP_OK) {
            snprintf(id->serial, sizeof(id->serial), "S3-%02X%02X%02X%02X%02X%02X",
                     mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        }
    }
}

esp_err_t exo_persist_nvs_boot(gw_persist_state_t *st)
{
    if (st == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    gw_persist_state_init(st);

    nvs_handle_t h;
    bool have_ns = (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK);
    uint8_t any_recovered = 0u;
    bool need_save_id = false;
    bool need_save_cfg = false;

    if (have_ns) {
        /* 1. Identity A/B */
        gw_persist_identity_t id_a, id_b;
        uint8_t pa = read_blob_exact(h, "id_a", &id_a, sizeof(id_a)) ? 1u : 0u;
        uint8_t pb = read_blob_exact(h, "id_b", &id_b, sizeof(id_b)) ? 1u : 0u;
        uint8_t va = pa ? gw_persist_verify_identity(&id_a) : 0u;
        uint8_t vb = pb ? gw_persist_verify_identity(&id_b) : 0u;
        uint8_t rec = 0u;
        uint8_t pick = gw_persist_select_ab(pa, va, id_a.seq, pb, vb, id_b.seq, &rec);
        any_recovered |= rec;
        if (pick == GW_PERSIST_SLOT_A) {
            st->id = id_a;
            st->id_next_slot = GW_PERSIST_SLOT_B;
        } else if (pick == GW_PERSIST_SLOT_B) {
            st->id = id_b;
            st->id_next_slot = GW_PERSIST_SLOT_A;
        } else {
            need_save_id = true;
        }

        /* 2. Lifecycle A/B */
        gw_persist_life_t lf_a, lf_b;
        pa = read_blob_exact(h, "life_a", &lf_a, sizeof(lf_a)) ? 1u : 0u;
        pb = read_blob_exact(h, "life_b", &lf_b, sizeof(lf_b)) ? 1u : 0u;
        va = pa ? gw_persist_verify_life(&lf_a) : 0u;
        vb = pb ? gw_persist_verify_life(&lf_b) : 0u;
        pick = gw_persist_select_ab(pa, va, lf_a.seq, pb, vb, lf_b.seq, &rec);
        any_recovered |= rec;
        if (pick == GW_PERSIST_SLOT_A) {
            st->life = lf_a;
            st->life_next_slot = GW_PERSIST_SLOT_B;
        } else if (pick == GW_PERSIST_SLOT_B) {
            st->life = lf_b;
            st->life_next_slot = GW_PERSIST_SLOT_A;
        }

        /* 3. Diagnostics (DTC) A/B */
        gw_persist_diag_t dg_a, dg_b;
        pa = read_blob_exact(h, "diag_a", &dg_a, sizeof(dg_a)) ? 1u : 0u;
        pb = read_blob_exact(h, "diag_b", &dg_b, sizeof(dg_b)) ? 1u : 0u;
        va = pa ? gw_persist_verify_diag(&dg_a) : 0u;
        vb = pb ? gw_persist_verify_diag(&dg_b) : 0u;
        pick = gw_persist_select_ab(pa, va, dg_a.seq, pb, vb, dg_b.seq, &rec);
        any_recovered |= rec;
        if (pick == GW_PERSIST_SLOT_A) {
            st->diag = dg_a;
            st->diag_next_slot = GW_PERSIST_SLOT_B;
        } else if (pick == GW_PERSIST_SLOT_B) {
            st->diag = dg_b;
            st->diag_next_slot = GW_PERSIST_SLOT_A;
        }

        /* 4. Config A/B */
        gw_persist_cfg_t cf_a, cf_b;
        pa = read_blob_exact(h, "cfg_a", &cf_a, sizeof(cf_a)) ? 1u : 0u;
        pb = read_blob_exact(h, "cfg_b", &cf_b, sizeof(cf_b)) ? 1u : 0u;
        va = pa ? gw_persist_verify_cfg(&cf_a) : 0u;
        vb = pb ? gw_persist_verify_cfg(&cf_b) : 0u;
        pick = gw_persist_select_ab(pa, va, cf_a.seq, pb, vb, cf_b.seq, &rec);
        any_recovered |= rec;
        if (pick == GW_PERSIST_SLOT_A) {
            st->cfg = cf_a;
            st->cfg_next_slot = GW_PERSIST_SLOT_B;
        } else if (pick == GW_PERSIST_SLOT_B) {
            st->cfg = cf_b;
            st->cfg_next_slot = GW_PERSIST_SLOT_A;
        } else {
            need_save_cfg = true;
        }

        nvs_close(h);
    } else {
        need_save_id = true;
        need_save_cfg = true;
    }

    gw_persist_identity_t prev_id = st->id;
    probe_hardware_identity(&st->id);
    if ((st->id.flash_mb != prev_id.flash_mb) ||
        (st->id.chip_rev_major != prev_id.chip_rev_major) ||
        (st->id.chip_rev_minor != prev_id.chip_rev_minor) ||
        (strcmp(st->id.serial, prev_id.serial) != 0)) {
        need_save_id = true;
    }

    uint8_t reason = map_reset_reason(esp_reset_reason());
    uint8_t diag_changed = gw_persist_on_boot(st, reason, any_recovered);

    if (need_save_id) {
        gw_persist_seal_identity(&st->id);
        (void)exo_persist_nvs_save_id(st);
    }
    if (need_save_cfg) {
        gw_persist_seal_cfg(&st->cfg);
        (void)exo_persist_nvs_save_cfg(st);
    }
    (void)exo_persist_nvs_save_life(st);
    if (diag_changed != 0u) {
        (void)exo_persist_nvs_save_diag(st);
    }

    gw_dtc_status_t dstat;
    gw_dtc_get_status(st->diag.dtc_words, &dstat);
    ESP_LOGI(TAG, "Persist boot=#%lu serial=%s flash=%uMB chip=v%u.%u reset=%s upgrades=%u dtc_active=%u dtc_stored=%u mil=%u",
             (unsigned long)st->life.boot_count,
             st->id.serial,
             (unsigned)st->id.flash_mb,
             (unsigned)st->id.chip_rev_major,
             (unsigned)st->id.chip_rev_minor,
             gw_reset_reason_name(reason),
             (unsigned)st->life.fw_upgrade_count,
             (unsigned)dstat.active_count,
             (unsigned)dstat.stored_count,
             (unsigned)dstat.mil_on);
    return ESP_OK;
}

esp_err_t exo_persist_nvs_save_id(gw_persist_state_t *st)
{
    gw_persist_seal_identity(&st->id);
    return write_blob_ab("id_a", "id_b", &st->id_next_slot, &st->id, sizeof(st->id));
}

esp_err_t exo_persist_nvs_save_life(gw_persist_state_t *st)
{
    gw_persist_seal_life(&st->life);
    return write_blob_ab("life_a", "life_b", &st->life_next_slot, &st->life, sizeof(st->life));
}

esp_err_t exo_persist_nvs_save_diag(gw_persist_state_t *st)
{
    gw_persist_seal_diag(&st->diag);
    return write_blob_ab("diag_a", "diag_b", &st->diag_next_slot, &st->diag, sizeof(st->diag));
}

esp_err_t exo_persist_nvs_save_cfg(gw_persist_state_t *st)
{
    gw_persist_seal_cfg(&st->cfg);
    return write_blob_ab("cfg_a", "cfg_b", &st->cfg_next_slot, &st->cfg, sizeof(st->cfg));
}

esp_err_t exo_persist_nvs_save_all(gw_persist_state_t *st)
{
    esp_err_t err = exo_persist_nvs_save_id(st);
    if (err == ESP_OK) err = exo_persist_nvs_save_life(st);
    if (err == ESP_OK) err = exo_persist_nvs_save_diag(st);
    if (err == ESP_OK) err = exo_persist_nvs_save_cfg(st);
    return err;
}
