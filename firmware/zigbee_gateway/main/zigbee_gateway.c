/*
 * SPDX-FileCopyrightText: 2021-2026 Espressif Systems (Shanghai) CO LTD
 * SPDX-License-Identifier: LicenseRef-Included
 *
 * Rebased from espressif/esp-zigbee-sdk v2.1.1 (1c634c9) examples/zigbee_gateway/main/zigbee_gateway.c
 * for EXO-ELEC ESP32_Router (dev/S3H2, Hardware V1.2 + W5500 Sub-Ethernet):
 *   - Forms Zigbee 3.0 Coordinator network over ESP32-H2 ot_rcp (with AUTO_UPDATE_RCP)
 *   - Registers ZCL client clusters for EFR32_Zigbee EP1..EP6 (0x0406, 0x000C, 0x0012, 0x0500 CIE)
 *   - Feeds OSI layers 30_network (zcl_efr32), 60_presentation (ws_json_codec), 75_core (test_harness)
 *   - Broadcasts live EFR32_Flutter WebSocket JSON on W5500 Ethernet / Wi-Fi port 8765
 */
#include <string.h>

#include "esp_check.h"
#include "esp_err.h"
#include "esp_eth.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "mdns.h"
#include "nvs_flash.h"
#include "protocol_examples_common.h"
#if CONFIG_ESP_COEX_SW_COEXIST_ENABLE
#include "esp_coexist.h"
#endif

#if CONFIG_AUTO_UPDATE_RCP
#include "zigbee_rcp.h"
#endif
#if CONFIG_OPENTHREAD_SPINEL_ONLY
#include "esp_radio_spinel.h"
#endif

#include "esp_zigbee.h"
#include "ezbee/zha.h"
#include "ezbee/zdo/zdo_bind_mgmt.h"
#include "ezbee/zdo/zdo_nwk_mgmt.h"
#include "ezbee/zcl/zcl_general_cmd.h"
#include "ezbee/zcl/cluster/analog_input_desc.h"
#include "ezbee/zcl/cluster/custom.h"
#include "ezbee/zcl/cluster/ias_zone.h"
#include "ezbee/zcl/cluster/multistate_input_desc.h"
#include "ezbee/zcl/cluster/occupancy_sensing_desc.h"
#include "ezbee/zcl/cluster/on_off.h"
#include "ezbee/zcl/cluster/on_off_desc.h"

#include "aws_iot_client.h"
#include "ble_setup_gatt.h"
#include "exo_board_io.h"
#include "exo_persist_nvs.h"
#include "exo_uart_bench.h"
#include "exo_ws_server.h"
#include "lan_plug_client.h"
#include "zigbee_gateway.h"

static const char *TAG = "EXO_ZB_GW";

static exo_gw_runtime_t s_rt;

exo_gw_runtime_t *exo_gw_get_runtime(void)
{
    return &s_rt;
}

uint32_t exo_gw_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000LL);
}

void exo_gw_publish_current_vitals(void)
{
    static uint8_t s_sync_seq = 0;
    char json_buf[1280];
    uint8_t sync_frame[EFR32_SYNC_FRAME_BYTES];
    size_t len = 0;
    bool have_sync = false;
    zcl_efr32_snapshot_t snap;
    edge_rule_fire_t fires[EDGE_RULES_MAX];
    size_t fire_count = 0u;
    uint8_t zb_dev_cnt = 0u;
    uint32_t now_ms = exo_gw_now_ms();
    int64_t t0 = esp_timer_get_time();

    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        zcl_efr32_snapshot(&s_rt.zcl, &snap);
        len = ws_codec_format_vitals_json(&s_rt.ws_codec, &snap, json_buf, sizeof(json_buf));
        have_sync = (zcl_efr32_pack_sync_frame(&snap, s_sync_seq++, sync_frame) == 0);
        fire_count = edge_rules_evaluate(&s_rt.rules, &snap, now_ms, fires, EDGE_RULES_MAX);
        for (size_t i = 0u; i < ZB_MESH_MAX_DEVICES; i++) {
            if (s_rt.mesh.devices[i].used) {
                zb_dev_cnt++;
            }
        }
        xSemaphoreGive(s_rt.lock);
    }
    gw_prof_record_us(GW_PROF_SLOT_WS_FORMAT, (uint32_t)(esp_timer_get_time() - t0));
    if (have_sync) {
        exo_usb_link_publish_sync_vitals(sync_frame);
    }
    if (len > 0) {
        int64_t t1 = esp_timer_get_time();
        exo_ws_server_broadcast_text(json_buf, len);
        int64_t t2 = esp_timer_get_time();
        gw_prof_record_us(GW_PROF_SLOT_WS_BROADCAST, (uint32_t)(t2 - t1));
        if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(20)) == pdTRUE) {
            zb_mesh_record_e2e_us(&s_rt.mesh, (uint32_t)(t2 - t0));
            xSemaphoreGive(s_rt.lock);
        }
        g_gw_debug_monitor.ws_tx_seq++;
        exo_board_io_pulse_activity();
    }
    for (size_t i = 0u; i < fire_count; i++) {
        uint8_t lan_slot = lan_plug_virt_short_to_slot(fires[i].target_short);
        ESP_LOGI(TAG, "Local rule #%u fired (%s -> 0x%04hx [%s] ep=%u %s)",
                 (unsigned)fires[i].rule_id,
                 edge_rules_trigger_name(fires[i].trigger),
                 fires[i].target_short,
                 (lan_slot > 0u) ? "wifi_lan" : "zigbee",
                 (unsigned)fires[i].target_ep,
                 edge_rules_action_name(fires[i].action));
        if (lan_slot > 0u) {
            (void)gw_lan_plug_cmd(lan_slot, fires[i].action);
        } else {
            (void)exo_gw_send_plug_onoff(fires[i].target_short, fires[i].target_ep, fires[i].action);
        }
    }
    aws_iot_client_publish_vitals(snap.occupied, snap.hr_bpm_x10, snap.rr_rpm_x10,
                                  snap.fall_alert, snap.bed_exit, zb_dev_cnt);
}

void exo_gw_raise_dtc(uint16_t code, uint16_t detail, bool critical)
{
    bool changed = false;
    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        uint16_t boot_mod = (uint16_t)(s_rt.persist.life.boot_count & 0xFFUL);
        changed = (gw_dtc_raise(s_rt.persist.diag.dtc_words, code, detail,
                                boot_mod, critical ? 1u : 0u) != 0u);
        if (changed) {
            (void)exo_persist_nvs_save_diag(&s_rt.persist);
        }
        xSemaphoreGive(s_rt.lock);
    }
}

void exo_gw_clear_dtc_active(uint16_t code)
{
    bool changed = false;
    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        changed = (gw_dtc_clear_active(s_rt.persist.diag.dtc_words, code) != 0u);
        if (changed) {
            (void)exo_persist_nvs_save_diag(&s_rt.persist);
        }
        xSemaphoreGive(s_rt.lock);
    }
}

esp_err_t exo_gw_clear_all_dtcs(void)
{
    esp_err_t err = ESP_FAIL;
    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(200)) == pdTRUE) {
        gw_dtc_clear_all(s_rt.persist.diag.dtc_words);
        err = exo_persist_nvs_save_diag(&s_rt.persist);
        xSemaphoreGive(s_rt.lock);
    }
    return err;
}

esp_err_t exo_gw_sync_utc(uint32_t unix_utc_s)
{
    esp_err_t err = ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(200)) == pdTRUE) {
        if (gw_persist_sync_utc(&s_rt.persist, unix_utc_s) != 0u) {
            err = exo_persist_nvs_save_life(&s_rt.persist);
        }
        xSemaphoreGive(s_rt.lock);
    }
    return err;
}

esp_err_t exo_gw_save_persist(void)
{
    esp_err_t err = ESP_FAIL;
    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(200)) == pdTRUE) {
        err = exo_persist_nvs_save_all(&s_rt.persist);
        xSemaphoreGive(s_rt.lock);
    }
    return err;
}

void exo_gw_clean_reboot(void)
{
    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(200)) == pdTRUE) {
        gw_persist_mark_clean_shutdown(&s_rt.persist, exo_gw_now_ms() / 1000UL);
        (void)exo_persist_nvs_save_life(&s_rt.persist);
        xSemaphoreGive(s_rt.lock);
    }
    ESP_LOGI(TAG, "Clean shutdown persisted; rebooting ESP32-S3...");
    vTaskDelay(pdMS_TO_TICKS(150));
    esp_restart();
}

