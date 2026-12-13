/*
 * SPDX-FileCopyrightText: 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 *
 * Rebased on official ESP-IDF v5.5.6 examples/protocols/http_server/ws_echo_server/main/ws_echo_server.c
 * (httpd_ws_recv_frame + httpd_queue_work + httpd_ws_send_frame_async).
 *
 * Serves:
 *   WS   /vitals               - EFR32_Flutter live telemetry JSON + flash_zone/ir/plug commands
 *   GET  /api/v1/status        - Gateway & Zigbee network status JSON
 *   GET  /api/v1/test/report   - Deterministic 7-gate EFR32 HIL/RF test harness report JSON
 *   POST /api/v1/permit-join   - Open Zigbee 3.0 network steering (180 s) & arm join latency timer
 *   POST /api/v1/test/start    - Start a fresh RF or HIL EFR32 test run
 */
#include "exo_ws_server.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "aws_iot_client.h"
#include "ble_setup_gatt.h"
#include "lan_plug_client.h"
#include "zigbee_gateway.h"

static const char *TAG = "WS_SERVER";

#define EXO_WS_MAX_CLIENTS      8
#define EXO_WS_MAX_RX_FRAME     1024
#define EXO_WS_MAX_TX_FRAME     2048
#define WS_PING_INTERVAL_US     15000000ULL
#define WS_MAX_MISSED_PONGS     3u

static httpd_handle_t s_server = NULL;
static int s_client_fds[EXO_WS_MAX_CLIENTS];
static uint8_t s_client_missed_pongs[EXO_WS_MAX_CLIENTS];
static esp_timer_handle_t s_ping_timer = NULL;

typedef struct {
    httpd_handle_t hd;
    size_t         len;
    char           payload[EXO_WS_MAX_TX_FRAME];
} ws_bcast_work_t;

static void client_fds_reset(void)
{
    for (int i = 0; i < EXO_WS_MAX_CLIENTS; i++) {
        s_client_fds[i] = -1;
        s_client_missed_pongs[i] = 0u;
    }
}

uint8_t exo_ws_server_client_count(void)
{
    uint8_t n = 0;
    for (int i = 0; i < EXO_WS_MAX_CLIENTS; i++) {
        if (s_client_fds[i] >= 0) {
            n++;
        }
    }
    return n;
}

static void client_fd_register(int fd)
{
    for (int i = 0; i < EXO_WS_MAX_CLIENTS; i++) {
        if (s_client_fds[i] == fd) {
            return;
        }
    }
    for (int i = 0; i < EXO_WS_MAX_CLIENTS; i++) {
        if (s_client_fds[i] < 0) {
            s_client_fds[i] = fd;
            s_client_missed_pongs[i] = 0u;
            return;
        }
    }
}

static void client_fd_remove(int fd)
{
    for (int i = 0; i < EXO_WS_MAX_CLIENTS; i++) {
        if (s_client_fds[i] == fd) {
            s_client_fds[i] = -1;
            s_client_missed_pongs[i] = 0u;
        }
    }
}

static void client_fd_mark_pong(int fd)
{
    for (int i = 0; i < EXO_WS_MAX_CLIENTS; i++) {
        if (s_client_fds[i] == fd) {
            s_client_missed_pongs[i] = 0u;
            return;
        }
    }
}

static void ws_ping_work_cb(void *arg)
{
    httpd_handle_t hd = (httpd_handle_t)arg;
    char ts_buf[16];
    int ts_len = snprintf(ts_buf, sizeof(ts_buf), "%lu", (unsigned long)exo_gw_now_ms());
    if (ts_len <= 0) {
        return;
    }
    httpd_ws_frame_t ping;
    memset(&ping, 0, sizeof(ping));
    ping.payload = (uint8_t *)ts_buf;
    ping.len = (size_t)ts_len;
    ping.type = HTTPD_WS_TYPE_PING;

    for (int i = 0; i < EXO_WS_MAX_CLIENTS; i++) {
        int fd = s_client_fds[i];
        if (fd < 0) {
            continue;
        }
        if (httpd_ws_get_fd_info(hd, fd) != HTTPD_WS_CLIENT_WEBSOCKET) {
            s_client_fds[i] = -1;
            s_client_missed_pongs[i] = 0u;
            continue;
        }
        if (s_client_missed_pongs[i] >= WS_MAX_MISSED_PONGS) {
            ESP_LOGW(TAG, "Evicting unresponsive WebSocket client fd=%d", fd);
            s_client_fds[i] = -1;
            s_client_missed_pongs[i] = 0u;
            (void)httpd_sess_trigger_close(hd, fd);
            continue;
        }
        s_client_missed_pongs[i]++;
        if (httpd_ws_send_frame_async(hd, fd, &ping) != ESP_OK) {
            s_client_fds[i] = -1;
            s_client_missed_pongs[i] = 0u;
        }
    }
}

