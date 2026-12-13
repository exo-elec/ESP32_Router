/*
 * SPDX-FileCopyrightText: 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 *
 * Direct Bluetooth 5.0 LE Setup GATT Service for Smart Hub onboarding on ESP32-S3.
 * Advertises "Hub-GW-<MAC4>" with Service UUID e5000001-5333-4832-a5a5-487562536574:
 *   - INFO   (Read):        JSON hardware device_id, mDNS host, LAN IP, Zigbee PAN/ch
 *   - CMD    (Write):       wifi|ssid|pass, aws|ep|port|en, permit-join|sec, lan-scan, lan-plug-add|...
 *   - STATUS (Read/Notify): Live setup progress & LAN IP handoff notifications
 */
#include "ble_setup_gatt.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_mac.h"
#include "sdkconfig.h"

#include "00_common/fw_version.h"
#include "40_transport/ble_setup_proto.h"
#include "aws_iot_client.h"
#include "lan_plug_client.h"
#include "zigbee_gateway.h"

static const char *TAG = "BLE_SETUP";
static char s_adv_name[24] = "Hub-GW-0000";
static bool s_ble_adv = false;
static bool s_ble_conn = false;

size_t gw_ble_setup_format_json(char *out, size_t cap)
{
    exo_gw_runtime_t *rt = exo_gw_get_runtime();
    uint16_t pan = (rt != NULL) ? rt->pan_id : 0u;
    uint8_t ch = (rt != NULL) ? rt->channel : 0u;
    uint8_t eth_up = (rt != NULL && rt->eth_link_up) ? 1u : 0u;
    uint8_t wifi_up = (rt != NULL && rt->wifi_link_up) ? 1u : 0u;
    return ble_setup_format_info_json(gw_device_id(),
                                      s_adv_name,
                                      gw_mdns_hostname(),
                                      ESP32_ROUTER_FW_VER_STR,
                                      gw_current_lan_ip(),
                                      CONFIG_EXO_WS_SERVER_PORT,
                                      eth_up,
                                      wifi_up,
                                      gw_aws_is_connected() ? 1u : 0u,
                                      s_ble_adv ? 1u : 0u,
                                      s_ble_conn ? 1u : 0u,
                                      pan,
                                      ch,
                                      out,
                                      cap);
}

#if CONFIG_BT_NIMBLE_ENABLED

#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

/* Little-endian 128-bit UUIDs: e500000{1..4}-5333-4832-a5a5-487562536574 ("HubSet" + "S3H2") */
static const ble_uuid128_t UUID_SVC_SETUP =
    BLE_UUID128_INIT(0x74, 0x65, 0x53, 0x62, 0x75, 0x48, 0xa5, 0xa5,
                     0x32, 0x48, 0x33, 0x53, 0x01, 0x00, 0x00, 0xe5);
static const ble_uuid128_t UUID_CHR_INFO =
    BLE_UUID128_INIT(0x74, 0x65, 0x53, 0x62, 0x75, 0x48, 0xa5, 0xa5,
                     0x32, 0x48, 0x33, 0x53, 0x02, 0x00, 0x00, 0xe5);
static const ble_uuid128_t UUID_CHR_CMD =
    BLE_UUID128_INIT(0x74, 0x65, 0x53, 0x62, 0x75, 0x48, 0xa5, 0xa5,
                     0x32, 0x48, 0x33, 0x53, 0x03, 0x00, 0x00, 0xe5);
static const ble_uuid128_t UUID_CHR_STATUS =
    BLE_UUID128_INIT(0x74, 0x65, 0x53, 0x62, 0x75, 0x48, 0xa5, 0xa5,
                     0x32, 0x48, 0x33, 0x53, 0x04, 0x00, 0x00, 0xe5);

static uint8_t  s_own_addr_type = 0u;
static uint16_t s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_status_val_handle = 0u;
static bool     s_notify_enabled = false;
static bool     s_synced = false;

static void start_advertising_internal(void);