size_t exo_gw_format_info_json(char *out, size_t cap)
{
    size_t len = 0;
    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        len = gw_persist_format_info_json(&s_rt.persist, exo_gw_now_ms() / 1000UL, out, cap);
        xSemaphoreGive(s_rt.lock);
    }
    return len;
}

size_t exo_gw_format_diag_json(char *out, size_t cap)
{
    size_t len = 0;
    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        len = gw_persist_format_diag_json(&s_rt.persist, out, cap);
        xSemaphoreGive(s_rt.lock);
    }
    return len;
}

size_t exo_gw_format_debug_json(char *out, size_t cap)
{
    gw_debug_monitor_t mon;
    uint32_t prof_l[GW_PROF_SLOTS];
    uint32_t prof_m[GW_PROF_SLOTS];

    if (gw_debug_monitor_read_coherent(&mon, 8u) == 0u) {
        return 0;
    }
    for (uint16_t i = 0; i < GW_PROF_SLOTS; i++) {
        prof_l[i] = g_gw_prof_last_us[i];
        prof_m[i] = g_gw_prof_max_us[i];
    }
    return gw_persist_format_debug_json(&mon, prof_l, prof_m, out, cap);
}

esp_err_t exo_gw_open_permit_join(uint8_t seconds)
{
    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        efr32_test_harness_on_permit_join(&s_rt.test_harness, exo_gw_now_ms());
        xSemaphoreGive(s_rt.lock);
    }
    esp_zigbee_lock_acquire(portMAX_DELAY);
    ezb_err_t err = ezb_bdb_open_network(seconds);
    esp_zigbee_lock_release();
    if (err == EZB_ERR_NONE) {
        exo_board_io_notify_permit_join(seconds);
    }
    return (err == EZB_ERR_NONE) ? ESP_OK : ESP_FAIL;
}

esp_err_t exo_gw_send_plug_onoff(uint16_t short_addr, uint8_t dst_ep, uint8_t cmd)
{
    if ((short_addr == 0u) || (dst_ep == 0u) || (cmd > 2u)) {
        return ESP_ERR_INVALID_ARG;
    }
    ezb_zcl_on_off_cmd_t req;
    memset(&req, 0, sizeof(req));
    req.cmd_ctrl.dst_addr.addr_mode = EZB_ADDR_MODE_SHORT;
    req.cmd_ctrl.dst_addr.u.short_addr = short_addr;
    req.cmd_ctrl.dst_ep = dst_ep;
    req.cmd_ctrl.src_ep = ESP_ZIGBEE_CUSTOM_GATEWAY_EP_ID;

    esp_zigbee_lock_acquire(portMAX_DELAY);
    ezb_err_t err;
    if (cmd == 0u) {
        err = ezb_zcl_on_off_off_cmd_req(&req);
    } else if (cmd == 1u) {
        err = ezb_zcl_on_off_on_cmd_req(&req);
    } else {
        err = ezb_zcl_on_off_toggle_cmd_req(&req);
    }
    esp_zigbee_lock_release();
    ESP_LOGI(TAG, "Zigbee On/Off (0x0006) cmd=%u -> 0x%04hx ep=%u (err=0x%x)",
             (unsigned)cmd, short_addr, (unsigned)dst_ep, (unsigned)err);
    return (err == EZB_ERR_NONE) ? ESP_OK : ESP_FAIL;
}

static esp_err_t send_exo_mfg_cmd(uint16_t short_addr, uint8_t cmd_id,
                                  const uint8_t *payload, uint16_t len)
{
    if ((short_addr == 0u) || (payload == NULL) || (len == 0u) || (len > ZCL_EXO_ZONE_CLI_MAX_BYTES)) {
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t buf[ZCL_EXO_ZONE_CLI_MAX_BYTES];
    memcpy(buf, payload, len);

    ezb_zcl_custom_cluster_cmd_t req;
    memset(&req, 0, sizeof(req));
    req.cmd_ctrl.dst_addr.addr_mode = EZB_ADDR_MODE_SHORT;
    req.cmd_ctrl.dst_addr.u.short_addr = short_addr;
    req.cmd_ctrl.dst_ep = ZCL_EXO_MFG_ENDPOINT;
    req.cmd_ctrl.src_ep = ESP_ZIGBEE_CUSTOM_GATEWAY_EP_ID;
    req.cmd_ctrl.cluster_id = ZCL_EXO_MFG_CLUSTER_ID;
    req.cmd_ctrl.manuf_code = ZCL_EXO_MFG_CODE;
    req.cmd_ctrl.fc.manuf_specific = 1u;
    req.cmd_ctrl.fc.direction = 0u; /* Client -> Server */
    req.cmd_ctrl.fc.dis_default_rsp = 1u;
    req.cmd_id = cmd_id;
    req.data_length = len;
    req.data = buf;

    esp_zigbee_lock_acquire(portMAX_DELAY);
    ezb_err_t err = ezb_zcl_custom_cluster_cmd_req(&req);
    esp_zigbee_lock_release();
    return (err == EZB_ERR_NONE) ? ESP_OK : ESP_FAIL;
}

esp_err_t exo_gw_send_exo_zone_cli(uint16_t short_addr, const char *ascii_line)
{
    uint8_t buf[ZCL_EXO_ZONE_CLI_MAX_BYTES];
    size_t len = zcl_exo_pack_zone_cli(ascii_line, buf, sizeof(buf));
    if (len == 0u) {
        return ESP_ERR_INVALID_ARG;
    }
    return send_exo_mfg_cmd(short_addr, ZCL_EXO_CMD_ZONE_CLI_REQ, buf, (uint16_t)len);
}

esp_err_t exo_gw_send_exo_ir_tx(uint16_t short_addr, const zcl_exo_ir_tx_t *ir)
{
    uint8_t buf[ZCL_EXO_IR_TX_BYTES];
    if (zcl_exo_pack_ir_tx(ir, buf) != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    return send_exo_mfg_cmd(short_addr, ZCL_EXO_CMD_IR_TX, buf, ZCL_EXO_IR_TX_BYTES);
}

/* ========================= v0.5.0 Mesh Topology, RF/WS Latency & Edge Rules ========================= */

static void lqi_req_cb(const ezb_zdo_nwk_mgmt_lqi_req_result_t *result, void *user_ctx)
{
    uint16_t src_short = (uint16_t)(uintptr_t)user_ctx;
    if ((result == NULL) || (result->error != EZB_ERR_NONE) || (result->rsp == NULL)) {
        ESP_LOGW(TAG, "ZDO Mgmt_Lqi_req from 0x%04hx failed", src_short);
        return;
    }
    const ezb_zdp_nwk_mgmt_lqi_rsp_field_t *rsp = result->rsp;
    uint32_t now_ms = exo_gw_now_ms();
    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        for (uint8_t i = 0u; i < rsp->neighbor_table_list_count; i++) {
            const ezb_zdp_nwk_mgmt_lqi_neighbor_table_entry_t *e = &rsp->neighbor_table_list[i];
            uint8_t role = (e->device_type == 0u) ? ZB_ROLE_COORDINATOR :
                           (e->device_type == 1u) ? ZB_ROLE_ROUTER : ZB_ROLE_END_DEVICE;
            (void)zb_mesh_upsert_device(&s_rt.mesh, e->nwk_addr, e->extended_addr.u8, role,
                                        (role == ZB_ROLE_ROUTER) ? ZB_DEV_REPEATER : ZB_DEV_GENERIC,
                                        NULL, now_ms);
            (void)zb_mesh_upsert_neighbor(&s_rt.mesh, src_short, e->nwk_addr, e->lqa,
                                          e->device_depth, e->affinity,
                                          e->rx_on_when_idle, e->permit_joining);
        }
        xSemaphoreGive(s_rt.lock);
    }
    ESP_LOGI(TAG, "ZDO LQI scan 0x%04hx: %u/%u neighbors",
             src_short, (unsigned)rsp->neighbor_table_list_count, (unsigned)rsp->neighbor_table_entries);
}

size_t gw_mesh_format_json(char *out, size_t cap)
{
    size_t n = 0u;
    uint32_t now_ms = exo_gw_now_ms();
    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        n = zb_mesh_format_json(&s_rt.mesh, s_rt.pan_id, s_rt.channel, now_ms, out, cap);
        xSemaphoreGive(s_rt.lock);
    }
    return n;
}