static void ws_ping_timer_cb(void *arg)
{
    (void)arg;
    if ((s_server != NULL) && (exo_ws_server_client_count() > 0u)) {
        (void)httpd_queue_work(s_server, ws_ping_work_cb, s_server);
    }
}

static void on_close_fd(httpd_handle_t hd, int sockfd)
{
    (void)hd;
    client_fd_remove(sockfd);
}

static void ws_async_broadcast_cb(void *arg)
{
    ws_bcast_work_t *work = (ws_bcast_work_t *)arg;
    httpd_ws_frame_t pkt;

    memset(&pkt, 0, sizeof(pkt));
    pkt.payload = (uint8_t *)work->payload;
    pkt.len = work->len;
    pkt.type = HTTPD_WS_TYPE_TEXT;

    for (int i = 0; i < EXO_WS_MAX_CLIENTS; i++) {
        int fd = s_client_fds[i];
        if (fd >= 0) {
            if (httpd_ws_get_fd_info(work->hd, fd) == HTTPD_WS_CLIENT_WEBSOCKET) {
                if (httpd_ws_send_frame_async(work->hd, fd, &pkt) != ESP_OK) {
                    s_client_fds[i] = -1;
                }
            } else {
                s_client_fds[i] = -1;
            }
        }
    }
    free(work);
}

void exo_ws_server_broadcast_text(const char *json_str, size_t len)
{
    if ((s_server == NULL) || (json_str == NULL) || (len == 0) || (len >= EXO_WS_MAX_TX_FRAME)) {
        return;
    }
    ws_bcast_work_t *work = (ws_bcast_work_t *)malloc(sizeof(ws_bcast_work_t));
    if (work == NULL) {
        return;
    }
    work->hd = s_server;
    work->len = len;
    memcpy(work->payload, json_str, len);
    work->payload[len] = '\0';
    if (httpd_queue_work(s_server, ws_async_broadcast_cb, work) != ESP_OK) {
        free(work);
    }
}

static esp_err_t ws_vitals_handler(httpd_req_t *req)
{
    if (req->method == HTTP_GET) {
        int fd = httpd_req_to_sockfd(req);
        client_fd_register(fd);
        ESP_LOGI(TAG, "WebSocket client connected on /vitals (fd=%d)", fd);
        exo_gw_publish_current_vitals();
        return ESP_OK;
    }

    httpd_ws_frame_t ws_pkt;
    memset(&ws_pkt, 0, sizeof(ws_pkt));
    ws_pkt.type = HTTPD_WS_TYPE_TEXT;

    esp_err_t ret = httpd_ws_recv_frame(req, &ws_pkt, 0);
    if (ret != ESP_OK) {
        return ret;
    }
    if (ws_pkt.type == HTTPD_WS_TYPE_CLOSE) {
        client_fd_remove(httpd_req_to_sockfd(req));
        return ESP_OK;
    }
    if (ws_pkt.len >= EXO_WS_MAX_RX_FRAME) {
        return ESP_OK;
    }

    char rx_buf[EXO_WS_MAX_RX_FRAME];
    char reply_buf[EXO_WS_MAX_TX_FRAME];
    rx_buf[0] = '\0';
    if (ws_pkt.len > 0) {
        ws_pkt.payload = (uint8_t *)rx_buf;
        ret = httpd_ws_recv_frame(req, &ws_pkt, ws_pkt.len);
        if (ret != ESP_OK) {
            return ret;
        }
        rx_buf[ws_pkt.len] = '\0';
    }

    if (ws_pkt.type == HTTPD_WS_TYPE_PING) {
        httpd_ws_frame_t pong;
        memset(&pong, 0, sizeof(pong));
        pong.type = HTTPD_WS_TYPE_PONG;
        pong.payload = (uint8_t *)rx_buf;
        pong.len = ws_pkt.len;
        return httpd_ws_send_frame(req, &pong);
    }
    if (ws_pkt.type == HTTPD_WS_TYPE_PONG) {
        client_fd_mark_pong(httpd_req_to_sockfd(req));
        if (ws_pkt.len > 0) {
            uint32_t sent_ms = (uint32_t)strtoul(rx_buf, NULL, 10);
            uint32_t delta = (uint32_t)(exo_gw_now_ms() - sent_ms);
            if (delta < 30000UL) {
                gw_mesh_record_ws_rtt((uint16_t)delta);
            }
        }
        return ESP_OK;
    }
    if (ws_pkt.len == 0) {
        return ESP_OK;
    }

    exo_gw_runtime_t *rt = exo_gw_get_runtime();
    size_t reply_len = 0;
    if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        reply_len = ws_codec_handle_client_json(&rt->ws_codec,
                                                rx_buf,
                                                ws_pkt.len,
                                                reply_buf,
                                                sizeof(reply_buf));
        xSemaphoreGive(rt->lock);
    }

    if (reply_len > 0) {
        httpd_ws_frame_t resp;
        memset(&resp, 0, sizeof(resp));
        resp.payload = (uint8_t *)reply_buf;
        resp.len = reply_len;
        resp.type = HTTPD_WS_TYPE_TEXT;
        return httpd_ws_send_frame(req, &resp);
    }
    return ESP_OK;
}

