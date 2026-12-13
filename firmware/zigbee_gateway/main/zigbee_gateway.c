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
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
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

#include "esp_zigbee.h"
#include "ezbee/zha.h"
#include "ezbee/zdo/zdo_bind_mgmt.h"
#include "ezbee/zcl/zcl_general_cmd.h"
#include "ezbee/zcl/cluster/analog_input_desc.h"
#include "ezbee/zcl/cluster/ias_zone.h"
#include "ezbee/zcl/cluster/multistate_input_desc.h"
#include "ezbee/zcl/cluster/occupancy_sensing_desc.h"
#include "ezbee/zcl/cluster/on_off_desc.h"

#include "exo_uart_bench.h"
#include "exo_ws_server.h"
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
    char json_buf[640];
    size_t len = 0;
    zcl_efr32_snapshot_t snap;

    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        zcl_efr32_snapshot(&s_rt.zcl, &snap);
        len = ws_codec_format_vitals_json(&s_rt.ws_codec, &snap, json_buf, sizeof(json_buf));
        xSemaphoreGive(s_rt.lock);
    }
    if (len > 0) {
        exo_ws_server_broadcast_text(json_buf, len);
    }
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
    return (err == EZB_ERR_NONE) ? ESP_OK : ESP_FAIL;
}

static void stale_check_timer_cb(void *arg)
{
    (void)arg;
    bool became_stale = false;
    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        became_stale = (zcl_efr32_tick(&s_rt.zcl, exo_gw_now_ms()) != 0u);
        xSemaphoreGive(s_rt.lock);
    }
    if (became_stale) {
        ESP_LOGW(TAG, "EFR32 link stale (>65 s): broadcasting fail-closed UNKNOWN snapshot");
        exo_gw_publish_current_vitals();
    }
}

static bool s_wifi_inited = false;
static bool s_ws_started = false;

static void on_got_ip_event(void *arg, esp_event_base_t base, int32_t event_id, void *event_data)
{
    (void)arg;
    (void)base;
    (void)event_id;
    ip_event_got_ip_t *ev = (ip_event_got_ip_t *)event_data;
    ESP_LOGI(TAG, "Got IPv4: " IPSTR " (gw=" IPSTR ")",
             IP2STR(&ev->ip_info.ip), IP2STR(&ev->ip_info.gw));
    if (!s_ws_started) {
        if (exo_ws_server_start(CONFIG_EXO_WS_SERVER_PORT) == ESP_OK) {
            s_ws_started = true;
        }
    }
}

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t event_id, void *event_data)
{
    (void)arg;
    (void)base;
    if (event_id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *ev = (wifi_event_sta_disconnected_t *)event_data;
        ESP_LOGW(TAG, "Wi-Fi STA disconnected (reason=%u; for iPhone hotspot enable Maximize Compatibility for 2.4 GHz)",
                 (unsigned)ev->reason);
    } else if (event_id == WIFI_EVENT_STA_CONNECTED) {
        ESP_LOGI(TAG, "Wi-Fi STA associated with AP, awaiting DHCP...");
    }
}

esp_err_t exo_gw_wifi_connect(const char *ssid, const char *password)
{
    if ((ssid == NULL) || (ssid[0] == '\0')) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_wifi_inited) {
        if (esp_netif_get_handle_from_ifkey("WIFI_STA_DEF") == NULL) {
            esp_netif_create_default_wifi_sta();
        }
        wifi_mode_t cur_mode;
        if (esp_wifi_get_mode(&cur_mode) != ESP_OK) {
            wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
            ESP_RETURN_ON_ERROR(esp_wifi_init(&init_cfg), TAG, "esp_wifi_init failed");
            ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "wifi storage failed");
            ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "wifi mode failed");
            ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "wifi start failed");
        }
        s_wifi_inited = true;
    }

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
    ESP_LOGI(TAG, "Connecting Wi-Fi STA to SSID '%s'...", ssid);
    return ESP_OK;
}