esp_err_t gw_mesh_rf_ping(uint16_t target_short, uint8_t dst_ep)
{
    if (!s_rt.network_formed || (target_short == 0x0000u)) {
        return ESP_ERR_INVALID_STATE;
    }
    uint16_t attr_id = EZB_ZCL_ATTR_BASIC_ZCL_VERSION_ID;
    ezb_zcl_read_attr_cmd_t req;
    memset(&req, 0, sizeof(req));
    req.cmd_ctrl.dst_addr.addr_mode = EZB_ADDR_MODE_SHORT;
    req.cmd_ctrl.dst_addr.u.short_addr = target_short;
    req.cmd_ctrl.dst_ep = (dst_ep > 0u) ? dst_ep : 1u;
    req.cmd_ctrl.src_ep = ESP_ZIGBEE_CUSTOM_GATEWAY_EP_ID;
    req.cmd_ctrl.cluster_id = EZB_ZCL_CLUSTER_ID_BASIC;
    req.cmd_ctrl.fc.direction = 0u;
    req.payload.attr_number = 1u;
    req.payload.attr_field = &attr_id;

    uint32_t now_ms = exo_gw_now_ms();
    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        zb_mesh_mark_ping_sent(&s_rt.mesh, target_short, now_ms);
        xSemaphoreGive(s_rt.lock);
    }
    esp_zigbee_lock_acquire(portMAX_DELAY);
    ezb_err_t err = ezb_zcl_read_attr_cmd_req(&req);
    esp_zigbee_lock_release();
    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        zb_mesh_on_tx(&s_rt.mesh, target_short, (err == EZB_ERR_NONE) ? 1u : 0u);
        xSemaphoreGive(s_rt.lock);
    }
    return (err == EZB_ERR_NONE) ? ESP_OK : ESP_FAIL;
}

esp_err_t gw_mesh_scan(uint16_t target_short)
{
    if (!s_rt.network_formed) {
        return ESP_ERR_INVALID_STATE;
    }
    uint32_t now_ms = exo_gw_now_ms();
    uint16_t ping_list[ZB_MESH_MAX_DEVICES];
    size_t ping_cnt = 0u;

    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        if (target_short == 0x0000u) {
            zb_mesh_begin_scan(&s_rt.mesh, now_ms);
        }
        for (size_t i = 0u; i < ZB_MESH_MAX_DEVICES; i++) {
            const zb_mesh_device_t *d = &s_rt.mesh.devices[i];
            if (d->used && d->online && (d->short_addr != 0x0000u)) {
                ping_list[ping_cnt++] = d->short_addr;
            }
        }
        xSemaphoreGive(s_rt.lock);
    }

    ezb_zdo_nwk_mgmt_lqi_req_t lqi_req;
    memset(&lqi_req, 0, sizeof(lqi_req));
    lqi_req.dst_nwk_addr = target_short;
    lqi_req.field.start_index = 0u;
    lqi_req.cb = lqi_req_cb;
    lqi_req.user_ctx = (void *)(uintptr_t)target_short;

    esp_zigbee_lock_acquire(portMAX_DELAY);
    ezb_err_t err = ezb_zdo_nwk_mgmt_lqi_req(&lqi_req);
    esp_zigbee_lock_release();

    for (size_t i = 0u; i < ping_cnt; i++) {
        (void)gw_mesh_rf_ping(ping_list[i], 1u);
    }
    return (err == EZB_ERR_NONE) ? ESP_OK : ESP_FAIL;
}

void gw_mesh_record_ws_rtt(uint16_t rtt_ms)
{
    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        zb_mesh_record_ws_rtt(&s_rt.mesh, rtt_ms);
        xSemaphoreGive(s_rt.lock);
    }
}

size_t gw_rules_format_json(char *out, size_t cap)
{
    size_t n = 0u;
    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        n = edge_rules_format_json(&s_rt.rules, out, cap);
        xSemaphoreGive(s_rt.lock);
    }
    return n;
}

uint8_t gw_rule_add(uint8_t trigger, uint16_t target_short, uint8_t target_ep, uint8_t action, uint8_t cooldown_s)
{
    uint8_t id = 0u;
    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        id = edge_rules_add(&s_rt.rules, trigger, target_short, target_ep, action, cooldown_s);
        xSemaphoreGive(s_rt.lock);
    }
    return id;
}

esp_err_t gw_rule_set_enabled(uint8_t rule_id, bool enabled)
{
    int rc = -1;
    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        rc = edge_rules_set_enabled(&s_rt.rules, rule_id, enabled ? 1u : 0u);
        xSemaphoreGive(s_rt.lock);
    }
    return (rc == 0) ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t gw_rule_delete(uint8_t rule_id)
{
    int rc = -1;
    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        rc = edge_rules_delete(&s_rt.rules, rule_id);
        xSemaphoreGive(s_rt.lock);
    }
    return (rc == 0) ? ESP_OK : ESP_ERR_NOT_FOUND;
}

static void stale_check_timer_cb(void *arg)
{
    (void)arg;
    int64_t t0 = esp_timer_get_time();
    uint32_t now_ms = exo_gw_now_ms();
    bool became_stale = false;
    zcl_efr32_snapshot_t snap;
    gw_dtc_status_t dstat;

    memset(&snap, 0, sizeof(snap));
    memset(&dstat, 0, sizeof(dstat));
    gw_debug_monitor_count_loop();

    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        became_stale = (zcl_efr32_tick(&s_rt.zcl, now_ms) != 0u);
        (void)zb_mesh_tick_stale(&s_rt.mesh, now_ms);
        zcl_efr32_snapshot(&s_rt.zcl, &snap);
        gw_dtc_get_status(s_rt.persist.diag.dtc_words, &dstat);

        gw_debug_monitor_begin();
        g_gw_debug_monitor.zcl_rx_seq          = s_rt.zcl.reports_ok;
        g_gw_debug_monitor.uart_rx_seq         = s_rt.uart_mux.sync_frames_ok + s_rt.uart_mux.hf_frames_ok;
        g_gw_debug_monitor.pub_tick_ms         = now_ms;
        g_gw_debug_monitor.free_heap_bytes     = (uint32_t)esp_get_free_heap_size();
        g_gw_debug_monitor.min_free_heap_bytes = (uint32_t)esp_get_minimum_free_heap_size();
        g_gw_debug_monitor.zb_pan_id           = s_rt.pan_id;
        g_gw_debug_monitor.efr32_short_addr    = s_rt.last_efr32_short;
        g_gw_debug_monitor.dtc_active_mask     = dstat.active_mask;
        g_gw_debug_monitor.dtc_latched_mask    = dstat.latched_mask;
        g_gw_debug_monitor.hr_bpm_x10          = snap.hr_bpm_x10;
        g_gw_debug_monitor.rr_rpm_x10          = snap.rr_rpm_x10;
        g_gw_debug_monitor.zb_formed           = s_rt.network_formed ? 1u : 0u;
        g_gw_debug_monitor.zb_channel          = s_rt.channel;
        g_gw_debug_monitor.rcp_ready           = s_rt.rcp_ready ? 1u : 0u;
        g_gw_debug_monitor.eth_link_up         = s_rt.eth_link_up ? 1u : 0u;
        g_gw_debug_monitor.wifi_link_up        = s_rt.wifi_link_up ? 1u : 0u;
        g_gw_debug_monitor.ws_clients          = exo_ws_server_client_count();
        g_gw_debug_monitor.efr32_occupied      = snap.occupied;
        g_gw_debug_monitor.efr32_quality       = snap.signal_quality;
        g_gw_debug_monitor.efr32_lqi           = snap.lqi;
        g_gw_debug_monitor.efr32_rssi_dbm      = snap.rssi_dbm;
        g_gw_debug_monitor.dtc_mil_on          = (uint8_t)dstat.mil_on;
        gw_debug_monitor_end();

        xSemaphoreGive(s_rt.lock);
    }
    if (became_stale) {
        exo_gw_raise_dtc(GW_DTC_EFR32_LINK_STALE, 65u, false);
        ESP_LOGW(TAG, "EFR32 link stale (>65 s): broadcasting fail-closed UNKNOWN snapshot");
        exo_gw_publish_current_vitals();
    }
    exo_usb_link_publish_telemetry_1hz();
    gw_prof_record_us(GW_PROF_SLOT_LOOP_TICK, (uint32_t)(esp_timer_get_time() - t0));
}

static bool s_wifi_inited = false;
static bool s_ws_started = false;