static esp_err_t api_status_handler(httpd_req_t *req)
{
    char buf[384];
    exo_gw_runtime_t *rt = exo_gw_get_runtime();
    uint16_t pan_id = 0;
    uint8_t channel = 0;
    bool formed = false;
    uint32_t reports_ok = 0;
    uint8_t ep_mask = 0;

    if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        pan_id = rt->pan_id;
        channel = rt->channel;
        formed = rt->network_formed;
        reports_ok = rt->zcl.reports_ok;
        ep_mask = rt->zcl.ep_seen_mask;
        xSemaphoreGive(rt->lock);
    }

    snprintf(buf, sizeof(buf),
             "{\"fw\":\"%s\",\"device_id\":\"%s\",\"mdns_host\":\"%s.local\","
             "\"branch\":\"%s\",\"board\":\"%s\",\"zigbee_formed\":%s,"
             "\"pan_id\":%u,\"channel\":%u,\"zcl_reports_ok\":%lu,\"ep_seen_mask\":%u,"
             "\"aws_connected\":%s}",
             ESP32_ROUTER_FW_VER_STR,
             gw_device_id(),
             gw_mdns_hostname(),
             ESP32_ROUTER_BRANCH_NAME,
             ESP32_ROUTER_BOARD_NAME,
             formed ? "true" : "false",
             (unsigned)pan_id,
             (unsigned)channel,
             (unsigned long)reports_ok,
             (unsigned)ep_mask,
             gw_aws_is_connected() ? "true" : "false");

    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, buf);
}

static esp_err_t api_test_report_handler(httpd_req_t *req)
{
    char buf[EXO_WS_MAX_TX_FRAME];
    exo_gw_runtime_t *rt = exo_gw_get_runtime();
    size_t len = 0;

    if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        len = efr32_test_harness_format_json(&rt->test_harness,
                                             &rt->zcl,
                                             &rt->uart_mux,
                                             &rt->ws_codec,
                                             buf,
                                             sizeof(buf));
        xSemaphoreGive(rt->lock);
    }
    if (len == 0) {
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, (ssize_t)len);
}

static esp_err_t api_permit_join_handler(httpd_req_t *req)
{
    esp_err_t err = exo_gw_open_permit_join(180);
    httpd_resp_set_type(req, "application/json");
    if (err != ESP_OK) {
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"permit_join_failed\"}");
    }
    return httpd_resp_sendstr(req, "{\"ok\":true,\"duration_s\":180}");
}

static esp_err_t api_test_start_handler(httpd_req_t *req)
{
    uint8_t mode = EFR32_TEST_MODE_RF_ONLY;
    if (strstr(req->uri, "mode=hil") != NULL) {
        mode = EFR32_TEST_MODE_FULL_HIL;
    }
    exo_gw_runtime_t *rt = exo_gw_get_runtime();
    if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        zcl_efr32_init(&rt->zcl);
        efr32_uart_mux_init(&rt->uart_mux);
        ws_codec_init(&rt->ws_codec);
        efr32_test_harness_start(&rt->test_harness, mode, 0u, exo_gw_now_ms());
        xSemaphoreGive(rt->lock);
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, mode == EFR32_TEST_MODE_FULL_HIL
                                       ? "{\"ok\":true,\"mode\":\"hil\"}"
                                       : "{\"ok\":true,\"mode\":\"rf\"}");
}