static int gatt_info_cb(uint16_t conn_handle, uint16_t attr_handle,
                        struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    char json[384];
    size_t n = gw_ble_setup_format_json(json, sizeof(json));
    return (n > 0u && os_mbuf_append(ctxt->om, json, (uint16_t)n) == 0) ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static int gatt_cmd_cb(uint16_t conn_handle, uint16_t attr_handle,
                       struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    char raw[256];
    uint16_t rx_len = 0u;
    int rc = ble_hs_mbuf_to_flat(ctxt->om, raw, sizeof(raw) - 1u, &rx_len);
    if (rc != 0 || rx_len == 0u) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    raw[rx_len] = '\0';

    ble_setup_cmd_t cmd;
    if (ble_setup_parse_cmd(raw, rx_len, &cmd) != 0) {
        ESP_LOGW(TAG, "BLE setup cmd rejected (len=%u)", (unsigned)rx_len);
        return BLE_ATT_ERR_UNLIKELY;
    }
    switch (cmd.op) {
    case BLE_SETUP_OP_WIFI:
        ESP_LOGI(TAG, "BLE setup: Wi-Fi connect ssid='%s'", cmd.arg1);
        (void)exo_gw_wifi_connect(cmd.arg1, cmd.arg2);
        break;
    case BLE_SETUP_OP_AWS:
        ESP_LOGI(TAG, "BLE setup: AWS endpoint='%s' port=%u en=%u", cmd.arg1, (unsigned)cmd.port, (unsigned)cmd.flag);
        (void)gw_aws_set_config(cmd.arg1, cmd.port, cmd.flag != 0u);
        break;
    case BLE_SETUP_OP_PERMIT_JOIN:
        ESP_LOGI(TAG, "BLE setup: Zigbee permit-join %us", (unsigned)cmd.flag);
        (void)exo_gw_open_permit_join(cmd.flag);
        break;
    case BLE_SETUP_OP_LAN_SCAN:
        ESP_LOGI(TAG, "BLE setup: LAN smart-plug discovery scan");
        (void)gw_lan_plug_scan();
        break;
    case BLE_SETUP_OP_LAN_PLUG_ADD:
        ESP_LOGI(TAG, "BLE setup: add LAN plug proto=%u ip=%s", (unsigned)cmd.proto, cmd.arg1);
        (void)gw_lan_plug_add(cmd.proto, cmd.arg1, cmd.port, cmd.flag, cmd.ver, cmd.arg2, cmd.arg3, cmd.arg4);
        break;
    case BLE_SETUP_OP_STATUS:
    default:
        break;
    }
    gw_ble_setup_notify_status();
    return 0;
}

static const struct ble_gatt_svc_def s_gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &UUID_SVC_SETUP.u,
        .characteristics = (struct ble_gatt_chr_def[]){
            {
                .uuid = &UUID_CHR_INFO.u,
                .access_cb = gatt_info_cb,
                .flags = BLE_GATT_CHR_F_READ,
            },
            {
                .uuid = &UUID_CHR_CMD.u,
                .access_cb = gatt_cmd_cb,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {
                .uuid = &UUID_CHR_STATUS.u,
                .access_cb = gatt_info_cb,
                .val_handle = &s_status_val_handle,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
            },
            { 0 },
        },
    },
    { 0 },
};

static int ble_gap_event_cb(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            s_conn_handle = event->connect.conn_handle;
            s_ble_conn = true;
            s_ble_adv = false;
            ESP_LOGI(TAG, "BLE setup client connected (handle=%u)", (unsigned)s_conn_handle);
        } else {
            s_ble_conn = false;
            start_advertising_internal();
        }
        return 0;
    case BLE_GAP_EVENT_DISCONNECT:
        s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
        s_ble_conn = false;
        s_notify_enabled = false;
        ESP_LOGI(TAG, "BLE setup client disconnected (reason=%d)", event->disconnect.reason);
        start_advertising_internal();
        return 0;
    case BLE_GAP_EVENT_SUBSCRIBE:
        if (event->subscribe.attr_handle == s_status_val_handle) {
            s_notify_enabled = (event->subscribe.cur_notify != 0);
        }
        return 0;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        s_ble_adv = false;
        return 0;
    default:
        return 0;
    }
}