static void on_got_ip_event(void *arg, esp_event_base_t base, int32_t event_id, void *event_data)
{
    (void)arg;
    (void)base;
    ip_event_got_ip_t *ev = (ip_event_got_ip_t *)event_data;
    ESP_LOGI(TAG, "Got IPv4: " IPSTR " (gw=" IPSTR ")",
             IP2STR(&ev->ip_info.ip), IP2STR(&ev->ip_info.gw));
    if (event_id == IP_EVENT_ETH_GOT_IP) {
        s_rt.eth_link_up = true;
        exo_gw_clear_dtc_active(GW_DTC_ETH_W5500_LINK_DOWN);
    } else if (event_id == IP_EVENT_STA_GOT_IP) {
        s_rt.wifi_link_up = true;
        exo_gw_clear_dtc_active(GW_DTC_WIFI_STA_DISCONNECT);
    }
    if (!s_ws_started) {
        if (exo_ws_server_start(CONFIG_EXO_WS_SERVER_PORT) == ESP_OK) {
            s_ws_started = true;
        }
    }
    char ip_str[20];
    snprintf(ip_str, sizeof(ip_str), IPSTR, IP2STR(&ev->ip_info.ip));
    aws_iot_client_on_ip_ready(ip_str);
    gw_ble_setup_notify_status();
}

static void on_eth_event(void *arg, esp_event_base_t base, int32_t event_id, void *event_data)
{
    (void)arg;
    (void)base;
    esp_eth_handle_t eth_handle = *(esp_eth_handle_t *)event_data;
    if (event_id == ETHERNET_EVENT_CONNECTED) {
        eth_speed_t speed = ETH_SPEED_10M;
        eth_duplex_t duplex = ETH_DUPLEX_HALF;
        (void)esp_eth_ioctl(eth_handle, ETH_CMD_G_SPEED, &speed);
        (void)esp_eth_ioctl(eth_handle, ETH_CMD_G_DUPLEX_MODE, &duplex);
        s_rt.eth_phy_link_up = true;
        s_rt.eth_speed_mbps = (speed == ETH_SPEED_100M) ? 100u : 10u;
        s_rt.eth_full_duplex = (duplex == ETH_DUPLEX_FULL);
        ESP_LOGI(TAG, "W5500 LAN PHY Link UP (%u Mbps %s-duplex) — awaiting DHCP IPv4",
                 (unsigned)s_rt.eth_speed_mbps, s_rt.eth_full_duplex ? "full" : "half");
    } else if (event_id == ETHERNET_EVENT_DISCONNECTED) {
        s_rt.eth_phy_link_up = false;
        s_rt.eth_link_up = false;
        s_rt.eth_speed_mbps = 0u;
        exo_gw_raise_dtc(GW_DTC_ETH_W5500_LINK_DOWN, 0u, false);
        ESP_LOGW(TAG, "W5500 LAN PHY Link DOWN (check RJ45 cable & PMODE DIP switches all OFF)");
    } else if (event_id == ETHERNET_EVENT_START) {
        ESP_LOGI(TAG, "W5500 Ethernet MAC+PHY started (SPI2 SCLK=21 MOSI=45 MISO=38 CS=41 INT=39 RST=40)");
    } else if (event_id == ETHERNET_EVENT_STOP) {
        s_rt.eth_phy_link_up = false;
        s_rt.eth_link_up = false;
    }
}

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t event_id, void *event_data)
{
    (void)arg;
    (void)base;
    if (event_id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *ev = (wifi_event_sta_disconnected_t *)event_data;
        s_rt.wifi_link_up = false;
        exo_gw_raise_dtc(GW_DTC_WIFI_STA_DISCONNECT, (uint16_t)ev->reason, false);
        ESP_LOGW(TAG, "Wi-Fi STA disconnected (reason=%u; for iPhone hotspot enable Maximize Compatibility for 2.4 GHz)",
                 (unsigned)ev->reason);
    } else if (event_id == WIFI_EVENT_STA_CONNECTED) {
        ESP_LOGI(TAG, "Wi-Fi STA associated with AP, awaiting DHCP...");
    }
}

static esp_err_t wifi_ensure_started(void)
{
    if (!s_wifi_inited) {
        if (esp_netif_get_handle_from_ifkey("WIFI_STA_DEF") == NULL) {
            esp_netif_create_default_wifi_sta();
        }
        wifi_mode_t cur_mode;
        if (esp_wifi_get_mode(&cur_mode) != ESP_OK) {
            wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
            ESP_RETURN_ON_ERROR(esp_wifi_init(&init_cfg), TAG, "esp_wifi_init failed");
            ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_FLASH), TAG, "wifi storage failed");
            ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "wifi mode failed");
            ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "wifi start failed");
        }
        s_wifi_inited = true;
    }
    return ESP_OK;
}

esp_err_t exo_gw_wifi_connect(const char *ssid, const char *password)
{
    if ((ssid == NULL) || (ssid[0] == '\0')) {
        return ESP_ERR_INVALID_ARG;
    }
    ESP_RETURN_ON_ERROR(wifi_ensure_started(), TAG, "wifi init failed");

    wifi_config_t wcfg;
    memset(&wcfg, 0, sizeof(wcfg));
    strncpy((char *)wcfg.sta.ssid, ssid, sizeof(wcfg.sta.ssid) - 1);
    if ((password != NULL) && (password[0] != '\0')) {
        strncpy((char *)wcfg.sta.password, password, sizeof(wcfg.sta.password) - 1);
        wcfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
        wcfg.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    } else {
        wcfg.sta.threshold.authmode = WIFI_AUTH_OPEN;
    }
    (void)esp_wifi_disconnect();
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &wcfg), TAG, "wifi set_config failed");
    ESP_RETURN_ON_ERROR(esp_wifi_connect(), TAG, "wifi connect failed");
    ESP_LOGI(TAG, "Connecting Wi-Fi STA to SSID '%s' (persisted in NVS)...", ssid);
    return ESP_OK;
}

esp_err_t exo_gw_wifi_clear(void)
{
    ESP_RETURN_ON_ERROR(wifi_ensure_started(), TAG, "wifi init failed");
    wifi_config_t empty_cfg;
    memset(&empty_cfg, 0, sizeof(empty_cfg));
    (void)esp_wifi_disconnect();
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &empty_cfg), TAG, "wifi clear failed");
    s_rt.wifi_link_up = false;
    ESP_LOGI(TAG, "Cleared persisted Wi-Fi STA credentials from NVS");
    return ESP_OK;
}

static void wifi_autoconnect_stored_if_present(void)
{
    if (wifi_ensure_started() != ESP_OK) {
        return;
    }
    wifi_config_t stored;
    memset(&stored, 0, sizeof(stored));
    if ((esp_wifi_get_config(WIFI_IF_STA, &stored) == ESP_OK) && (stored.sta.ssid[0] != '\0')) {
        ESP_LOGI(TAG, "Auto-reconnecting persisted Wi-Fi STA '%s' from NVS...",
                 (const char *)stored.sta.ssid);
        (void)esp_wifi_connect();
    }
}

static void net_backbone_task(void *pvParameters)
{
    (void)pvParameters;
    ESP_LOGI(TAG, "Starting Ethernet/Wi-Fi backbone (non-blocking w.r.t. Zigbee, BLE & USB2 CLI)...");
    if (example_connect() == ESP_OK) {
        ESP_LOGI(TAG, "Backbone network connected");
        if (!s_ws_started) {
            if (exo_ws_server_start(CONFIG_EXO_WS_SERVER_PORT) == ESP_OK) {
                s_ws_started = true;
            }
        }
    } else {
        ESP_LOGW(TAG, "Ethernet/default backbone idle; checking NVS Wi-Fi STA credentials...");
    }
    wifi_autoconnect_stored_if_present();
    vTaskDelete(NULL);
}

static esp_err_t exo_init_netif_async(void)
{
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "Failed to initialize network interface");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "Failed to create event loop");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &on_got_ip_event, NULL),
                        TAG, "Failed to register STA IP handler");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, &on_got_ip_event, NULL),
                        TAG, "Failed to register ETH IP handler");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID, &on_eth_event, NULL),
                        TAG, "Failed to register ETH PHY handler");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &on_wifi_event, NULL),
                        TAG, "Failed to register Wi-Fi event handler");

#if CONFIG_ESP_COEX_SW_COEXIST_ENABLE && SOC_IEEE802154_SUPPORTED
    esp_coex_wifi_i154_enable();