static esp_err_t api_info_handler(httpd_req_t *req)
{
    char buf[768];
    size_t len = exo_gw_format_info_json(buf, sizeof(buf));
    if (len == 0) {
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, (ssize_t)len);
}

static esp_err_t api_diag_handler(httpd_req_t *req)
{
    char buf[1536];
    size_t len = exo_gw_format_diag_json(buf, sizeof(buf));
    if (len == 0) {
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, (ssize_t)len);
}

static esp_err_t api_diag_clear_handler(httpd_req_t *req)
{
    esp_err_t err = exo_gw_clear_all_dtcs();
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, (err == ESP_OK) ? "{\"ok\":true,\"cleared\":true}"
                                                   : "{\"ok\":false,\"error\":\"persist_failed\"}");
}

static esp_err_t api_debug_handler(httpd_req_t *req)
{
    char buf[1024];
    size_t len = exo_gw_format_debug_json(buf, sizeof(buf));
    if (len == 0) {
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, (ssize_t)len);
}

static esp_err_t api_time_sync_handler(httpd_req_t *req)
{
    uint32_t utc_s = 0;
    const char *q = strstr(req->uri, "utc=");
    if (q != NULL) {
        utc_s = (uint32_t)strtoul(q + 4, NULL, 10);
    } else if (req->content_len > 0 && req->content_len < 128) {
        char body[128];
        int r = httpd_req_recv(req, body, (size_t)req->content_len);
        if (r > 0) {
            body[r] = '\0';
            const char *p = strstr(body, "utc");
            if (p != NULL) {
                while (*p != '\0' && (*p < '0' || *p > '9')) {
                    p++;
                }
                utc_s = (uint32_t)strtoul(p, NULL, 10);
            }
        }
    }
    esp_err_t err = exo_gw_sync_utc(utc_s);
    httpd_resp_set_type(req, "application/json");
    if (err != ESP_OK) {
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"invalid_utc\"}");
    }
    char resp[96];
    snprintf(resp, sizeof(resp), "{\"ok\":true,\"utc_s\":%lu}", (unsigned long)utc_s);
    return httpd_resp_sendstr(req, resp);
}

static esp_err_t api_mesh_handler(httpd_req_t *req)
{
    char *buf = (char *)malloc(EXO_WS_MAX_TX_FRAME);
    if (buf == NULL) {
        return httpd_resp_send_500(req);
    }
    size_t len = gw_mesh_format_json(buf, EXO_WS_MAX_TX_FRAME);
    esp_err_t err;
    if (len == 0u) {
        free(buf);
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, "application/json");
    err = httpd_resp_send(req, buf, (ssize_t)len);
    free(buf);
    return err;
}

static esp_err_t api_mesh_scan_handler(httpd_req_t *req)
{
    esp_err_t err = gw_mesh_scan(0x0000u);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, (err == ESP_OK) ? "{\"ok\":true}" : "{\"ok\":false}");
}

static esp_err_t api_rules_get_handler(httpd_req_t *req)
{
    char buf[1024];
    size_t len = gw_rules_format_json(buf, sizeof(buf));
    if (len == 0u) {
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, (ssize_t)len);
}

