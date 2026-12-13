/*
 * SPDX-FileCopyrightText: 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 *
 * ESP32-S3 AWS IoT Core TLS MQTT bridge (Device Shadow + remote command dispatch to both
 * Zigbee 3.0 and LAN Wi-Fi smart switches/plugs). Keyed by immutable factory eFuse MAC
 * unique hardware Device ID ("S3-AABBCCDDEEFF").
 */
#include "aws_iot_client.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "mqtt_client.h"
#include "nvs.h"

#include "00_common/fw_version.h"
#include "40_transport/aws_iot_proto.h"
#include "lan_plug_client.h"
#include "zigbee_gateway.h"

static const char *TAG = "AWS_IOT";
static const char *NVS_NS = "gw_aws";

#define AWS_SHADOW_MIN_PERIOD_MS  5000u

static SemaphoreHandle_t        s_lock = NULL;
static aws_iot_state_t          s_state;
static char                     s_mdns_host[24] = "zigbee-gw";
static esp_mqtt_client_handle_t s_client = NULL;
static char                    *s_root_ca = NULL;
static char                    *s_client_cert = NULL;
static char                    *s_private_key = NULL;

static char *load_nvs_str_alloc(nvs_handle_t h, const char *key)
{
    size_t len = 0u;
    if (nvs_get_str(h, key, NULL, &len) != ESP_OK || len < 32u || len > 4096u) {
        return NULL;
    }
    char *buf = (char *)calloc(1u, len);
    if (buf == NULL) {
        return NULL;
    }
    if (nvs_get_str(h, key, buf, &len) != ESP_OK) {
        free(buf);
        return NULL;
    }
    return buf;
}

static void load_config_nvs_locked(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    size_t ep_len = sizeof(s_state.endpoint);
    (void)nvs_get_str(h, "endpoint", s_state.endpoint, &ep_len);
    uint16_t port = AWS_IOT_PORT_MQTT_TLS;
    if (nvs_get_u16(h, "port", &port) == ESP_OK &&
        (port == AWS_IOT_PORT_MQTT_TLS || port == AWS_IOT_PORT_ALPN_443)) {
        s_state.port = port;
    }
    uint8_t en = 0u;
    if (nvs_get_u8(h, "enabled", &en) == ESP_OK) {
        s_state.enabled = en ? 1u : 0u;
    }
    free(s_root_ca);     s_root_ca     = load_nvs_str_alloc(h, "ca");
    free(s_client_cert); s_client_cert = load_nvs_str_alloc(h, "cert");
    free(s_private_key); s_private_key = load_nvs_str_alloc(h, "key");
    s_state.has_root_ca     = (s_root_ca != NULL) ? 1u : 0u;
    s_state.has_client_cert = (s_client_cert != NULL) ? 1u : 0u;
    s_state.has_private_key = (s_private_key != NULL) ? 1u : 0u;
    nvs_close(h);
}

static void publish_ack_msg(const char *req_id, bool ok, const char *detail)
{
    if (s_client == NULL || !s_state.connected) {
        return;
    }
    char topic[AWS_IOT_TOPIC_MAX];
    char body[192];
    if (aws_iot_topic_ack(&s_state, topic, sizeof(topic)) == 0u) {
        return;
    }
    size_t len = aws_iot_format_ack(&s_state, req_id, ok ? 1u : 0u, detail, body, sizeof(body));
    if (len > 0u) {
        (void)esp_mqtt_client_publish(s_client, topic, body, (int)len, 1, 0);
    }
}

static void publish_shadow_now(uint8_t occ, uint16_t hr_x10, uint16_t rr_x10,
                               uint8_t fall, uint8_t bed_exit, uint8_t zb_devs)
{
    if (s_client == NULL || !s_state.connected) {
        return;
    }
    uint8_t exist_mask = 0u, pwr_mask = 0u;
    gw_lan_plugs_get_masks(&exist_mask, &pwr_mask);

    char topic[AWS_IOT_TOPIC_MAX];
    char body[384];
    if (aws_iot_topic_shadow_update(&s_state, topic, sizeof(topic)) == 0u) {
        return;
    }
    size_t len = 0u;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        len = aws_iot_format_shadow_reported(&s_state, ESP32_ROUTER_FW_VER_STR,
                                             occ, hr_x10, rr_x10, fall, bed_exit,
                                             zb_devs, exist_mask, pwr_mask, body, sizeof(body));
        xSemaphoreGive(s_lock);
    }
    if (len == 0u) {
        return;
    }
    int mid = esp_mqtt_client_publish(s_client, topic, body, (int)len, 1, 0);
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        if (mid >= 0) {
            s_state.pub_ok++;
            s_state.last_pub_ms = exo_gw_now_ms();
        } else {
            s_state.pub_fail++;
        }
        xSemaphoreGive(s_lock);
    }
}