static void start_advertising_internal(void)
{
    if (!s_synced || s_ble_conn) {
        return;
    }
    struct ble_hs_adv_fields adv_fields;
    memset(&adv_fields, 0, sizeof(adv_fields));
    adv_fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    adv_fields.name = (uint8_t *)s_adv_name;
    adv_fields.name_len = (uint8_t)strlen(s_adv_name);
    adv_fields.name_is_complete = 1;
    (void)ble_gap_adv_set_fields(&adv_fields);

    struct ble_hs_adv_fields rsp_fields;
    memset(&rsp_fields, 0, sizeof(rsp_fields));
    rsp_fields.uuids128 = (ble_uuid128_t *)&UUID_SVC_SETUP;
    rsp_fields.num_uuids128 = 1;
    rsp_fields.uuids128_is_complete = 1;
    (void)ble_gap_adv_rsp_set_fields(&rsp_fields);

    struct ble_gap_adv_params params;
    memset(&params, 0, sizeof(params));
    params.conn_mode = BLE_GAP_CONN_MODE_UND;
    params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    if (ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER, &params, ble_gap_event_cb, NULL) == 0) {
        s_ble_adv = true;
        ESP_LOGI(TAG, "Direct BLE Setup advertising active as '%s' (device_id=%s)", s_adv_name, gw_device_id());
    }
}

static void on_nimble_sync(void)
{
    if (ble_hs_util_ensure_addr(0) != 0) {
        return;
    }
    if (ble_hs_id_infer_auto(0, &s_own_addr_type) != 0) {
        return;
    }
    s_synced = true;
    start_advertising_internal();
}

static void on_nimble_reset(int reason)
{
    s_ble_adv = false;
    s_ble_conn = false;
    ESP_LOGW(TAG, "NimBLE host reset (reason=%d)", reason);
}

static void nimble_host_task(void *param)
{
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

esp_err_t ble_setup_gatt_start(void)
{
    uint8_t mac[6] = {0};
    if (esp_read_mac(mac, ESP_MAC_BASE) == ESP_OK) {
        (void)ble_setup_format_adv_name(mac, s_adv_name, sizeof(s_adv_name));
    }
    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed: %s", esp_err_to_name(err));
        return err;
    }
    ble_hs_cfg.reset_cb = on_nimble_reset;
    ble_hs_cfg.sync_cb = on_nimble_sync;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    (void)ble_gatts_count_cfg(s_gatt_svcs);
    (void)ble_gatts_add_svcs(s_gatt_svcs);
    (void)ble_svc_gap_device_name_set(s_adv_name);
    nimble_port_freertos_init(nimble_host_task);
    return ESP_OK;
}

esp_err_t gw_ble_setup_set_advertising(bool enable)
{
    if (!s_synced) {
        return ESP_ERR_INVALID_STATE;
    }
    if (enable) {
        if (!s_ble_adv && !s_ble_conn) {
            start_advertising_internal();
        }
        return ESP_OK;
    }
    if (s_ble_adv) {
        (void)ble_gap_adv_stop();
        s_ble_adv = false;
    }
    return ESP_OK;
}

void gw_ble_setup_notify_status(void)
{
    if (!s_ble_conn || !s_notify_enabled || s_conn_handle == BLE_HS_CONN_HANDLE_NONE) {
        return;
    }
    char json[384];
    size_t n = gw_ble_setup_format_json(json, sizeof(json));
    if (n == 0u) {
        return;
    }
    struct os_mbuf *om = ble_hs_mbuf_from_flat(json, (uint16_t)n);
    if (om != NULL) {
        (void)ble_gatts_notify_custom(s_conn_handle, s_status_val_handle, om);
    }
}

#else

esp_err_t ble_setup_gatt_start(void)
{
    uint8_t mac[6] = {0};
    if (esp_read_mac(mac, ESP_MAC_BASE) == ESP_OK) {
        (void)ble_setup_format_adv_name(mac, s_adv_name, sizeof(s_adv_name));
    }
    ESP_LOGW(TAG, "NimBLE disabled in sdkconfig; BLE setup GATT idle");
    return ESP_OK;
}

esp_err_t gw_ble_setup_set_advertising(bool enable)
{
    (void)enable;
    return ESP_ERR_NOT_SUPPORTED;
}

void gw_ble_setup_notify_status(void)
{
}

#endif