static esp_err_t api_rules_post_handler(httpd_req_t *req)
{
    char qbuf[160];
    char op[16] = {0};
    char vbuf[24] = {0};
    httpd_resp_set_type(req, "application/json");
    if ((httpd_req_get_url_query_str(req, qbuf, sizeof(qbuf)) != ESP_OK) ||
        (httpd_query_key_value(qbuf, "op", op, sizeof(op)) != ESP_OK)) {
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"missing_op\"}");
    }
    if (strcmp(op, "add") == 0) {
        uint8_t trig = 0u, ep = 1u, act = 1u, cd = 10u;
        uint16_t sh = 0u;
        if (httpd_query_key_value(qbuf, "trig", vbuf, sizeof(vbuf)) == ESP_OK) trig = (uint8_t)atoi(vbuf);
        if (httpd_query_key_value(qbuf, "short", vbuf, sizeof(vbuf)) == ESP_OK) sh = (uint16_t)strtoul(vbuf, NULL, 0);
        if (httpd_query_key_value(qbuf, "ep", vbuf, sizeof(vbuf)) == ESP_OK) ep = (uint8_t)atoi(vbuf);
        if (httpd_query_key_value(qbuf, "act", vbuf, sizeof(vbuf)) == ESP_OK) act = (uint8_t)atoi(vbuf);
        if (httpd_query_key_value(qbuf, "cd", vbuf, sizeof(vbuf)) == ESP_OK) cd = (uint8_t)atoi(vbuf);
        uint8_t id = gw_rule_add(trig, sh, ep, act, cd);
        char resp[64];
        snprintf(resp, sizeof(resp), "{\"ok\":%s,\"id\":%u}", (id > 0u) ? "true" : "false", (unsigned)id);
        return httpd_resp_sendstr(req, resp);
    }
    if (httpd_query_key_value(qbuf, "id", vbuf, sizeof(vbuf)) == ESP_OK) {
        uint8_t id = (uint8_t)atoi(vbuf);
        esp_err_t err = ESP_ERR_INVALID_ARG;
        if (strcmp(op, "del") == 0) err = gw_rule_delete(id);
        else if (strcmp(op, "en") == 0) err = gw_rule_set_enabled(id, true);
        else if (strcmp(op, "dis") == 0) err = gw_rule_set_enabled(id, false);
        return httpd_resp_sendstr(req, (err == ESP_OK) ? "{\"ok\":true}" : "{\"ok\":false}");
    }
    return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"bad_args\"}");
}

static esp_err_t api_lan_plugs_get_handler(httpd_req_t *req)
{
    char buf[EXO_WS_MAX_TX_FRAME];
    size_t len = gw_lan_plugs_format_json(buf, sizeof(buf));
    if (len == 0u) {
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, (ssize_t)len);
}

static esp_err_t api_lan_plugs_post_handler(httpd_req_t *req)
{
    char qbuf[256];
    char op[16] = {0};
    char vbuf[40] = {0};
    httpd_resp_set_type(req, "application/json");
    if ((httpd_req_get_url_query_str(req, qbuf, sizeof(qbuf)) != ESP_OK) ||
        (httpd_query_key_value(qbuf, "op", op, sizeof(op)) != ESP_OK)) {
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"missing_op\"}");
    }
    if (strcmp(op, "add") == 0) {
        char proto_s[16] = {0}, ip[20] = {0}, name[24] = {0}, dev_id[32] = {0}, lkey[36] = {0};
        uint16_t port = 0u;
        uint8_t ep = 1u, ver = 0u;
        (void)httpd_query_key_value(qbuf, "proto", proto_s, sizeof(proto_s));
        (void)httpd_query_key_value(qbuf, "ip", ip, sizeof(ip));
        if (httpd_query_key_value(qbuf, "port", vbuf, sizeof(vbuf)) == ESP_OK) port = (uint16_t)atoi(vbuf);
        if (httpd_query_key_value(qbuf, "ep", vbuf, sizeof(vbuf)) == ESP_OK) ep = (uint8_t)atoi(vbuf);
        if (httpd_query_key_value(qbuf, "ver", vbuf, sizeof(vbuf)) == ESP_OK) ver = (uint8_t)atoi(vbuf);
        (void)httpd_query_key_value(qbuf, "name", name, sizeof(name));
        (void)httpd_query_key_value(qbuf, "dev_id", dev_id, sizeof(dev_id));
        (void)httpd_query_key_value(qbuf, "key", lkey, sizeof(lkey));
        uint8_t id = gw_lan_plug_add(lan_plug_proto_from_name(proto_s), ip, port, ep, ver, name, dev_id, lkey);
        char resp[64];
        snprintf(resp, sizeof(resp), "{\"ok\":%s,\"id\":%u}", (id > 0u) ? "true" : "false", (unsigned)id);
        return httpd_resp_sendstr(req, resp);
    }
    if (strcmp(op, "cmd") == 0 && httpd_query_key_value(qbuf, "id", vbuf, sizeof(vbuf)) == ESP_OK) {
        uint8_t id = (uint8_t)atoi(vbuf);
        uint8_t act = 2u;
        if (httpd_query_key_value(qbuf, "act", vbuf, sizeof(vbuf)) == ESP_OK) act = (uint8_t)atoi(vbuf);
        esp_err_t err = gw_lan_plug_cmd(id, act);
        return httpd_resp_sendstr(req, (err == ESP_OK) ? "{\"ok\":true}" : "{\"ok\":false}");
    }
    if (strcmp(op, "del") == 0 && httpd_query_key_value(qbuf, "id", vbuf, sizeof(vbuf)) == ESP_OK) {
        esp_err_t err = gw_lan_plug_delete((uint8_t)atoi(vbuf));
        return httpd_resp_sendstr(req, (err == ESP_OK) ? "{\"ok\":true}" : "{\"ok\":false}");
    }
    return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"bad_args\"}");
}