static void handle_incoming_mqtt_cmd(const char *topic, int topic_len,
                                     const char *data, int data_len)
{
    char tbuf[AWS_IOT_TOPIC_MAX];
    size_t tl = (topic_len > 0 && (size_t)topic_len < sizeof(tbuf)) ? (size_t)topic_len : (sizeof(tbuf) - 1u);
    if (topic != NULL && topic_len > 0) {
        memcpy(tbuf, topic, tl);
    }
    tbuf[tl] = '\0';

    aws_iot_cmd_t cmd;
    if (data == NULL || data_len <= 0 ||
        aws_iot_parse_command(tbuf, data, (size_t)data_len, &cmd) != 0) {
        return;
    }
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        s_state.cmd_rx++;
        xSemaphoreGive(s_lock);
    }

    esp_err_t err = ESP_OK;
    const char *detail = "ok";
    switch (cmd.type) {
    case AWS_CMD_LAN_PLUG:
    case AWS_CMD_SHADOW_DELTA_LAN:
        err = gw_lan_plug_cmd(cmd.slot_id, cmd.action);
        detail = "lan_plug";
        break;
    case AWS_CMD_ZIGBEE_PLUG:
        err = exo_gw_send_plug_onoff(cmd.short_addr, cmd.ep, cmd.action);
        detail = "zb_plug";
        break;
    case AWS_CMD_PERMIT_JOIN:
        err = exo_gw_open_permit_join(cmd.action);
        detail = "permit_join";
        break;
    case AWS_CMD_LAN_SCAN:
        err = gw_lan_plug_scan();
        detail = "lan_scan";
        break;
    case AWS_CMD_STATUS_REQ:
        publish_shadow_now(0u, 0u, 0u, 0u, 0u, 0u);
        detail = "status";
        break;
    default:
        err = ESP_ERR_NOT_SUPPORTED;
        detail = "unknown";
        break;
    }
    ESP_LOGI(TAG, "AWS remote cmd type=%u detail=%s -> %s", (unsigned)cmd.type, detail, esp_err_to_name(err));
    publish_ack_msg(cmd.req_id, err == ESP_OK, detail);
}

static void mqtt_event_handler(void *arg, esp_event_base_t base, int32_t event_id, void *event_data)
{
    (void)arg;
    (void)base;
    esp_mqtt_event_handle_t ev = (esp_mqtt_event_handle_t)event_data;
    switch ((esp_mqtt_event_id_t)event_id) {
    case MQTT_EVENT_CONNECTED: {
        char t_cmd[AWS_IOT_TOPIC_MAX];
        char t_delta[AWS_IOT_TOPIC_MAX];
        if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) == pdTRUE) {
            s_state.connected = 1u;
            s_state.last_err = 0;
            (void)aws_iot_topic_cmd(&s_state, t_cmd, sizeof(t_cmd));
            (void)aws_iot_topic_shadow_delta(&s_state, t_delta, sizeof(t_delta));
            xSemaphoreGive(s_lock);
        }
        (void)esp_mqtt_client_subscribe(s_client, t_cmd, 1);
        (void)esp_mqtt_client_subscribe(s_client, t_delta, 1);
        ESP_LOGI(TAG, "Connected to AWS IoT Core as thing=%s (subscribed %s & shadow delta)",
                 s_state.thing_name, t_cmd);
        publish_shadow_now(0u, 0u, 0u, 0u, 0u, 0u);
        break;
    }
    case MQTT_EVENT_DISCONNECTED:
        if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) == pdTRUE) {
            s_state.connected = 0u;
            s_state.reconnects++;
            xSemaphoreGive(s_lock);
        }
        ESP_LOGW(TAG, "Disconnected from AWS IoT Core");
        break;
    case MQTT_EVENT_DATA:
        handle_incoming_mqtt_cmd(ev->topic, ev->topic_len, ev->data, ev->data_len);
        break;
    case MQTT_EVENT_ERROR:
        if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) == pdTRUE) {
            s_state.last_err = (ev->error_handle != NULL) ? (int32_t)ev->error_handle->error_type : -1;
            xSemaphoreGive(s_lock);
        }
        ESP_LOGW(TAG, "AWS IoT MQTT error (last_err=%ld)", (long)s_state.last_err);
        break;
    default:
        break;
    }
}

static void maybe_restart_mqtt_client(void)
{
    if (s_client != NULL) {
        (void)esp_mqtt_client_stop(s_client);
        (void)esp_mqtt_client_destroy(s_client);
        s_client = NULL;
    }
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) != pdTRUE) {
        return;
    }
    s_state.connected = 0u;
    bool ready = (s_state.enabled != 0u) && (aws_iot_is_provisioned(&s_state) != 0) && (s_state.lan_ip[0] != '\0');
    char uri[128] = {0};
    uint16_t port = s_state.port;
    char thing[AWS_IOT_THING_MAX] = {0};
    if (ready) {
        snprintf(uri, sizeof(uri), "mqtts://%s:%u", s_state.endpoint, (unsigned)s_state.port);
        strncpy(thing, s_state.thing_name, sizeof(thing) - 1u);
    }
    xSemaphoreGive(s_lock);

    if (!ready) {
        return;
    }

    static const char *s_alpn_protos[] = { "x-amzn-mqtt-ca", NULL };
    esp_mqtt_client_config_t cfg = {
        .broker = {
            .address.uri = uri,
            .verification = {
                .certificate = s_root_ca,
                .alpn_protos = (port == AWS_IOT_PORT_ALPN_443) ? s_alpn_protos : NULL,
            },
        },
        .credentials = {
            .client_id = thing,
            .authentication = {
                .certificate = s_client_cert,
                .key = s_private_key,
            },
        },
        .session.keepalive = 60,
    };
    s_client = esp_mqtt_client_init(&cfg);
    if (s_client != NULL) {
        (void)esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
        (void)esp_mqtt_client_start(s_client);
        ESP_LOGI(TAG, "Starting AWS IoT Core TLS session -> %s (thing=%s)", uri, thing);
    }
}