#endif

    ESP_ERROR_CHECK(mdns_init());
    ESP_ERROR_CHECK(mdns_hostname_set(gw_mdns_hostname()));
    ESP_ERROR_CHECK(mdns_instance_name_set("Smart Hub V1.2"));
    {
        mdns_txt_item_t txt[] = {
            { "fw",     ESP32_ROUTER_FW_VER_STR },
            { "xy",     "0.6" },
            { "ws",     "/vitals" },
            { "hw",     ESP32_ROUTER_HW_REV_STR },
            { "id",     gw_device_id() },
            { "serial", s_rt.persist.id.serial },
        };
        (void)mdns_service_add("Smart Hub", "_zigbee-gw", "_tcp",
                               CONFIG_EXO_WS_SERVER_PORT, txt, sizeof(txt) / sizeof(txt[0]));
        (void)mdns_service_add("Smart Hub HTTP", "_http", "_tcp",
                               CONFIG_EXO_WS_SERVER_PORT, txt, sizeof(txt) / sizeof(txt[0]));
    }

    /* Start WebSocket/REST server immediately and bring up Ethernet/Wi-Fi asynchronously
     * so unplugging the LAN cable never blocks Zigbee or USB2 console bring-up. */
    if (exo_ws_server_start(CONFIG_EXO_WS_SERVER_PORT) == ESP_OK) {
        s_ws_started = true;
    }
    xTaskCreate(net_backbone_task, "net_backbone", 4096, NULL, 4, NULL);
    return ESP_OK;
}

static void bind_req_cb(const ezb_zdp_bind_req_result_t *result, void *user_ctx)
{
    uint16_t cluster_id = (uint16_t)(uintptr_t)user_ctx;
    if ((result != NULL) && (result->error == EZB_ERR_NONE) && (result->rsp != NULL)) {
        ESP_LOGI(TAG, "ZDO Bind cluster 0x%04x -> status=0x%02x",
                 (unsigned)cluster_id, (unsigned)result->rsp->status);
    } else {
        ESP_LOGW(TAG, "ZDO Bind cluster 0x%04x failed", (unsigned)cluster_id);
    }
}

/* Automatic Zigbee 3.0 interview for newly joined EFR32_Zigbee router:
 *   1) Bind EP1..EP6 server clusters to our Coordinator EP10 so SiSDK zigbee_reporting has a destination
 *   2) Send ZCL Configure Reporting (0x06) for all 7 attributes (max_interval=30 s < 65 s stale guard),
 *      since EFR32_Zigbee zcl_config.zap ships with an empty default reporting table
 *   3) Write our Coordinator IEEE address to EFR32 EP5 IAS_CIE_Address (0x0010) for unsolicited fall alerts */
static void interview_joined_efr32(uint16_t short_addr, const ezb_extaddr_t *dev_ieee)
{
    static const struct {
        uint8_t  src_ep;
        uint16_t cluster_id;
        uint16_t attr_id;
        uint8_t  attr_type;
        uint16_t min_s;
        uint16_t max_s;
        float    delta_f;
        uint16_t delta_u16;
    } k_subs[] = {
        { ZCL_EFR32_EP_OCCUPANCY_HR,   ZCL_EFR32_CLUSTER_OCCUPANCY,  ZCL_EFR32_ATTR_OCCUPANCY,        EZB_ZCL_ATTR_TYPE_MAP8,   0u, 30u, 0.0f, 0u },
        { ZCL_EFR32_EP_OCCUPANCY_HR,   ZCL_EFR32_CLUSTER_ANALOG_IN,  ZCL_EFR32_ATTR_PRESENT_VALUE,    EZB_ZCL_ATTR_TYPE_SINGLE, 1u, 30u, 0.5f, 0u },
        { ZCL_EFR32_EP_RESPIRATION,    ZCL_EFR32_CLUSTER_ANALOG_IN,  ZCL_EFR32_ATTR_PRESENT_VALUE,    EZB_ZCL_ATTR_TYPE_SINGLE, 1u, 30u, 0.5f, 0u },
        { ZCL_EFR32_EP_SIGNAL_QUALITY, ZCL_EFR32_CLUSTER_ANALOG_IN,  ZCL_EFR32_ATTR_PRESENT_VALUE,    EZB_ZCL_ATTR_TYPE_SINGLE, 2u, 30u, 5.0f, 0u },
        { ZCL_EFR32_EP_SLEEP_STATE,    ZCL_EFR32_CLUSTER_MULTISTATE, ZCL_EFR32_ATTR_PRESENT_VALUE,    EZB_ZCL_ATTR_TYPE_UINT16, 1u, 30u, 0.0f, 1u },
        { ZCL_EFR32_EP_SAFETY_IAS,     ZCL_EFR32_CLUSTER_IAS_ZONE,   ZCL_EFR32_ATTR_IAS_STATUS,       EZB_ZCL_ATTR_TYPE_MAP16,  0u, 30u, 0.0f, 0u },
        { ZCL_EFR32_EP_AWAKE_STAGE,    ZCL_EFR32_CLUSTER_MULTISTATE, ZCL_EFR32_ATTR_PRESENT_VALUE,    EZB_ZCL_ATTR_TYPE_UINT16, 1u, 30u, 0.0f, 1u },
    };

    ezb_extaddr_t coord_ieee;
    ezb_nwk_get_extended_address(&coord_ieee);

    for (size_t i = 0; i < (sizeof(k_subs) / sizeof(k_subs[0])); i++) {
        ezb_zdo_bind_req_t req;
        memset(&req, 0, sizeof(req));
        req.dst_nwk_addr = short_addr;
        req.field.src_addr = *dev_ieee;
        req.field.src_ep = k_subs[i].src_ep;
        req.field.cluster_id = k_subs[i].cluster_id;
        req.field.dst_addr_mode = 0x03u; /* 64-bit extended IEEE destination */
        req.field.dst_addr.extended_addr = coord_ieee;
        req.field.dst_ep = ESP_ZIGBEE_CUSTOM_GATEWAY_EP_ID;
        req.cb = bind_req_cb;
        req.user_ctx = (void *)(uintptr_t)k_subs[i].cluster_id;
        (void)ezb_zdo_bind_req(&req);

        ezb_zcl_config_report_record_t rec;
        memset(&rec, 0, sizeof(rec));
        rec.direction = EZB_ZCL_REPORTING_SEND;
        rec.attr_id = k_subs[i].attr_id;
        rec.client.attr_type = k_subs[i].attr_type;
        rec.client.min_interval = k_subs[i].min_s;
        rec.client.max_interval = k_subs[i].max_s;
        if (k_subs[i].attr_type == EZB_ZCL_ATTR_TYPE_SINGLE) {
            rec.client.reportable_change.f32 = k_subs[i].delta_f;
        } else if (k_subs[i].attr_type == EZB_ZCL_ATTR_TYPE_UINT16) {
            rec.client.reportable_change.u16 = k_subs[i].delta_u16;
        }

        ezb_zcl_config_report_cmd_t cfg_cmd;
        memset(&cfg_cmd, 0, sizeof(cfg_cmd));
        cfg_cmd.cmd_ctrl.dst_addr.addr_mode = EZB_ADDR_MODE_SHORT;
        cfg_cmd.cmd_ctrl.dst_addr.u.short_addr = short_addr;
        cfg_cmd.cmd_ctrl.dst_ep = k_subs[i].src_ep;
        cfg_cmd.cmd_ctrl.src_ep = ESP_ZIGBEE_CUSTOM_GATEWAY_EP_ID;
        cfg_cmd.cmd_ctrl.cluster_id = k_subs[i].cluster_id;
        cfg_cmd.payload.record_number = 1u;
        cfg_cmd.payload.record_field = &rec;
        (void)ezb_zcl_config_report_cmd_req(&cfg_cmd);
    }

    /* Write Coordinator IEEE into EP5 IAS Zone attr 0x0010 (IAS_CIE_Address) */
    ezb_zcl_attribute_t cie_attr;
    memset(&cie_attr, 0, sizeof(cie_attr));
    cie_attr.id = 0x0010u;
    cie_attr.data.type = EZB_ZCL_ATTR_TYPE_EUI64;
    cie_attr.data.size = sizeof(coord_ieee);
    cie_attr.data.value = &coord_ieee;

    ezb_zcl_write_attr_cmd_t write_cmd;
    memset(&write_cmd, 0, sizeof(write_cmd));
    write_cmd.cmd_ctrl.dst_addr.addr_mode = EZB_ADDR_MODE_SHORT;
    write_cmd.cmd_ctrl.dst_addr.u.short_addr = short_addr;
    write_cmd.cmd_ctrl.dst_ep = ZCL_EFR32_EP_SAFETY_IAS;
    write_cmd.cmd_ctrl.src_ep = ESP_ZIGBEE_CUSTOM_GATEWAY_EP_ID;
    write_cmd.cmd_ctrl.cluster_id = ZCL_EFR32_CLUSTER_IAS_ZONE;
    write_cmd.payload.attr_number = 1u;
    write_cmd.payload.attr_field = &cie_attr;
    (void)ezb_zcl_write_attr_cmd_req(&write_cmd);

    /* Bind EXO Vendor Cluster 0xFC00 (EP1) -> Coordinator EP10 */
    ezb_zdo_bind_req_t exo_bind;
    memset(&exo_bind, 0, sizeof(exo_bind));
    exo_bind.dst_nwk_addr = short_addr;
    exo_bind.field.src_addr = *dev_ieee;
    exo_bind.field.src_ep = ZCL_EXO_MFG_ENDPOINT;
    exo_bind.field.cluster_id = ZCL_EXO_MFG_CLUSTER_ID;
    exo_bind.field.dst_addr_mode = 0x03u;
    exo_bind.field.dst_addr.extended_addr = coord_ieee;
    exo_bind.field.dst_ep = ESP_ZIGBEE_CUSTOM_GATEWAY_EP_ID;
    exo_bind.cb = bind_req_cb;
    exo_bind.user_ctx = (void *)(uintptr_t)ZCL_EXO_MFG_CLUSTER_ID;
    (void)ezb_zdo_bind_req(&exo_bind);

    ESP_LOGI(TAG, "Queued 8 ZDO binds (EP1-6 + 0xFC00) + 7 Configure Reporting + IAS CIE write for EFR32 node 0x%04hx", short_addr);
}