static esp_err_t api_lan_plugs_scan_handler(httpd_req_t *req)
{
    esp_err_t err = gw_lan_plug_scan();
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, (err == ESP_OK) ? "{\"ok\":true}" : "{\"ok\":false}");
}

static esp_err_t api_aws_get_handler(httpd_req_t *req)
{
    char buf[512];
    size_t len = gw_aws_format_status_json(buf, sizeof(buf));
    if (len == 0u) {
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, (ssize_t)len);
}

static esp_err_t api_aws_post_handler(httpd_req_t *req)
{
    char qbuf[200];
    char ep[96] = {0};
    char vbuf[16] = {0};
    uint16_t port = 8883u;
    bool en = true;
    httpd_resp_set_type(req, "application/json");
    if (httpd_req_get_url_query_str(req, qbuf, sizeof(qbuf)) != ESP_OK) {
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"missing_query\"}");
    }
    (void)httpd_query_key_value(qbuf, "endpoint", ep, sizeof(ep));
    if (httpd_query_key_value(qbuf, "port", vbuf, sizeof(vbuf)) == ESP_OK) port = (uint16_t)atoi(vbuf);
    if (httpd_query_key_value(qbuf, "en", vbuf, sizeof(vbuf)) == ESP_OK) en = (atoi(vbuf) != 0);
    esp_err_t err = gw_aws_set_config(ep, port, en);
    return httpd_resp_sendstr(req, (err == ESP_OK) ? "{\"ok\":true}" : "{\"ok\":false}");
}

static esp_err_t api_ble_get_handler(httpd_req_t *req)
{
    char buf[384];
    size_t len = gw_ble_setup_format_json(buf, sizeof(buf));
    if (len == 0u) {
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, (ssize_t)len);
}

static esp_err_t api_ble_post_handler(httpd_req_t *req)
{
    char qbuf[64];
    char vbuf[16] = {0};
    bool en = true;
    if (httpd_req_get_url_query_str(req, qbuf, sizeof(qbuf)) == ESP_OK &&
        httpd_query_key_value(qbuf, "adv", vbuf, sizeof(vbuf)) == ESP_OK) {
        en = (atoi(vbuf) != 0);
    }
    esp_err_t err = gw_ble_setup_set_advertising(en);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, (err == ESP_OK) ? "{\"ok\":true}" : "{\"ok\":false}");
}