esp_err_t aws_iot_client_start(void)
{
    if (s_lock != NULL) {
        return ESP_OK;
    }
    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }
    uint8_t mac[6] = {0};
    char dev_id[AWS_IOT_THING_MAX] = "S3-UNPROVISIONED";
    if (esp_read_mac(mac, ESP_MAC_BASE) == ESP_OK) {
        (void)aws_iot_format_device_id(mac, dev_id, sizeof(dev_id));
        (void)aws_iot_format_mdns_host(mac, s_mdns_host, sizeof(s_mdns_host));
    }
    aws_iot_state_init(&s_state, dev_id);
    s_state.ws_port = CONFIG_EXO_WS_SERVER_PORT;

    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(200)) == pdTRUE) {
        load_config_nvs_locked();
        xSemaphoreGive(s_lock);
    }
    ESP_LOGI(TAG, "Hardware Device ID=%s mDNS=%s.local AWS provisioned=%u enabled=%u",
             s_state.thing_name, s_mdns_host,
             (unsigned)aws_iot_is_provisioned(&s_state), (unsigned)s_state.enabled);
    return ESP_OK;
}

const char *gw_device_id(void)
{
    return s_state.thing_name;
}

const char *gw_mdns_hostname(void)
{
    return s_mdns_host;
}

const char *gw_current_lan_ip(void)
{
    return s_state.lan_ip;
}

bool gw_aws_is_connected(void)
{
    return s_state.connected != 0u;
}

void aws_iot_client_on_ip_ready(const char *lan_ip)
{
    if (s_lock == NULL || lan_ip == NULL) {
        return;
    }
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        strncpy(s_state.lan_ip, lan_ip, sizeof(s_state.lan_ip) - 1u);
        s_state.lan_ip[sizeof(s_state.lan_ip) - 1u] = '\0';
        xSemaphoreGive(s_lock);
    }
    if (s_client == NULL) {
        maybe_restart_mqtt_client();
    } else if (s_state.connected) {
        publish_shadow_now(0u, 0u, 0u, 0u, 0u, 0u);
    }
}

void aws_iot_client_publish_vitals(uint8_t occupied, uint16_t hr_bpm_x10, uint16_t rr_rpm_x10,
                                   uint8_t fall_alert, uint8_t bed_exit, uint8_t zb_devices)
{
    if (s_client == NULL || !s_state.connected) {
        return;
    }
    uint32_t now_ms = exo_gw_now_ms();
    bool urgent = (fall_alert != 0u) || (bed_exit != 0u);
    if (!urgent && ((uint32_t)(now_ms - s_state.last_pub_ms) < AWS_SHADOW_MIN_PERIOD_MS)) {
        return;
    }
    publish_shadow_now(occupied, hr_bpm_x10, rr_rpm_x10, fall_alert, bed_exit, zb_devices);
}

esp_err_t gw_aws_set_config(const char *endpoint, uint16_t port, bool enabled)
{
    if (s_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    int rc = -1;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(200)) == pdTRUE) {
        rc = aws_iot_set_config(&s_state, endpoint, port, enabled ? 1u : 0u);
        if (rc == 0) {
            nvs_handle_t h;
            if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
                (void)nvs_set_str(h, "endpoint", s_state.endpoint);
                (void)nvs_set_u16(h, "port", s_state.port);
                (void)nvs_set_u8(h, "enabled", s_state.enabled);
                (void)nvs_commit(h);
                nvs_close(h);
            }
        }
        xSemaphoreGive(s_lock);
    }
    if (rc != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    maybe_restart_mqtt_client();
    return ESP_OK;
}

esp_err_t gw_aws_store_pem(const char *which, const char *pem, size_t len)
{
    if (s_lock == NULL || which == NULL || pem == NULL || len < 32u || len > 4096u) {
        return ESP_ERR_INVALID_ARG;
    }
    if (strcmp(which, "ca") != 0 && strcmp(which, "cert") != 0 && strcmp(which, "key") != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_str(h, which, pem);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    if (err == ESP_OK && xSemaphoreTake(s_lock, pdMS_TO_TICKS(200)) == pdTRUE) {
        load_config_nvs_locked();
        xSemaphoreGive(s_lock);
        maybe_restart_mqtt_client();
    }
    return err;
}

size_t gw_aws_format_status_json(char *out, size_t cap)
{
    size_t n = 0u;
    if (s_lock != NULL && xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        n = aws_iot_format_status_json(&s_state, s_mdns_host, out, cap);
        xSemaphoreGive(s_lock);
    }
    return n;
}