static bool esp_zigbee_app_signal_handler(const ezb_app_signal_t *app_signal)
{
    ezb_app_signal_type_t signal_type = ezb_app_signal_get_type(app_signal);

    switch (signal_type) {
    case EZB_ZDO_SIGNAL_SKIP_STARTUP:
        ESP_LOGI(TAG, "Initialize Zigbee 3.0 stack");
        ezb_bdb_start_top_level_commissioning(EZB_BDB_MODE_INITIALIZATION);
        break;
    case EZB_BDB_SIGNAL_DEVICE_FIRST_START:
    case EZB_BDB_SIGNAL_DEVICE_REBOOT: {
        ezb_bdb_comm_status_t status = *((ezb_bdb_comm_status_t *)ezb_app_signal_get_params(app_signal));
        if (status == EZB_BDB_STATUS_SUCCESS) {
            if (ezb_bdb_is_factory_new()) {
                ESP_ERROR_CHECK(ezb_bdb_start_top_level_commissioning(EZB_BDB_MODE_NETWORK_FORMATION));
            } else {
                ezb_bdb_open_network(180);
                ezb_extaddr_t self_ieee;
                memset(&self_ieee, 0, sizeof(self_ieee));
                ezb_nwk_get_extended_address(&self_ieee);
                if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
                    s_rt.pan_id = ezb_nwk_get_panid();
                    s_rt.channel = ezb_nwk_get_current_channel();
                    s_rt.network_formed = true;
                    (void)zb_mesh_upsert_device(&s_rt.mesh, 0x0000u, self_ieee.u8,
                                                ZB_ROLE_COORDINATOR, ZB_DEV_GENERIC,
                                                "Coordinator-S3H2", exo_gw_now_ms());
                    efr32_test_harness_on_permit_join(&s_rt.test_harness, exo_gw_now_ms());
                    xSemaphoreGive(s_rt.lock);
                }
                ESP_LOGI(TAG, "Coordinator rebooted (PAN=0x%04hx ch=%u)",
                         ezb_nwk_get_panid(), ezb_nwk_get_current_channel());
            }
        } else {
            ESP_LOGW(TAG, "BDB start failed (status=0x%02x)", status);
        }
    } break;
    case EZB_BDB_SIGNAL_FORMATION: {
        ezb_bdb_comm_status_t status = *((ezb_bdb_comm_status_t *)ezb_app_signal_get_params(app_signal));
        if (status == EZB_BDB_STATUS_SUCCESS) {
            ezb_extpanid_t ext_pan;
            ezb_extaddr_t self_ieee;
            memset(&self_ieee, 0, sizeof(self_ieee));
            ezb_nwk_get_extended_panid(&ext_pan);
            ezb_nwk_get_extended_address(&self_ieee);
            if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
                s_rt.pan_id = ezb_nwk_get_panid();
                s_rt.channel = ezb_nwk_get_current_channel();
                s_rt.network_formed = true;
                (void)zb_mesh_upsert_device(&s_rt.mesh, 0x0000u, self_ieee.u8,
                                            ZB_ROLE_COORDINATOR, ZB_DEV_GENERIC,
                                            "Coordinator-S3H2", exo_gw_now_ms());
                efr32_test_harness_on_permit_join(&s_rt.test_harness, exo_gw_now_ms());
                xSemaphoreGive(s_rt.lock);
            }
            ESP_LOGI(TAG, "Formed network: PAN=0x%04hx EXT=0x%llx ch=%u short=0x%04hx",
                     ezb_nwk_get_panid(), ext_pan.u64,
                     ezb_nwk_get_current_channel(), ezb_nwk_get_short_address());
            ezb_bdb_start_top_level_commissioning(EZB_BDB_MODE_NETWORK_STEERING);
        } else {
            ESP_LOGW(TAG, "Network formation failed (status=0x%02x)", status);
        }
    } break;
    case EZB_BDB_SIGNAL_STEERING: {
        ezb_bdb_comm_status_t status = *((ezb_bdb_comm_status_t *)ezb_app_signal_get_params(app_signal));
        ESP_LOGI(TAG, "Network steering status=0x%02x", status);
    } break;
    case EZB_ZDO_SIGNAL_DEVICE_ANNCE: {
        const ezb_zdo_signal_device_annce_params_t *p = ezb_app_signal_get_params(app_signal);
        ESP_LOGI(TAG, "Zigbee node joined or rejoined (short=0x%04hx)", p->short_addr);
        if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
            uint8_t role = (p->capability & 0x02u) ? ZB_ROLE_ROUTER : ZB_ROLE_END_DEVICE;
            s_rt.last_efr32_short = p->short_addr;
            (void)zb_mesh_upsert_device(&s_rt.mesh, p->short_addr, p->device_addr.u8,
                                        role, ZB_DEV_RADAR, NULL, exo_gw_now_ms());
            efr32_test_harness_on_device_join(&s_rt.test_harness, p->short_addr, exo_gw_now_ms());
            xSemaphoreGive(s_rt.lock);
        }
        exo_gw_clear_dtc_active(GW_DTC_EFR32_LINK_STALE);
        interview_joined_efr32(p->short_addr, &p->device_addr);
    } break;
    case EZB_ZDO_SIGNAL_LEAVE_INDICATION: {
        const ezb_zdo_signal_leave_indication_params_t *p = ezb_app_signal_get_params(app_signal);
        if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(50)) == pdTRUE) {
            zb_mesh_on_leave(&s_rt.mesh, p->short_addr);
            xSemaphoreGive(s_rt.lock);
        }
        ESP_LOGI(TAG, "Zigbee node 0x%04hx left network", p->short_addr);
    } break;
    case EZB_NWK_SIGNAL_PERMIT_JOIN_STATUS: {
        uint8_t dur = *(uint8_t *)ezb_app_signal_get_params(app_signal);
        exo_board_io_notify_permit_join(dur);
        ESP_LOGI(TAG, "Permit join status: %u s", (unsigned)dur);
    } break;
    default:
        break;
    }
    return true;
}

static size_t zcl_attr_wire_len(uint8_t attr_type)
{
    switch (attr_type) {
    case EZB_ZCL_ATTR_TYPE_MAP8:
    case EZB_ZCL_ATTR_TYPE_UINT8:
    case EZB_ZCL_ATTR_TYPE_BOOL:
        return 1u;
    case EZB_ZCL_ATTR_TYPE_MAP16:
    case EZB_ZCL_ATTR_TYPE_UINT16:
    case EZB_ZCL_ATTR_TYPE_INT16:
        return 2u;
    case EZB_ZCL_ATTR_TYPE_SINGLE:
    case EZB_ZCL_ATTR_TYPE_UINT32:
    case EZB_ZCL_ATTR_TYPE_INT32:
        return 4u;
    default:
        return 0u;
    }
}