esp_err_t exo_ws_server_start(uint16_t port)
{
    if (s_server != NULL) {
        return ESP_OK;
    }
    client_fds_reset();

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = port;
    cfg.close_fn = on_close_fd;
    cfg.max_open_sockets = 10;
    cfg.lru_purge_enable = true;
    cfg.max_uri_handlers = 24;
    cfg.stack_size = 8192;

    esp_err_t err = httpd_start(&s_server, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start HTTP/WS server on port %u: %s", port, esp_err_to_name(err));
        return err;
    }

    static const httpd_uri_t uri_ws = {
        .uri = "/vitals",
        .method = HTTP_GET,
        .handler = ws_vitals_handler,
        .user_ctx = NULL,
        .is_websocket = true,
        .handle_ws_control_frames = true,
    };
    static const httpd_uri_t uri_status = {
        .uri = "/api/v1/status",
        .method = HTTP_GET,
        .handler = api_status_handler,
    };
    static const httpd_uri_t uri_info = {
        .uri = "/api/v1/info",
        .method = HTTP_GET,
        .handler = api_info_handler,
    };
    static const httpd_uri_t uri_diag = {
        .uri = "/api/v1/diag",
        .method = HTTP_GET,
        .handler = api_diag_handler,
    };
    static const httpd_uri_t uri_diag_clear = {
        .uri = "/api/v1/diag/clear",
        .method = HTTP_POST,
        .handler = api_diag_clear_handler,
    };
    static const httpd_uri_t uri_debug = {
        .uri = "/api/v1/debug",
        .method = HTTP_GET,
        .handler = api_debug_handler,
    };
    static const httpd_uri_t uri_time = {
        .uri = "/api/v1/time",
        .method = HTTP_POST,
        .handler = api_time_sync_handler,
    };
    static const httpd_uri_t uri_report = {
        .uri = "/api/v1/test/report",
        .method = HTTP_GET,
        .handler = api_test_report_handler,
    };
    static const httpd_uri_t uri_permit = {
        .uri = "/api/v1/permit-join",
        .method = HTTP_POST,
        .handler = api_permit_join_handler,
    };
    static const httpd_uri_t uri_test_start = {
        .uri = "/api/v1/test/start",
        .method = HTTP_POST,
        .handler = api_test_start_handler,
    };
    static const httpd_uri_t uri_mesh = {
        .uri = "/api/v1/mesh",
        .method = HTTP_GET,
        .handler = api_mesh_handler,
    };
    static const httpd_uri_t uri_mesh_scan = {
        .uri = "/api/v1/mesh/scan",
        .method = HTTP_POST,
        .handler = api_mesh_scan_handler,
    };
    static const httpd_uri_t uri_rules_get = {
        .uri = "/api/v1/rules",
        .method = HTTP_GET,
        .handler = api_rules_get_handler,
    };
    static const httpd_uri_t uri_rules_post = {
        .uri = "/api/v1/rules",
        .method = HTTP_POST,
        .handler = api_rules_post_handler,
    };
    static const httpd_uri_t uri_lan_plugs_get = {
        .uri = "/api/v1/lan-plugs",
        .method = HTTP_GET,
        .handler = api_lan_plugs_get_handler,
    };
    static const httpd_uri_t uri_lan_plugs_post = {
        .uri = "/api/v1/lan-plugs",
        .method = HTTP_POST,
        .handler = api_lan_plugs_post_handler,
    };
    static const httpd_uri_t uri_lan_plugs_scan = {
        .uri = "/api/v1/lan-plugs/scan",
        .method = HTTP_POST,
        .handler = api_lan_plugs_scan_handler,
    };
    static const httpd_uri_t uri_aws_get = {
        .uri = "/api/v1/aws",
        .method = HTTP_GET,
        .handler = api_aws_get_handler,
    };
    static const httpd_uri_t uri_aws_post = {
        .uri = "/api/v1/aws",
        .method = HTTP_POST,
        .handler = api_aws_post_handler,
    };
    static const httpd_uri_t uri_ble_get = {
        .uri = "/api/v1/ble",
        .method = HTTP_GET,
        .handler = api_ble_get_handler,
    };
    static const httpd_uri_t uri_ble_post = {
        .uri = "/api/v1/ble",
        .method = HTTP_POST,
        .handler = api_ble_post_handler,
    };

    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &uri_ws));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &uri_status));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &uri_info));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &uri_diag));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &uri_diag_clear));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &uri_debug));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &uri_time));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &uri_report));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &uri_permit));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &uri_test_start));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &uri_mesh));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &uri_mesh_scan));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &uri_rules_get));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &uri_rules_post));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &uri_lan_plugs_get));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &uri_lan_plugs_post));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &uri_lan_plugs_scan));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &uri_aws_get));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &uri_aws_post));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &uri_ble_get));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &uri_ble_post));

    if (s_ping_timer == NULL) {
        const esp_timer_create_args_t pt_args = {
            .callback = &ws_ping_timer_cb,
            .name = "ws_ping",
        };
        if (esp_timer_create(&pt_args, &s_ping_timer) == ESP_OK) {
            (void)esp_timer_start_periodic(s_ping_timer, WS_PING_INTERVAL_US);
        }
    }

    ESP_LOGI(TAG, "Listening on port %u (WS /vitals max %d clients + Ping/Pong RTT + REST /api/v1/*)",
             (unsigned)port, EXO_WS_MAX_CLIENTS);
    return ESP_OK;
}

void exo_ws_server_stop(void)
{
    if (s_ping_timer != NULL) {
        (void)esp_timer_stop(s_ping_timer);
        (void)esp_timer_delete(s_ping_timer);
        s_ping_timer = NULL;
    }
    if (s_server != NULL) {
        httpd_stop(s_server);
        s_server = NULL;
    }
    client_fds_reset();
}