static void net_backbone_task(void *pvParameters)
{
    (void)pvParameters;
    ESP_LOGI(TAG, "Starting Ethernet/Wi-Fi backbone (non-blocking w.r.t. Zigbee & USB2 CLI)...");
    if (example_connect() == ESP_OK) {
        ESP_LOGI(TAG, "Backbone network connected");
        if (!s_ws_started) {
            if (exo_ws_server_start(CONFIG_EXO_WS_SERVER_PORT) == ESP_OK) {
                s_ws_started = true;
            }
        }
    } else {
        ESP_LOGW(TAG, "Backbone auto-connect did not finish; use `wifi <ssid> <pass>` on USB2 console");
    }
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
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &on_wifi_event, NULL),
                        TAG, "Failed to register Wi-Fi event handler");

#if CONFIG_ESP_COEX_SW_COEXIST_ENABLE
    esp_coex_wifi_i154_enable();
#endif

    ESP_ERROR_CHECK(mdns_init());
    ESP_ERROR_CHECK(mdns_hostname_set("exo-zb-gw"));
    (void)mdns_service_add("EXO Zigbee Gateway", "_http", "_tcp", CONFIG_EXO_WS_SERVER_PORT, NULL, 0);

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

    ESP_LOGI(TAG, "Queued 7 ZDO binds + 7 Configure Reporting + IAS CIE write for EFR32 node 0x%04hx", short_addr);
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
                if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
                    s_rt.pan_id = ezb_nwk_get_panid();
                    s_rt.channel = ezb_nwk_get_current_channel();
                    s_rt.network_formed = true;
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
            ezb_nwk_get_extended_panid(&ext_pan);
            if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
                s_rt.pan_id = ezb_nwk_get_panid();
                s_rt.channel = ezb_nwk_get_current_channel();
                s_rt.network_formed = true;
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
        ESP_LOGI(TAG, "EFR32/Zigbee node joined or rejoined (short=0x%04hx)", p->short_addr);
        if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
            efr32_test_harness_on_device_join(&s_rt.test_harness, p->short_addr, exo_gw_now_ms());
            xSemaphoreGive(s_rt.lock);
        }
        interview_joined_efr32(p->short_addr, &p->device_addr);
    } break;
    case EZB_ZDO_SIGNAL_LEAVE_INDICATION: {
        const ezb_zdo_signal_leave_indication_params_t *p = ezb_app_signal_get_params(app_signal);
        ESP_LOGI(TAG, "Zigbee node 0x%04hx left network", p->short_addr);
    } break;
    case EZB_NWK_SIGNAL_PERMIT_JOIN_STATUS: {
        uint8_t dur = *(uint8_t *)ezb_app_signal_get_params(app_signal);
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
    const ezb_zcl_cmd_hdr_t *hdr = message->in.header;
    uint32_t now_ms = exo_gw_now_ms();
    bool updated = false;

    if (xSemaphoreTake(s_rt.lock, pdMS_TO_TICKS(100)) == pdTRUE) {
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
                    efr32_test_harness_on_rf_sample(&s_rt.test_harness, hdr->lqi, hdr->rssi);
                    updated = true;
                }
            }
            var = var->next;
        }
        xSemaphoreGive(s_rt.lock);
    }

    if (updated) {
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

    /* Register client clusters matching EFR32_Zigbee ZCL EP1..EP6 servers */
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

    ESP_ERROR_CHECK(exo_init_netif_async());
    ESP_ERROR_CHECK(exo_uart_bench_start());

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
    zcl_efr32_init(&s_rt.zcl);
    efr32_uart_mux_init(&s_rt.uart_mux);
    ws_codec_init(&s_rt.ws_codec);
    efr32_test_harness_init(&s_rt.test_harness);

    const esp_timer_create_args_t timer_args = {
        .callback = &stale_check_timer_cb,
        .name = "zcl_stale_tick",
    };
    esp_timer_handle_t stale_timer = NULL;
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &stale_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(stale_timer, 1000000ULL));

    xTaskCreate(esp_zigbee_stack_main_task, "Zigbee_main", 8192, NULL, 5, NULL);
}