static void handle_zcl_report_attr(ezb_zcl_cmd_report_attr_message_t *message)
{
    if ((message == NULL) || (message->in.header == NULL)) {
        return;
    }
    int64_t t0 = esp_timer_get_time();
    const ezb_zcl_cmd_hdr_t *hdr = message->in.header;
    uint32_t now_ms = exo_gw_now_ms();
    bool updated = false;

    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        zb_mesh_on_rx(&s_rt.mesh, hdr->src_addr.u.short_addr, hdr->lqi, hdr->rssi, now_ms);
        ezb_zcl_report_attr_variable_t *var = message->in.variables;
        while (var != NULL) {
            size_t vlen = zcl_attr_wire_len(var->attr_type);
            if ((vlen > 0u) && (var->attr_value != NULL)) {
                if (zcl_efr32_on_report_attr(&s_rt.zcl,
                                             hdr->src_addr.u.short_addr,
                                             hdr->src_ep,
                                             hdr->cluster_id,
                                             var->attr_id,
                                             (const uint8_t *)var->attr_value,
                                             vlen,
                                             hdr->lqi,
                                             hdr->rssi,
                                             now_ms) != 0) {
                    s_rt.last_efr32_short = hdr->src_addr.u.short_addr;
                    efr32_test_harness_on_rf_sample(&s_rt.test_harness, hdr->lqi, hdr->rssi);
                    updated = true;
                }
            }
            var = var->next;
        }
        xSemaphoreGive(s_rt.lock);
    }
    gw_prof_record_us(GW_PROF_SLOT_ZCL_REPORT, (uint32_t)(esp_timer_get_time() - t0));

    if (updated) {
        exo_gw_clear_dtc_active(GW_DTC_EFR32_LINK_STALE);
        exo_gw_publish_current_vitals();
    }
}

static void handle_ias_zone_enroll_req(ezb_zcl_ias_zone_enroll_req_message_t *message)
{
    if ((message == NULL) || (message->in.header == NULL)) {
        return;
    }
    const ezb_zcl_cmd_hdr_t *hdr = message->in.header;
    ezb_zcl_ias_zone_enroll_rsp_cmd_t rsp;
    memset(&rsp, 0, sizeof(rsp));
    rsp.cmd_ctrl.dst_addr = hdr->src_addr;
    rsp.cmd_ctrl.dst_ep = hdr->src_ep;
    rsp.cmd_ctrl.src_ep = ESP_ZIGBEE_CUSTOM_GATEWAY_EP_ID;
    rsp.payload.enroll_rsp_code = EZB_ZCL_IAS_ZONE_ENROLL_RESPONSE_CODE_SUCCESS;
    rsp.payload.zone_id = 1u;

    (void)ezb_zcl_ias_zone_enroll_cmd_resp(&rsp);
    ESP_LOGI(TAG, "Auto-enrolled EFR32 IAS Zone EP%u (short=0x%04hx) as zone_id=1",
             (unsigned)hdr->src_ep, hdr->src_addr.u.short_addr);

    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        efr32_test_harness_on_ias_enrolled(&s_rt.test_harness);
        xSemaphoreGive(s_rt.lock);
    }
}

static void handle_ias_zone_status_notif(ezb_zcl_ias_zone_status_change_notif_message_t *message)
{
    if ((message == NULL) || (message->in.header == NULL)) {
        return;
    }
    const ezb_zcl_cmd_hdr_t *hdr = message->in.header;
    uint32_t now_ms = exo_gw_now_ms();
    bool updated = false;

    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        if (zcl_efr32_on_ias_zone_notif(&s_rt.zcl,
                                        hdr->src_addr.u.short_addr,
                                        hdr->src_ep,
                                        message->in.payload.zone_status,
                                        hdr->lqi,
                                        hdr->rssi,
                                        now_ms) != 0) {
            efr32_test_harness_on_rf_sample(&s_rt.test_harness, hdr->lqi, hdr->rssi);
            efr32_test_harness_on_ias_notif(&s_rt.test_harness, now_ms);
            updated = true;
        }
        xSemaphoreGive(s_rt.lock);
    }
    if (updated) {
        exo_gw_publish_current_vitals();
    }
}

static ezb_zcl_status_t process_exo_mfg_cmd(const ezb_zcl_cmd_hdr_t *hdr,
                                            const uint8_t           *payload,
                                            uint16_t                 payload_len)
{
    if ((hdr == NULL) || (payload == NULL)) {
        return EZB_ZCL_STATUS_INVALID_VALUE;
    }
    if ((hdr->cluster_id != ZCL_EXO_MFG_CLUSTER_ID) || (hdr->manuf_code != ZCL_EXO_MFG_CODE)) {
        return EZB_ZCL_STATUS_UNSUP_CMD;
    }
    if (hdr->cmd_id == ZCL_EXO_CMD_EXT_TELEMETRY) {
        zcl_exo_ext_telemetry_t ext;
        if (zcl_exo_unpack_ext_telemetry(payload, payload_len, &ext) != 0) {
            ESP_LOGW(TAG, "0xFC00 EXT_TELEMETRY decode/CRC error (len=%u)", (unsigned)payload_len);
            return EZB_ZCL_STATUS_MALFORMED_CMD;
        }
        uint32_t now_ms = exo_gw_now_ms();
        bool updated = false;
        if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
            if (zcl_efr32_on_exo_ext_telemetry(&s_rt.zcl, hdr->src_addr.u.short_addr,
                                               &ext, hdr->lqi, hdr->rssi, now_ms) != 0) {
                s_rt.last_efr32_short = hdr->src_addr.u.short_addr;
                efr32_test_harness_on_rf_sample(&s_rt.test_harness, hdr->lqi, hdr->rssi);
                updated = true;
            }
            xSemaphoreGive(s_rt.lock);
        }
        if (updated) {
            exo_gw_clear_dtc_active(GW_DTC_EFR32_LINK_STALE);
            exo_gw_publish_current_vitals();
        }
        return EZB_ZCL_STATUS_SUCCESS;
    }
    if (hdr->cmd_id == ZCL_EXO_CMD_ZONE_CLI_REPLY) {
        char line[ZCL_EXO_ZONE_CLI_MAX_BYTES + 1u];
        size_t n = (payload_len > ZCL_EXO_ZONE_CLI_MAX_BYTES) ? ZCL_EXO_ZONE_CLI_MAX_BYTES : payload_len;
        memcpy(line, payload, n);
        line[n] = '\0';
        ESP_LOGI(TAG, "EFR32 0xFC00 ZONE_CLI reply: %s", line);
        return EZB_ZCL_STATUS_SUCCESS;
    }
    if (hdr->cmd_id == ZCL_EXO_CMD_IR_ACK) {
        zcl_exo_ir_ack_t ack;
        if (zcl_exo_unpack_ir_ack(payload, payload_len, &ack) == 0) {
            ESP_LOGI(TAG, "EFR32 0xFC00 IR_ACK seq=%u proto=%u status=%u",
                     (unsigned)ack.seq, (unsigned)ack.protocol, (unsigned)ack.status);
            return EZB_ZCL_STATUS_SUCCESS;
        }
        return EZB_ZCL_STATUS_MALFORMED_CMD;
    }
    return EZB_ZCL_STATUS_UNSUP_CMD;
}

static void esp_zigbee_zcl_core_action_handler(ezb_zcl_core_action_callback_id_t callback_id, void *message)
{
    switch (callback_id) {
    case EZB_ZCL_CORE_REPORT_ATTR_CB_ID:
        handle_zcl_report_attr((ezb_zcl_cmd_report_attr_message_t *)message);
        break;
    case EZB_ZCL_CORE_IAS_ZONE_ENROLL_CB_ID:
        handle_ias_zone_enroll_req((ezb_zcl_ias_zone_enroll_req_message_t *)message);
        break;
    case EZB_ZCL_CORE_IAS_ZONE_STATUS_CHANGE_NOTIF_CB_ID:
        handle_ias_zone_status_notif((ezb_zcl_ias_zone_status_change_notif_message_t *)message);
        break;
    case EZB_ZCL_CORE_MANUF_SPEC_CMD_CB_ID: {
        ezb_zcl_manuf_spec_cmd_message_t *msg = (ezb_zcl_manuf_spec_cmd_message_t *)message;
        if (msg != NULL) {
            msg->out.result = process_exo_mfg_cmd(msg->in.header, msg->in.payload, msg->in.payload_size);
        }
    } break;
    case EZB_ZCL_CORE_READ_ATTR_RSP_CB_ID: {
        ezb_zcl_cmd_read_attr_rsp_message_t *rsp = (ezb_zcl_cmd_read_attr_rsp_message_t *)message;
        if ((rsp != NULL) && (rsp->in.header != NULL)) {
            uint16_t src = rsp->in.header->src_addr.u.short_addr;
            uint16_t rtt_ms = 0u;
            uint32_t now_ms = exo_gw_now_ms();
            if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(50)) == pdTRUE) {
                zb_mesh_on_rx(&s_rt.mesh, src, rsp->in.header->lqi, rsp->in.header->rssi, now_ms);
                if (zb_mesh_on_ping_reply(&s_rt.mesh, src, now_ms, &rtt_ms) == 0) {
                    ESP_LOGI(TAG, "Zigbee RF ping 0x%04hx RTT=%u ms (LQI=%u RSSI=%d)",
                             src, (unsigned)rtt_ms, (unsigned)rsp->in.header->lqi, (int)rsp->in.header->rssi);
                }
                xSemaphoreGive(s_rt.lock);
            }
        }
    } break;
    case EZB_ZCL_CORE_DEFAULT_RSP_CB_ID:
        break;
    default:
        ESP_LOGD(TAG, "Unhandled ZCL action ID=0x%04lx", (unsigned long)callback_id);
        break;
    }
}

