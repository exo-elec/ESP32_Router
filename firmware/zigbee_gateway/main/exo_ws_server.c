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

#include "zigbee_gateway.h"

static const char *TAG = "EXO_WS";

#define EXO_WS_MAX_CLIENTS      4
#define EXO_WS_MAX_RX_FRAME     1024
#define EXO_WS_MAX_TX_FRAME     1280

static httpd_handle_t s_server = NULL;
static int s_client_fds[EXO_WS_MAX_CLIENTS];

typedef struct {
    httpd_handle_t hd;
    size_t         len;
    char           payload[EXO_WS_MAX_TX_FRAME];
} ws_bcast_work_t;

static void client_fds_reset(void)
{
    for (int i = 0; i < EXO_WS_MAX_CLIENTS; i++) {
        s_client_fds[i] = -1;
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
            return;
        }
    }
}

static void client_fd_remove(int fd)
{
    for (int i = 0; i < EXO_WS_MAX_CLIENTS; i++) {
        if (s_client_fds[i] == fd) {
            s_client_fds[i] = -1;
        }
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
    if ((ws_pkt.len == 0) || (ws_pkt.len >= EXO_WS_MAX_RX_FRAME)) {
        return ESP_OK;
    }

    char rx_buf[EXO_WS_MAX_RX_FRAME];
    char reply_buf[EXO_WS_MAX_TX_FRAME];
    ws_pkt.payload = (uint8_t *)rx_buf;
    ret = httpd_ws_recv_frame(req, &ws_pkt, ws_pkt.len);
    if (ret != ESP_OK) {
        return ret;
    }
    rx_buf[ws_pkt.len] = '\0';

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
             "{\"fw\":\"%s\",\"branch\":\"%s\",\"board\":\"%s\",\"zigbee_formed\":%s,"
             "\"pan_id\":%u,\"channel\":%u,\"zcl_reports_ok\":%lu,\"ep_seen_mask\":%u}",
             ESP32_ROUTER_FW_VER_STR,
             ESP32_ROUTER_BRANCH_NAME,
             ESP32_ROUTER_BOARD_NAME,
             formed ? "true" : "false",
             (unsigned)pan_id,
             (unsigned)channel,
             (unsigned long)reports_ok,
             (unsigned)ep_mask);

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

esp_err_t exo_ws_server_start(uint16_t port)
{
    if (s_server != NULL) {
        return ESP_OK;
    }
    client_fds_reset();

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = port;
    cfg.close_fn = on_close_fd;
    cfg.max_uri_handlers = 12;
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

    ESP_LOGI(TAG, "Listening on port %u (WS /vitals + REST /api/v1/*)", (unsigned)port);
    return ESP_OK;
}

void exo_ws_server_stop(void)
{
    if (s_server != NULL) {
        httpd_stop(s_server);
        s_server = NULL;
    }
    client_fds_reset();
}