static esp_err_t create_exo_gateway_device(void)
{
    ezb_af_device_desc_t dev_desc = ezb_af_create_device_desc();
    ezb_zha_custom_gateway_config_t gateway_cfg = EZB_ZHA_CUSTOM_GATEWAY_CONFIG();
    ezb_af_ep_desc_t ep_desc = ezb_zha_create_custom_gateway(ESP_ZIGBEE_CUSTOM_GATEWAY_EP_ID, &gateway_cfg);

    ezb_zcl_cluster_desc_t basic_desc = ezb_af_endpoint_get_cluster_desc(
        ep_desc, EZB_ZCL_CLUSTER_ID_BASIC, EZB_ZCL_CLUSTER_SERVER);
    ezb_zcl_basic_cluster_desc_add_attr(basic_desc, EZB_ZCL_ATTR_BASIC_MANUFACTURER_NAME_ID,
                                        (void *)ESP_MANUFACTURER_NAME);
    ezb_zcl_basic_cluster_desc_add_attr(basic_desc, EZB_ZCL_ATTR_BASIC_MODEL_IDENTIFIER_ID,
                                        (void *)ESP_MODEL_IDENTIFIER);

    /* Register client clusters matching EFR32_Zigbee ZCL EP1..EP6 servers + EXO 0xFC00 + Smart Plug On/Off */
    ezb_af_endpoint_add_cluster_desc(
        ep_desc, ezb_zcl_occupancy_sensing_create_cluster_desc(NULL, EZB_ZCL_CLUSTER_CLIENT));
    ezb_af_endpoint_add_cluster_desc(
        ep_desc, ezb_zcl_analog_input_create_cluster_desc(NULL, EZB_ZCL_CLUSTER_CLIENT));
    ezb_af_endpoint_add_cluster_desc(
        ep_desc, ezb_zcl_multistate_input_create_cluster_desc(NULL, EZB_ZCL_CLUSTER_CLIENT));
    ezb_af_endpoint_add_cluster_desc(
        ep_desc, ezb_zcl_ias_zone_create_cluster_desc(NULL, EZB_ZCL_CLUSTER_CLIENT));
    ezb_af_endpoint_add_cluster_desc(
        ep_desc, ezb_zcl_on_off_create_cluster_desc(NULL, EZB_ZCL_CLUSTER_CLIENT));

    static const ezb_zcl_custom_cluster_config_t exo_custom_cfg = {
        .cluster_id = ZCL_EXO_MFG_CLUSTER_ID,
        .init_func = NULL,
        .deinit_func = NULL,
    };
    static const ezb_zcl_custom_cluster_handlers_t exo_custom_handlers = {
        .cluster_id = ZCL_EXO_MFG_CLUSTER_ID,
        .cluster_role = EZB_ZCL_CLUSTER_CLIENT,
        .check_value_cb = NULL,
        .write_attr_cb = NULL,
        .cmd_disc_cb = NULL,
        .process_cmd_cb = process_exo_mfg_cmd,
    };
    ezb_af_endpoint_add_cluster_desc(
        ep_desc, ezb_zcl_custom_create_cluster_desc(&exo_custom_cfg, EZB_ZCL_CLUSTER_CLIENT));
    (void)ezb_zcl_custom_cluster_handlers_register(&exo_custom_handlers);

    ESP_ERROR_CHECK(ezb_af_device_add_endpoint_desc(dev_desc, ep_desc));
    ESP_ERROR_CHECK(ezb_af_device_desc_register(dev_desc));
    ezb_zcl_core_action_handler_register(esp_zigbee_zcl_core_action_handler);
    return ESP_OK;
}

static void esp_zigbee_stack_main_task(void *pvParameters)
{
    (void)pvParameters;
    esp_zigbee_config_t zigbee_config = ESP_ZIGBEE_DEFAULT_CONFIG();

#if CONFIG_AUTO_UPDATE_RCP
    esp_rcp_update_config_t rcp_config = ESP_ZIGBEE_RCP_CONFIG();
    ESP_ERROR_CHECK(esp_zigbee_rcp_init(&rcp_config));
#endif

    ESP_ERROR_CHECK(esp_zigbee_init(&zigbee_config));

#if CONFIG_AUTO_UPDATE_RCP
    ESP_ERROR_CHECK(esp_zigbee_rcp_update());
#endif
    s_rt.rcp_ready = true;

    ESP_ERROR_CHECK(exo_init_netif_async());
    ESP_ERROR_CHECK(exo_uart_bench_start());
#if CONFIG_OPENTHREAD_SPINEL_ONLY
    {
        char rcp_ver[80] = {0};
        if (esp_radio_spinel_rcp_version_get(rcp_ver, ESP_RADIO_SPINEL_ZIGBEE) == ESP_OK) {
            exo_usb_link_set_rcp_version(rcp_ver);
        }
    }
#endif

    ezb_aps_secur_enable_distributed_security(false);
    ESP_ERROR_CHECK(ezb_bdb_set_primary_channel_set(ESP_ZIGBEE_PRIMARY_CHANNEL_MASK));
    ESP_ERROR_CHECK(ezb_bdb_set_secondary_channel_set(ESP_ZIGBEE_SECONDARY_CHANNEL_MASK));
    ESP_ERROR_CHECK(ezb_app_signal_add_handler(esp_zigbee_app_signal_handler));
    ESP_ERROR_CHECK(create_exo_gateway_device());
    ESP_ERROR_CHECK(esp_zigbee_start(false));

    esp_zigbee_launch_mainloop();

    exo_ws_server_stop();
    esp_zigbee_deinit();
#if CONFIG_AUTO_UPDATE_RCP
    esp_zigbee_rcp_deinit();
#endif
    vTaskDelete(NULL);
}

void app_main(void)
{
    bsp_s3h2_board_desc_t bsp;
    uint8_t bsp_err;

    bsp_s3h2_v12_get_desc(&bsp);
    bsp_err = bsp_s3h2_v12_validate(&bsp);
    ESP_LOGI(TAG, "EXO-ELEC %s fw=%s hw=%s bsp_check=0x%02x",
             ESP32_ROUTER_BRANCH_NAME, ESP32_ROUTER_FW_VER_STR, ESP32_ROUTER_HW_REV_STR, bsp_err);
    ESP_ERROR_CHECK(bsp_err == BSP_VALID_OK ? ESP_OK : ESP_ERR_INVALID_STATE);

    ESP_ERROR_CHECK(nvs_flash_init());

    memset(&s_rt, 0, sizeof(s_rt));
    s_rt.lock = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(s_rt.lock != NULL ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(exo_persist_nvs_boot(&s_rt.persist));
    zcl_efr32_init(&s_rt.zcl);
    zb_mesh_init(&s_rt.mesh);
    efr32_uart_mux_init(&s_rt.uart_mux);
    ws_codec_init(&s_rt.ws_codec);
    efr32_test_harness_init(&s_rt.test_harness);
    edge_rules_init(&s_rt.rules);

    const esp_timer_create_args_t timer_args = {
        .callback = &stale_check_timer_cb,
        .name = "zcl_stale_tick",
    };
    esp_timer_handle_t stale_timer = NULL;
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &stale_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(stale_timer, 1000000ULL));

    ESP_ERROR_CHECK(exo_board_io_start());
    ESP_ERROR_CHECK(aws_iot_client_start());
    ESP_ERROR_CHECK(lan_plug_client_start());
    (void)ble_setup_gatt_start();

    xTaskCreate(esp_zigbee_stack_main_task, "Zigbee_main", 8192, NULL, 5, NULL);
}
