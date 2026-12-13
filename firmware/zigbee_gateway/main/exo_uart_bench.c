/*
 * SPDX-FileCopyrightText: 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 *
 * J4 UART0 (GPIO43 TX / GPIO44 RX @ 460800 8N1) EFR32 HIL bridge +
 * USB2 (USB-Serial-JTAG) dual-mode transport:
 *   - Boots in clean human ASCII `exo-gw> ` CLI mode (zero escape-sequence noise).
 *   - Automatically switches to CRC-32 `host_frame` v1 (0xA5 0x5A, Streams 1..5) upon
 *     receiving a valid binary frame from ESP32_HOST, redirecting ESP_LOG to Stream 5
 *     and serving Stream 1 Zigbee vitals, Stream 2 CLI, Stream 3 1 Hz telemetry, and
 *     Stream 4 binary RPC without frame/log interleaving.
 */
#include "exo_uart_bench.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/uart.h"
#include "driver/usb_serial_jtag.h"
#include "esp_console.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "10_phy/bsp_s3h2_v12.h"
#include "20_datalink/usb_host_link.h"
#include "40_transport/lan_plug_proto.h"
#include "aws_iot_client.h"
#include "ble_setup_gatt.h"
#include "exo_board_io.h"
#include "lan_plug_client.h"
#include "zigbee_gateway.h"

static const char *TAG = "EXO_BENCH";

static SemaphoreHandle_t s_usb_lock = NULL;
static usb_host_link_t   s_usb_link;
static vprintf_like_t    s_orig_vprintf = NULL;
static volatile bool     s_framed_flag = false;

/* ASCII mode line accumulator (human interactive exo-gw> CLI). */
static char   s_ascii_line[160];
static size_t s_ascii_len = 0;

/* Lock hierarchy invariant: ALWAYS `s_usb_lock` -> `rt->lock` (NEVER reverse).
 * Framed ESP_LOG hook uses non-blocking try-lock (timeout 0) so logging inside any mutex never deadlocks. */

static void usb_write_raw_str(const char *s)
{
    if (s != NULL) {
        size_t n = strlen(s);
        if (n > 0) {
            (void)usb_serial_jtag_write_bytes(s, n, pdMS_TO_TICKS(20));
        }
    }
}

static size_t usb_link_write_cb(const uint8_t *data, size_t len, void *user)
{
    (void)user;
    if ((data == NULL) || (len == 0u)) {
        return 0u;
    }
    int n = usb_serial_jtag_write_bytes(data, len, 0);
    return (n > 0) ? (size_t)n : 0u;
}

static int framed_log_vprintf(const char *fmt, va_list ap)
{
    char line[USB_LINK_LOG_SLOT_MAX];
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    if (n <= 0) {
        return 0;
    }
    size_t len = ((size_t)n >= sizeof(line)) ? (sizeof(line) - 1u) : (size_t)n;
    while ((len > 0u) && ((line[len - 1u] == '\n') || (line[len - 1u] == '\r'))) {
        len--;
    }
    if ((len > 0u) && (s_usb_lock != NULL)) {
        if (xSemaphoreTakeRecursive(s_usb_lock, 0) == pdTRUE) {
            (void)usb_host_link_push_log(&s_usb_link, line, (uint16_t)len);
            xSemaphoreGiveRecursive(s_usb_lock);
        }
    }
    return n;
}

static void usb_link_mode_cb_impl(uint8_t framed_active, void *user)
{
    (void)user;
    s_framed_flag = (framed_active != 0u);
    if (framed_active != 0u) {
        s_ascii_len = 0;
        if (s_orig_vprintf == NULL) {
            s_orig_vprintf = esp_log_set_vprintf(framed_log_vprintf);
        } else {
            (void)esp_log_set_vprintf(framed_log_vprintf);
        }
    } else {
        if (s_orig_vprintf != NULL) {
            (void)esp_log_set_vprintf(s_orig_vprintf);
        }
        usb_write_raw_str("\r\nexo-gw> ");
    }
}

static size_t format_netifs_json(char *out, size_t cap)
{
    size_t pos = 0;
    int n = snprintf(out, cap, "[");
    if ((n < 0) || ((size_t)n >= cap)) {
        return 0;
    }
    pos = (size_t)n;
    bool first = true;
    esp_netif_t *netif = NULL;
    while ((netif = esp_netif_next_unsafe(netif)) != NULL) {
        esp_netif_ip_info_t ip;
        const char *desc = esp_netif_get_desc(netif);
        if (esp_netif_get_ip_info(netif, &ip) == ESP_OK) {
            n = snprintf(out + pos, cap - pos,
                         "%s{\"netif\":\"%s\",\"ip\":\"" IPSTR "\",\"mask\":\"" IPSTR "\",\"gw\":\"" IPSTR "\"}",
                         first ? "" : ",",
                         desc ? desc : "?",
                         IP2STR(&ip.ip), IP2STR(&ip.netmask), IP2STR(&ip.gw));
            if ((n < 0) || ((size_t)n >= (cap - pos))) {
                break;
            }
            pos += (size_t)n;
            first = false;
        }
    }
    if ((pos + 2u) < cap) {
        out[pos++] = ']';
        out[pos] = '\0';
        return pos;
    }
    return 0;
}

static size_t format_zcl_vitals_json(char *out, size_t cap)
{
    exo_gw_runtime_t *rt = exo_gw_get_runtime();
    zcl_efr32_snapshot_t snap;
    size_t len = 0;

    if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        zcl_efr32_snapshot(&rt->zcl, &snap);
        len = ws_codec_format_vitals_json(&rt->ws_codec, &snap, out, cap);
        xSemaphoreGive(rt->lock);
    }
    return len;
}

static uint8_t usb_link_ctrl_cb_impl(uint8_t        cmd,
                                     const uint8_t *body,
                                     uint16_t       body_len,
                                     uint8_t       *reply_body,
                                     uint16_t       reply_cap,
                                     uint16_t      *out_reply_len,
                                     uint8_t       *out_post_action,
                                     void          *user)
{
    (void)user;
    *out_reply_len = 0u;
    *out_post_action = USB_LINK_POST_NONE;

    switch (cmd) {
    case USB_CTRL_CMD_GET_INFO: {
        size_t n = exo_gw_format_info_json((char *)reply_body, reply_cap);
        *out_reply_len = (uint16_t)n;
        return (n > 0u) ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BUSY;
    }
    case USB_CTRL_CMD_GET_DIAG: {
        size_t n = exo_gw_format_diag_json((char *)reply_body, reply_cap);
        *out_reply_len = (uint16_t)n;
        return (n > 0u) ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BUSY;
    }
    case USB_CTRL_CMD_CLEAR_DTC:
        return (exo_gw_clear_all_dtcs() == ESP_OK) ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BUSY;
    case USB_CTRL_CMD_GET_DEBUG: {
        size_t n = exo_gw_format_debug_json((char *)reply_body, reply_cap);
        *out_reply_len = (uint16_t)n;
        return (n > 0u) ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BUSY;
    }
    case USB_CTRL_CMD_SYNC_UTC: {
        if ((body == NULL) || (body_len != 4u)) {
            return HOST_CTRL_STATUS_BAD_ARGS;
        }
        uint32_t utc_s = (uint32_t)body[0]
                       | ((uint32_t)body[1] << 8u)
                       | ((uint32_t)body[2] << 16u)
                       | ((uint32_t)body[3] << 24u);
        return (exo_gw_sync_utc(utc_s) == ESP_OK) ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BAD_ARGS;
    }
    case USB_CTRL_CMD_PERMIT_JOIN: {
        uint8_t sec = ((body != NULL) && (body_len >= 1u)) ? body[0] : 180u;
        return (exo_gw_open_permit_join(sec) == ESP_OK) ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BUSY;
    }
    case USB_CTRL_CMD_TEST_START: {
        uint8_t mode = ((body != NULL) && (body_len >= 1u) && (body[0] == 1u))
                       ? EFR32_TEST_MODE_FULL_HIL : EFR32_TEST_MODE_RF_ONLY;
        exo_gw_runtime_t *rt = exo_gw_get_runtime();
        if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(100)) == pdTRUE) {
            zcl_efr32_init(&rt->zcl);
            efr32_uart_mux_init(&rt->uart_mux);
            ws_codec_init(&rt->ws_codec);
            efr32_test_harness_start(&rt->test_harness, mode, 0u, exo_gw_now_ms());
            xSemaphoreGive(rt->lock);
            return HOST_CTRL_STATUS_OK;
        }
        return HOST_CTRL_STATUS_BUSY;
    }
    case USB_CTRL_CMD_TEST_REPORT: {
        exo_gw_runtime_t *rt = exo_gw_get_runtime();
        size_t n = 0;
        if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(100)) == pdTRUE) {
            n = efr32_test_harness_format_json(&rt->test_harness, &rt->zcl, &rt->uart_mux,
                                               &rt->ws_codec, (char *)reply_body, reply_cap);
            xSemaphoreGive(rt->lock);
        }
        *out_reply_len = (uint16_t)n;
        return (n > 0u) ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BUSY;
    }
    case USB_CTRL_CMD_WIFI_CONNECT: {
        if ((body == NULL) || (body_len < 2u)) {
            return HOST_CTRL_STATUS_BAD_ARGS;
        }
        const char *ssid = (const char *)body;
        size_t ssid_len = strnlen(ssid, body_len);
        if ((ssid_len == 0u) || (ssid_len >= body_len)) {
            return HOST_CTRL_STATUS_BAD_ARGS;
        }
        const char *pass = "";
        if ((ssid_len + 1u) < body_len) {
            pass = (const char *)(body + ssid_len + 1u);
        }
        return (exo_gw_wifi_connect(ssid, pass) == ESP_OK) ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BAD_ARGS;
    }
    case USB_CTRL_CMD_CLEAN_REBOOT:
        *out_post_action = USB_LINK_POST_CLEAN_REBOOT;
        return HOST_CTRL_STATUS_OK;
    case USB_CTRL_CMD_GET_NET: {
        size_t n = format_netifs_json((char *)reply_body, reply_cap);
        *out_reply_len = (uint16_t)n;
        return (n > 0u) ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BUSY;
    }
    case USB_CTRL_CMD_GET_ZCL: {
        size_t n = format_zcl_vitals_json((char *)reply_body, reply_cap);
        *out_reply_len = (uint16_t)n;
        return (n > 0u) ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BUSY;
    }
    case USB_CTRL_CMD_PLUG_ONOFF: {
        if ((body == NULL) || (body_len != 4u)) {
            return HOST_CTRL_STATUS_BAD_ARGS;
        }
        uint16_t short_addr = (uint16_t)((uint16_t)body[0] | ((uint16_t)body[1] << 8u));
        uint8_t ep = body[2];
        uint8_t onoff = body[3];
        esp_err_t err = exo_gw_send_plug_onoff(short_addr, ep, onoff);
        return (err == ESP_OK) ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BAD_ARGS;
    }
    case USB_CTRL_CMD_GET_MESH: {
        size_t n = gw_mesh_format_json((char *)reply_body, reply_cap);
        *out_reply_len = (uint16_t)n;
        return (n > 0u) ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BUSY;
    }
    case USB_CTRL_CMD_MESH_SCAN: {
        if ((body != NULL) && (body_len == 3u)) {
            uint16_t target = (uint16_t)((uint16_t)body[0] | ((uint16_t)body[1] << 8u));
            esp_err_t err = gw_mesh_rf_ping(target, body[2]);
            return (err == ESP_OK) ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BUSY;
        }
        uint16_t target = 0x0000u;
        if ((body != NULL) && (body_len >= 2u)) {
            target = (uint16_t)((uint16_t)body[0] | ((uint16_t)body[1] << 8u));
        }
        esp_err_t err = gw_mesh_scan(target);
        return (err == ESP_OK) ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BUSY;
    }
    case USB_CTRL_CMD_GET_RULES: {
        size_t n = gw_rules_format_json((char *)reply_body, reply_cap);
        *out_reply_len = (uint16_t)n;
        return (n > 0u) ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BUSY;
    }
    case USB_CTRL_CMD_SET_RULE: {
        if ((body == NULL) || (body_len < 2u)) {
            return HOST_CTRL_STATUS_BAD_ARGS;
        }
        uint8_t op = body[0];
        uint8_t id = body[1];
        if (op == 1u) { /* add */
            if (body_len < 8u) {
                return HOST_CTRL_STATUS_BAD_ARGS;
            }
            uint8_t trig = body[2];
            uint16_t sh = (uint16_t)((uint16_t)body[3] | ((uint16_t)body[4] << 8u));
            uint8_t ep = body[5];
            uint8_t act = body[6];
            uint8_t cd = body[7];
            uint8_t new_id = gw_rule_add(trig, sh, ep, act, cd);
            if (new_id == 0u) {
                return HOST_CTRL_STATUS_BAD_ARGS;
            }
            reply_body[0] = new_id;
            *out_reply_len = 1u;
            return HOST_CTRL_STATUS_OK;
        }
        esp_err_t err = ESP_ERR_INVALID_ARG;
        if (op == 0u) err = gw_rule_delete(id);
        else if (op == 2u) err = gw_rule_set_enabled(id, true);
        else if (op == 3u) err = gw_rule_set_enabled(id, false);
        return (err == ESP_OK) ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BAD_ARGS;
    }
    case USB_CTRL_CMD_GET_LAN_PLUGS: {
        size_t n = gw_lan_plugs_format_json((char *)reply_body, reply_cap);
        *out_reply_len = (uint16_t)n;
        return (n > 0u) ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BUSY;
    }
    case USB_CTRL_CMD_SET_LAN_PLUG: {
        if ((body == NULL) || (body_len < 3u) || (body_len >= 240u)) {
            return HOST_CTRL_STATUS_BAD_ARGS;
        }
        char buf[240];
        memcpy(buf, body, body_len);
        buf[body_len] = '\0';
        char *parts[10] = {0};
        int np = 0;
        char *p = buf;
        while (np < 10) {
            parts[np++] = p;
            char *sep = strchr(p, '|');
            if (sep == NULL) break;
            *sep = '\0';
            p = sep + 1;
        }
        if (strcmp(parts[0], "add") == 0 && np >= 3) {
            uint8_t proto = lan_plug_proto_from_name(parts[1]);
            uint16_t port = (np >= 4 && parts[3][0]) ? (uint16_t)atoi(parts[3]) : 0u;
            uint8_t ep = (np >= 5 && parts[4][0]) ? (uint8_t)atoi(parts[4]) : 1u;
            uint8_t ver = (np >= 6 && parts[5][0]) ? (uint8_t)atoi(parts[5]) : 0u;
            const char *name = (np >= 7) ? parts[6] : "";
            const char *dev_id = (np >= 8) ? parts[7] : "";
            const char *lkey = (np >= 9) ? parts[8] : "";
            uint8_t id = gw_lan_plug_add(proto, parts[2], port, ep, ver, name, dev_id, lkey);
            if (id == 0u) return HOST_CTRL_STATUS_BAD_ARGS;
            reply_body[0] = id;
            *out_reply_len = 1u;
            return HOST_CTRL_STATUS_OK;
        }
        if (strcmp(parts[0], "del") == 0 && np >= 2) {
            return (gw_lan_plug_delete((uint8_t)atoi(parts[1])) == ESP_OK)
                       ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BAD_ARGS;
        }
        if (strcmp(parts[0], "cmd") == 0 && np >= 3) {
            return (gw_lan_plug_cmd((uint8_t)atoi(parts[1]), (uint8_t)atoi(parts[2])) == ESP_OK)
                       ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BAD_ARGS;
        }
        return HOST_CTRL_STATUS_BAD_ARGS;
    }
    case USB_CTRL_CMD_LAN_PLUG_SCAN: {
        return (gw_lan_plug_scan() == ESP_OK) ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BUSY;
    }
    case USB_CTRL_CMD_GET_AWS: {
        size_t n = gw_aws_format_status_json((char *)reply_body, reply_cap);
        *out_reply_len = (uint16_t)n;
        return (n > 0u) ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BUSY;
    }
    case USB_CTRL_CMD_SET_AWS: {
        if ((body == NULL) || (body_len < 4u)) {
            return HOST_CTRL_STATUS_BAD_ARGS;
        }
        if (body_len >= 4u && memcmp(body, "cfg|", 4u) == 0 && body_len < 160u) {
            char buf[160];
            memcpy(buf, body + 4u, body_len - 4u);
            buf[body_len - 4u] = '\0';
            char *p1 = strchr(buf, '|');
            uint16_t port = 8883u;
            bool en = true;
            if (p1 != NULL) {
                *p1++ = '\0';
                char *p2 = strchr(p1, '|');
                if (p2 != NULL) {
                    *p2++ = '\0';
                    en = (atoi(p2) != 0);
                }
                if (p1[0] != '\0') port = (uint16_t)atoi(p1);
            }
            return (gw_aws_set_config(buf, port, en) == ESP_OK)
                       ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BAD_ARGS;
        }
        if (body_len > 8u && memcmp(body, "pem|", 4u) == 0) {
            const char *sep = (const char *)memchr(body + 4u, '|', body_len - 4u);
            if (sep == NULL) return HOST_CTRL_STATUS_BAD_ARGS;
            char which[8] = {0};
            size_t wlen = (size_t)(sep - (const char *)(body + 4u));
            if (wlen == 0u || wlen >= sizeof(which)) return HOST_CTRL_STATUS_BAD_ARGS;
            memcpy(which, body + 4u, wlen);
            const char *pem = sep + 1;
            size_t plen = (size_t)((const char *)(body + body_len) - pem);
            char *tmp = (char *)malloc(plen + 1u);
            if (tmp == NULL) return HOST_CTRL_STATUS_BUSY;
            memcpy(tmp, pem, plen);
            tmp[plen] = '\0';
            esp_err_t err = gw_aws_store_pem(which, tmp, plen);
            free(tmp);
            return (err == ESP_OK) ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BAD_ARGS;
        }
        return HOST_CTRL_STATUS_BAD_ARGS;
    }
    case USB_CTRL_CMD_BLE_SETUP: {
        if ((body != NULL) && (body_len >= 1u)) {
            (void)gw_ble_setup_set_advertising(body[0] != 0u);
        }
        size_t n = gw_ble_setup_format_json((char *)reply_body, reply_cap);
        *out_reply_len = (uint16_t)n;
        return (n > 0u) ? HOST_CTRL_STATUS_OK : HOST_CTRL_STATUS_BUSY;
    }
    default:
        return HOST_CTRL_STATUS_UNKNOWN_CMD;
    }
}

static void usb_link_post_tx_cb_impl(uint8_t action, void *user)
{
    (void)user;
    if (action == USB_LINK_POST_CLEAN_REBOOT) {
        exo_gw_clean_reboot();
    }
}

static void usb_link_cli_rx_cb_impl(const uint8_t *data, uint16_t len, void *user)
{
    (void)user;
    if ((data == NULL) || (len == 0u)) {
        return;
    }
    char line[160];
    size_t n = (len >= sizeof(line)) ? (sizeof(line) - 1u) : (size_t)len;
    memcpy(line, data, n);
    line[n] = '\0';
    while ((n > 0u) && ((line[n - 1u] == '\r') || (line[n - 1u] == '\n'))) {
        line[--n] = '\0';
    }
    if (n == 0u) {
        return;
    }
    int cmd_ret = 0;
    esp_err_t err = esp_console_run(line, &cmd_ret);
    char ack[64];
    int alen = snprintf(ack, sizeof(ack), "CLI,%s,rc=%d\n", esp_err_to_name(err), cmd_ret);
    if (alen > 0) {
        (void)usb_host_link_push_cli(&s_usb_link, (const uint8_t *)ack, (size_t)alen);
    }
}

static void usb_link_ascii_cb_impl(uint8_t byte, void *user)
{
    (void)user;
    if ((byte == '\r') || (byte == '\n')) {
        usb_write_raw_str("\r\n");
        if (s_ascii_len > 0u) {
            s_ascii_line[s_ascii_len] = '\0';
            int ret = 0;
            esp_err_t err = esp_console_run(s_ascii_line, &ret);
            if (err == ESP_ERR_NOT_FOUND) {
                printf("Unrecognized command: %s\n", s_ascii_line);
            } else if (err != ESP_OK && err != ESP_ERR_INVALID_ARG) {
                printf("Command error: %s\n", esp_err_to_name(err));
            }
            fflush(stdout);
            s_ascii_len = 0u;
        }
        usb_write_raw_str("exo-gw> ");
    } else if ((byte == 0x08u) || (byte == 0x7Fu)) {
        if (s_ascii_len > 0u) {
            s_ascii_len--;
            usb_write_raw_str("\b \b");
        }
    } else if ((byte >= 0x20u) && (byte <= 0x7Eu)) {
        if ((s_ascii_len + 1u) < sizeof(s_ascii_line)) {
            s_ascii_line[s_ascii_len++] = (char)byte;
            (void)usb_serial_jtag_write_bytes(&byte, 1, pdMS_TO_TICKS(10));
        }
    }
}

/* ========================= Optional J4 UART0 EFR32 HIL Bridge ========================= */

#if CONFIG_EXO_EFR32_BENCH_UART_ENABLE
static void efr32_uart_rx_task(void *arg)
{
    (void)arg;
    uint8_t rx_chunk[128];
    efr32_uart_mux_rx_t rx_out;

    while (1) {
        int n = uart_read_bytes(BSP_EFR32_UART_PORT, rx_chunk, sizeof(rx_chunk), pdMS_TO_TICKS(50));
        uint32_t now_ms = exo_gw_now_ms();
        exo_gw_runtime_t *rt = exo_gw_get_runtime();
        bool vitals_updated = false;

        if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(50)) == pdTRUE) {
            if (n > 0) {
                for (int i = 0; i < n; i++) {
                    uint8_t evt = efr32_uart_mux_feed_byte(&rt->uart_mux, rx_chunk[i], now_ms, &rx_out);
                    if ((evt & EFR32_MUX_EVT_SYNC_FRAME) != 0u) {
                        if (rx_out.sync_frame.msg_type == EFR32_SYNC_MSG_VITALS) {
                            efr32_vitals_payload_t v;
                            if (efr32_sync_unpack_vitals(&rx_out.sync_frame, &v) == 0) {
                                (void)zcl_efr32_on_sync_vitals(&rt->zcl, &v, now_ms);
                                vitals_updated = true;
                            }
                        }
                    }
                }
            }
            (void)efr32_uart_mux_tick(&rt->uart_mux, now_ms);
            xSemaphoreGive(rt->lock);
        }

        if (vitals_updated) {
            exo_gw_publish_current_vitals();
        }
    }
}
#endif

esp_err_t exo_uart_bench_send_ping(void)
{
#if CONFIG_EXO_EFR32_BENCH_UART_ENABLE
    uint8_t wire[64];
    size_t wire_len = 0;
    static const uint8_t k_tag[3] = { 'E', 'X', 'O' };
    exo_gw_runtime_t *rt = exo_gw_get_runtime();
    int rc = -1;

    if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        rc = efr32_uart_mux_build_ping(&rt->uart_mux, k_tag, sizeof(k_tag), wire, sizeof(wire), &wire_len);
        xSemaphoreGive(rt->lock);
    }
    if ((rc != 0) || (wire_len == 0)) {
        return ESP_FAIL;
    }
    return (uart_write_bytes(BSP_EFR32_UART_PORT, wire, wire_len) == (int)wire_len) ? ESP_OK : ESP_FAIL;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t exo_uart_bench_send_get_version(void)
{
#if CONFIG_EXO_EFR32_BENCH_UART_ENABLE
    uint8_t wire[64];
    size_t wire_len = 0;
    exo_gw_runtime_t *rt = exo_gw_get_runtime();
    int rc = -1;

    if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        rc = efr32_uart_mux_build_get_version(&rt->uart_mux, wire, sizeof(wire), &wire_len);
        xSemaphoreGive(rt->lock);
    }
    if ((rc != 0) || (wire_len == 0)) {
        return ESP_FAIL;
    }
    return (uart_write_bytes(BSP_EFR32_UART_PORT, wire, wire_len) == (int)wire_len) ? ESP_OK : ESP_FAIL;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

/* ========================= Public USB2 Link Helpers ========================= */

void exo_usb_link_set_rcp_version(const char *ver)
{
    if (s_usb_lock == NULL) {
        return;
    }
    if (xSemaphoreTakeRecursive(s_usb_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        usb_host_link_set_rcp_version(&s_usb_link, ver);
        xSemaphoreGiveRecursive(s_usb_lock);
    }
}

void exo_usb_link_publish_sync_vitals(const uint8_t frame[EFR32_SYNC_FRAME_BYTES])
{
    if ((s_usb_lock == NULL) || (!s_framed_flag) || (frame == NULL)) {
        return;
    }
    if (xSemaphoreTakeRecursive(s_usb_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        (void)usb_host_link_push_relay(&s_usb_link, frame, EFR32_SYNC_FRAME_BYTES);
        xSemaphoreGiveRecursive(s_usb_lock);
    }
}

void exo_usb_link_publish_telemetry_1hz(void)
{
    if ((s_usb_lock == NULL) || (!s_framed_flag)) {
        return;
    }
    /* Format snapshot FIRST (acquires/releases rt->lock) so we preserve s_usb_lock -> rt->lock order. */
    gw_debug_monitor_t mon;
    if (gw_debug_monitor_read_coherent(&mon, 4u) == 0u) {
        return;
    }
    char buf[USB_LINK_TELEM_MAX];
    int n = snprintf(
        buf, sizeof(buf),
        "{\"t\":%lu,\"k\":\"gw_status\",\"fw\":\"%s\",\"seq\":%lu,\"loop\":%lu,"
        "\"heap\":%lu,\"min_heap\":%lu,\"rcp\":%u,\"zb\":%u,\"pan\":\"0x%04X\","
        "\"ch\":%u,\"eth\":%u,\"wifi\":%u,\"ws\":%u,\"efr\":\"0x%04X\","
        "\"occ\":%u,\"hr\":%.1f,\"rr\":%.1f,\"q\":%u,\"lqi\":%u,\"rssi\":%d,"
        "\"zcl_rx\":%lu,\"ws_tx\":%lu,\"mil\":%u,\"dtc_a\":%u,\"dtc_l\":%u}",
        (unsigned long)mon.pub_tick_ms,
        ESP32_ROUTER_FW_VER_STR,
        (unsigned long)mon.seq,
        (unsigned long)mon.loop_seq,
        (unsigned long)mon.free_heap_bytes,
        (unsigned long)mon.min_free_heap_bytes,
        (unsigned)mon.rcp_ready,
        (unsigned)mon.zb_formed,
        (unsigned)mon.zb_pan_id,
        (unsigned)mon.zb_channel,
        (unsigned)mon.eth_link_up,
        (unsigned)mon.wifi_link_up,
        (unsigned)mon.ws_clients,
        (unsigned)mon.efr32_short_addr,
        (unsigned)mon.efr32_occupied,
        (double)mon.hr_bpm_x10 / 10.0,
        (double)mon.rr_rpm_x10 / 10.0,
        (unsigned)mon.efr32_quality,
        (unsigned)mon.efr32_lqi,
        (int)mon.efr32_rssi_dbm,
        (unsigned long)mon.zcl_rx_seq,
        (unsigned long)mon.ws_tx_seq,
        (unsigned)mon.dtc_mil_on,
        (unsigned)mon.dtc_active_mask,
        (unsigned)mon.dtc_latched_mask);
    if ((n > 0) && ((size_t)n < sizeof(buf))) {
        if (xSemaphoreTakeRecursive(s_usb_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
            (void)usb_host_link_push_telemetry(&s_usb_link, buf, (uint16_t)n);
            xSemaphoreGiveRecursive(s_usb_lock);
        }
    }
}

bool exo_usb_link_is_framed(void)
{
    return s_framed_flag;
}

/* ========================= USB2 Console Commands ========================= */

static int cmd_status(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    exo_gw_runtime_t *rt = exo_gw_get_runtime();
    if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        printf("fw=%s hw=%s zb_formed=%u pan=0x%04x ch=%u zcl_ok=%lu ep_mask=0x%02x uart_hf=%lu uart_sync=%lu\n",
               ESP32_ROUTER_FW_VER_STR, ESP32_ROUTER_HW_REV_STR,
               rt->network_formed ? 1u : 0u,
               (unsigned)rt->pan_id, (unsigned)rt->channel,
               (unsigned long)rt->zcl.reports_ok, (unsigned)rt->zcl.ep_seen_mask,
               (unsigned long)rt->uart_mux.hf_frames_ok,
               (unsigned long)rt->uart_mux.sync_frames_ok);
        xSemaphoreGive(rt->lock);
    }
    return 0;
}

static int cmd_permit_join(int argc, char **argv)
{
    int sec = (argc >= 2) ? atoi(argv[1]) : 180;
    if (sec < 0) sec = 0;
    if (sec > 254) sec = 254;
    esp_err_t err = exo_gw_open_permit_join((uint8_t)sec);
    printf("permit-join %ds -> %s\n", sec, esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_test_start(int argc, char **argv)
{
    uint8_t mode = EFR32_TEST_MODE_RF_ONLY;
    if ((argc >= 2) && (strcmp(argv[1], "hil") == 0)) {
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
    printf("test-start mode=%s OK\n", mode == EFR32_TEST_MODE_FULL_HIL ? "hil" : "rf");
    return 0;
}

static int cmd_test_report(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    char buf[768];
    size_t len = 0;
    exo_gw_runtime_t *rt = exo_gw_get_runtime();
    if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        len = efr32_test_harness_format_json(&rt->test_harness, &rt->zcl, &rt->uart_mux, &rt->ws_codec,
                                             buf, sizeof(buf));
        xSemaphoreGive(rt->lock);
    }
    if (len > 0) {
        printf("%s\n", buf);
        return 0;
    }
    return 1;
}

static int cmd_efr_ping(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    esp_err_t err = exo_uart_bench_send_ping();
    printf("efr-ping -> %s\n", esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_efr_version(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    esp_err_t err = exo_uart_bench_send_get_version();
    printf("efr-version -> %s\n", esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_wifi(int argc, char **argv)
{
    if (argc < 2) {
        printf("Usage: wifi <ssid> [password]\n");
        return 1;
    }
    const char *pass = (argc >= 3) ? argv[2] : "";
    esp_err_t err = exo_gw_wifi_connect(argv[1], pass);
    printf("wifi connect '%s' (NVS persisted) -> %s\n", argv[1], esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_wifi_clear(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    esp_err_t err = exo_gw_wifi_clear();
    printf("wifi-clear -> %s\n", esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_net_status(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    exo_gw_runtime_t *rt = exo_gw_get_runtime();
    printf("eth_phy=%s speed=%uMbps duplex=%s eth_ip_up=%u wifi_ip_up=%u\n",
           rt->eth_phy_link_up ? "UP" : "DOWN",
           (unsigned)rt->eth_speed_mbps,
           rt->eth_full_duplex ? "full" : "half",
           rt->eth_link_up ? 1u : 0u,
           rt->wifi_link_up ? 1u : 0u);
    esp_netif_t *netif = NULL;
    while ((netif = esp_netif_next_unsafe(netif)) != NULL) {
        esp_netif_ip_info_t ip;
        const char *desc = esp_netif_get_desc(netif);
        if (esp_netif_get_ip_info(netif, &ip) == ESP_OK) {
            printf("netif=%s ip=" IPSTR " mask=" IPSTR " gw=" IPSTR "\n",
                   desc ? desc : "?", IP2STR(&ip.ip), IP2STR(&ip.netmask), IP2STR(&ip.gw));
        }
    }
    return 0;
}

static int cmd_led(int argc, char **argv)
{
    if (argc < 2) {
        printf("led mode=%s (usage: led <auto|on|off|blink>)\n",
               exo_board_io_mode_name(exo_board_io_get_mode()));
        return 0;
    }
    if (strcmp(argv[1], "auto") == 0) {
        exo_board_io_set_mode(EXO_LED_MODE_AUTO);
    } else if (strcmp(argv[1], "on") == 0) {
        exo_board_io_set_mode(EXO_LED_MODE_ON);
    } else if (strcmp(argv[1], "off") == 0) {
        exo_board_io_set_mode(EXO_LED_MODE_OFF);
    } else if (strcmp(argv[1], "blink") == 0) {
        exo_board_io_set_mode(EXO_LED_MODE_BLINK);
    } else {
        printf("Usage: led <auto|on|off|blink>\n");
        return 1;
    }
    printf("led mode -> %s (ESP_OK)\n", exo_board_io_mode_name(exo_board_io_get_mode()));
    return 0;
}

static int cmd_version_info(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    char buf[768];
    if (exo_gw_format_info_json(buf, sizeof(buf)) > 0) {
        printf("%s\n", buf);
        return 0;
    }
    return 1;
}

static int cmd_diag(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    char buf[1536];
    if (exo_gw_format_diag_json(buf, sizeof(buf)) > 0) {
        printf("%s\n", buf);
        return 0;
    }
    return 1;
}

static int cmd_dtc_clear(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    esp_err_t err = exo_gw_clear_all_dtcs();
    printf("dtc-clear -> %s\n", esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_dbg(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    char buf[1024];
    if (exo_gw_format_debug_json(buf, sizeof(buf)) > 0) {
        printf("%s\n", buf);
        return 0;
    }
    return 1;
}

static int cmd_prof(int argc, char **argv)
{
    if ((argc >= 2) && (strcmp(argv[1], "reset") == 0)) {
        gw_prof_reset();
        printf("prof reset -> ESP_OK\n");
        return 0;
    }
    printf("PROF,L");
    for (uint16_t i = 0; i < GW_PROF_SLOTS; i++) {
        printf(",%s=%lu", gw_prof_slot_name(i), (unsigned long)g_gw_prof_last_us[i]);
    }
    printf("\nPROF,M");
    for (uint16_t i = 0; i < GW_PROF_SLOTS; i++) {
        printf(",%s=%lu", gw_prof_slot_name(i), (unsigned long)g_gw_prof_max_us[i]);
    }
    printf("\n");
    return 0;
}

static int cmd_ftime(int argc, char **argv)
{
    if (argc < 2) {
        printf("Usage: ftime <unix_utc_seconds>\n");
        return 1;
    }
    uint32_t utc_s = (uint32_t)strtoul(argv[1], NULL, 10);
    esp_err_t err = exo_gw_sync_utc(utc_s);
    printf("ftime %lu -> %s\n", (unsigned long)utc_s, esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_persist_save(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    esp_err_t err = exo_gw_save_persist();
    printf("persist-save -> %s\n", esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_reboot(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    printf("reboot -> clean shutdown\n");
    fflush(stdout);
    exo_gw_clean_reboot();
    return 0;
}

/* Bench-only ZCL loopback injector: exercises zcl_efr32 -> Stream 1 sync_proto -> WS /vitals
 * without claiming physical RF reception (explicitly invoked by bench operator/test). */
static int cmd_zcl_sim(int argc, char **argv)
{
    if (argc < 6) {
        printf("Usage: zcl-sim <occ 0|1> <hr_bpm> <rr_rpm> <qual 0..100> <state 0..5> [ias_hex]\n");
        return 1;
    }
    uint8_t occ = (uint8_t)(atoi(argv[1]) != 0 ? 1u : 0u);
    float hr = (float)atof(argv[2]);
    float rr = (float)atof(argv[3]);
    float qual = (float)atof(argv[4]);
    uint16_t state = (uint16_t)atoi(argv[5]);
    uint16_t ias = (argc >= 7) ? (uint16_t)strtoul(argv[6], NULL, 0) : 0u;
    uint32_t now_ms = exo_gw_now_ms();

    exo_gw_runtime_t *rt = exo_gw_get_runtime();
    if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        (void)zcl_efr32_on_report_attr(&rt->zcl, 0xFFFEu, ZCL_EFR32_EP_OCCUPANCY_HR,
                                       ZCL_EFR32_CLUSTER_OCCUPANCY, ZCL_EFR32_ATTR_OCCUPANCY,
                                       &occ, 1u, 250u, -38, now_ms);
        (void)zcl_efr32_on_report_attr(&rt->zcl, 0xFFFEu, ZCL_EFR32_EP_OCCUPANCY_HR,
                                       ZCL_EFR32_CLUSTER_ANALOG_IN, ZCL_EFR32_ATTR_PRESENT_VALUE,
                                       (const uint8_t *)&hr, 4u, 250u, -38, now_ms);
        (void)zcl_efr32_on_report_attr(&rt->zcl, 0xFFFEu, ZCL_EFR32_EP_RESPIRATION,
                                       ZCL_EFR32_CLUSTER_ANALOG_IN, ZCL_EFR32_ATTR_PRESENT_VALUE,
                                       (const uint8_t *)&rr, 4u, 250u, -38, now_ms);
        (void)zcl_efr32_on_report_attr(&rt->zcl, 0xFFFEu, ZCL_EFR32_EP_SIGNAL_QUALITY,
                                       ZCL_EFR32_CLUSTER_ANALOG_IN, ZCL_EFR32_ATTR_PRESENT_VALUE,
                                       (const uint8_t *)&qual, 4u, 250u, -38, now_ms);
        (void)zcl_efr32_on_report_attr(&rt->zcl, 0xFFFEu, ZCL_EFR32_EP_SLEEP_STATE,
                                       ZCL_EFR32_CLUSTER_MULTISTATE, ZCL_EFR32_ATTR_PRESENT_VALUE,
                                       (const uint8_t *)&state, 2u, 250u, -38, now_ms);
        (void)zcl_efr32_on_ias_zone_notif(&rt->zcl, 0xFFFEu, ZCL_EFR32_EP_SAFETY_IAS,
                                          ias, 250u, -38, now_ms);
        rt->last_efr32_short = 0xFFFEu;
        xSemaphoreGive(rt->lock);
    }
    exo_gw_publish_current_vitals();
    printf("zcl-sim -> ESP_OK (occ=%u hr=%.1f rr=%.1f q=%.0f state=%u ias=0x%04x)\n",
           (unsigned)occ, hr, rr, qual, (unsigned)state, (unsigned)ias);
    return 0;
}

static int cmd_zcl_ext_sim(int argc, char **argv)
{
    if (argc < 8) {
        printf("Usage: zcl-ext-sim <posture 0..4> <tx_cm> <ty_cm> <zone 0..8> <rmssd_ms> <sdnn_ms> <pmv -3..3> [cosleep_cnt]\n");
        return 1;
    }
    zcl_exo_ext_telemetry_t in;
    zcl_exo_ext_telemetry_t decoded;
    uint8_t wire[ZCL_EXO_EXT_TELEM_BYTES];
    memset(&in, 0, sizeof(in));

    in.posture = (uint8_t)atoi(argv[1]);
    in.target_x_cm = (int16_t)atoi(argv[2]);
    in.target_y_cm = (int16_t)atoi(argv[3]);
    in.active_zone_type = (uint8_t)atoi(argv[4]);
    in.hrv_rmssd_ms_x10 = (uint16_t)(atof(argv[5]) * 10.0 + 0.5);
    in.hrv_sdnn_ms_x10 = (uint16_t)(atof(argv[6]) * 10.0 + 0.5);
    in.hvac_pmv_band = (int8_t)atoi(argv[7]);
    in.co_sleep_count = (argc >= 9) ? (uint8_t)atoi(argv[8]) : 0u;
    if (in.co_sleep_count > ZCL_EXO_MAX_CO_SLEEPERS) {
        in.co_sleep_count = ZCL_EXO_MAX_CO_SLEEPERS;
    }
    in.flags = (uint8_t)(ZCL_EXO_FLAG_TARGET_XY_VALID | ZCL_EXO_FLAG_PMV_VALID);
    if (in.co_sleep_count > 1u) {
        in.flags = (uint8_t)(in.flags | ZCL_EXO_FLAG_CO_SLEEP_GUARDED | ZCL_EXO_FLAG_CO_SLEEP_SEPARATED);
    }
    in.state_confidence = 91u;
    in.ddisp_um_x10 = 1850;
    in.branch_id = 2u;
    for (uint8_t i = 0u; i < in.co_sleep_count; i++) {
        in.co_sleepers[i].occupied = 1u;
        in.co_sleepers[i].hr_bpm = (uint8_t)(60u + (i * 5u));
        in.co_sleepers[i].rr_rpm = (uint8_t)(13u + i);
        in.co_sleepers[i].vital_state = 4u;
        in.co_sleepers[i].posture = in.posture;
        in.co_sleepers[i].spatially_separated = (in.co_sleep_count > 1u) ? 1u : 0u;
    }

    if ((zcl_exo_pack_ext_telemetry(&in, wire) != 0) ||
        (zcl_exo_unpack_ext_telemetry(wire, sizeof(wire), &decoded) != 0)) {
        printf("zcl-ext-sim -> pack/unpack failed\n");
        return 1;
    }

    exo_gw_runtime_t *rt = exo_gw_get_runtime();
    if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        (void)zcl_efr32_on_exo_ext_telemetry(&rt->zcl, 0xFFFEu, &decoded, 250u, -38, exo_gw_now_ms());
        rt->last_efr32_short = 0xFFFEu;
        xSemaphoreGive(rt->lock);
    }
    exo_gw_publish_current_vitals();
    printf("zcl-ext-sim -> ESP_OK (posture=%s pos=(%d,%d) zone=%u rmssd=%.1f pmv=%d cs=%u)\n",
           zcl_exo_posture_name(decoded.posture), (int)decoded.target_x_cm, (int)decoded.target_y_cm,
           (unsigned)decoded.active_zone_type, (double)decoded.hrv_rmssd_ms_x10 / 10.0,
           (int)decoded.hvac_pmv_band, (unsigned)decoded.co_sleep_count);
    return 0;
}

static int cmd_plug(int argc, char **argv)
{
    if (argc < 4) {
        printf("Usage: plug <short_hex> <ep> <on|off|toggle>\n");
        return 1;
    }
    uint16_t short_addr = (uint16_t)strtoul(argv[1], NULL, 0);
    uint8_t ep = (uint8_t)atoi(argv[2]);
    uint8_t onoff = 0xFFu;
    if (strcmp(argv[3], "off") == 0 || strcmp(argv[3], "0") == 0) {
        onoff = 0u;
    } else if (strcmp(argv[3], "on") == 0 || strcmp(argv[3], "1") == 0) {
        onoff = 1u;
    } else if (strcmp(argv[3], "toggle") == 0 || strcmp(argv[3], "2") == 0) {
        onoff = 2u;
    }
    if (onoff == 0xFFu) {
        printf("Usage: plug <short_hex> <ep> <on|off|toggle>\n");
        return 1;
    }
    esp_err_t err = exo_gw_send_plug_onoff(short_addr, ep, onoff);
    printf("plug 0x%04x ep=%u %s -> %s\n", (unsigned)short_addr, (unsigned)ep, argv[3], esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_mesh(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    char buf[2048];
    size_t n = gw_mesh_format_json(buf, sizeof(buf));
    if (n == 0u) {
        printf("{\"error\":\"mesh_format_overflow\"}\n");
        return 1;
    }
    printf("%s\n", buf);
    return 0;
}

static int cmd_mesh_scan(int argc, char **argv)
{
    uint16_t target = (argc >= 2) ? (uint16_t)strtoul(argv[1], NULL, 0) : 0x0000u;
    esp_err_t err = gw_mesh_scan(target);
    printf("mesh-scan 0x%04x -> %s\n", (unsigned)target, esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_rf_ping(int argc, char **argv)
{
    if (argc < 2) {
        printf("Usage: rf-ping <short_hex> [ep]\n");
        return 1;
    }
    uint16_t target = (uint16_t)strtoul(argv[1], NULL, 0);
    uint8_t ep = (argc >= 3) ? (uint8_t)atoi(argv[2]) : 1u;
    esp_err_t err = gw_mesh_rf_ping(target, ep);
    printf("rf-ping 0x%04x ep=%u -> %s\n", (unsigned)target, (unsigned)ep, esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_rules(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    char buf[1024];
    size_t n = gw_rules_format_json(buf, sizeof(buf));
    if (n == 0u) {
        printf("{\"error\":\"rules_format_overflow\"}\n");
        return 1;
    }
    printf("%s\n", buf);
    return 0;
}

static int cmd_rule_add(int argc, char **argv)
{
    if (argc < 5) {
        printf("Usage: rule-add <trig(1..6)> <short_hex> <ep> <off|on|toggle> [cooldown_s]\n");
        return 1;
    }
    uint8_t trig = (uint8_t)atoi(argv[1]);
    uint16_t sh = (uint16_t)strtoul(argv[2], NULL, 0);
    uint8_t ep = (uint8_t)atoi(argv[3]);
    uint8_t act = (strcmp(argv[4], "off") == 0 || strcmp(argv[4], "0") == 0) ? 0u :
                  (strcmp(argv[4], "on") == 0 || strcmp(argv[4], "1") == 0) ? 1u : 2u;
    uint8_t cd = (argc >= 6) ? (uint8_t)atoi(argv[5]) : 10u;
    uint8_t id = gw_rule_add(trig, sh, ep, act, cd);
    printf("rule-add id=%u\n", (unsigned)id);
    return (id > 0u) ? 0 : 1;
}

static int cmd_rule_del(int argc, char **argv)
{
    if (argc < 2) {
        printf("Usage: rule-del <id>\n");
        return 1;
    }
    esp_err_t err = gw_rule_delete((uint8_t)atoi(argv[1]));
    printf("rule-del %s -> %s\n", argv[1], esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_lan_plugs(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    char buf[2048];
    size_t n = gw_lan_plugs_format_json(buf, sizeof(buf));
    if (n == 0u) {
        printf("{\"error\":\"lan_plugs_overflow\"}\n");
        return 1;
    }
    printf("%s\n", buf);
    return 0;
}

static int cmd_lan_plug_add(int argc, char **argv)
{
    if (argc < 3) {
        printf("Usage: lan-plug-add <tasmota|shelly|ewelink|tuya> <ip> [port] [ep] [ver] [name] [dev_id] [key]\n");
        return 1;
    }
    uint8_t proto = lan_plug_proto_from_name(argv[1]);
    uint16_t port = (argc >= 4) ? (uint16_t)atoi(argv[3]) : 0u;
    uint8_t ep    = (argc >= 5) ? (uint8_t)atoi(argv[4]) : 1u;
    uint8_t ver   = (argc >= 6) ? (uint8_t)atoi(argv[5]) : 0u;
    const char *name = (argc >= 7) ? argv[6] : "";
    const char *dev  = (argc >= 8) ? argv[7] : "";
    const char *lkey = (argc >= 9) ? argv[8] : "";
    uint8_t id = gw_lan_plug_add(proto, argv[2], port, ep, ver, name, dev, lkey);
    printf("lan-plug-add id=%u virt_short=0x%04x\n",
           (unsigned)id, (unsigned)lan_plug_slot_to_virt_short(id));
    return (id > 0u) ? 0 : 1;
}

static int cmd_lan_plug_cmd(int argc, char **argv)
{
    if (argc < 3) {
        printf("Usage: lan-plug-cmd <id> <off|on|toggle>\n");
        return 1;
    }
    uint8_t id = (uint8_t)atoi(argv[1]);
    uint8_t act = (strcmp(argv[2], "off") == 0 || strcmp(argv[2], "0") == 0) ? 0u :
                  (strcmp(argv[2], "on") == 0 || strcmp(argv[2], "1") == 0) ? 1u : 2u;
    esp_err_t err = gw_lan_plug_cmd(id, act);
    printf("lan-plug-cmd %u %s -> %s\n", (unsigned)id, argv[2], esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_lan_plug_del(int argc, char **argv)
{
    if (argc < 2) {
        printf("Usage: lan-plug-del <id>\n");
        return 1;
    }
    esp_err_t err = gw_lan_plug_delete((uint8_t)atoi(argv[1]));
    printf("lan-plug-del %s -> %s\n", argv[1], esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_lan_scan(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    esp_err_t err = gw_lan_plug_scan();
    printf("lan-scan -> %s\n", esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_aws_status(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    char buf[512];
    if (gw_aws_format_status_json(buf, sizeof(buf)) > 0u) {
        printf("%s\n", buf);
        return 0;
    }
    return 1;
}

static int cmd_aws_config(int argc, char **argv)
{
    if (argc < 2) {
        printf("Usage: aws-config <endpoint> [port=8883|443] [en=1|0]\n");
        return 1;
    }
    uint16_t port = (argc >= 3) ? (uint16_t)atoi(argv[2]) : 8883u;
    bool en = (argc >= 4) ? (atoi(argv[3]) != 0) : true;
    esp_err_t err = gw_aws_set_config(argv[1], port, en);
    printf("aws-config %s:%u en=%u -> %s\n", argv[1], (unsigned)port, en ? 1u : 0u, esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_ble_setup(int argc, char **argv)
{
    if (argc >= 2) {
        if (strcmp(argv[1], "on") == 0 || strcmp(argv[1], "1") == 0) {
            (void)gw_ble_setup_set_advertising(true);
        } else if (strcmp(argv[1], "off") == 0 || strcmp(argv[1], "0") == 0) {
            (void)gw_ble_setup_set_advertising(false);
        }
    }
    char buf[384];
    if (gw_ble_setup_format_json(buf, sizeof(buf)) > 0u) {
        printf("%s\n", buf);
        return 0;
    }
    return 1;
}

static void register_console_commands(void)
{
    const esp_console_cmd_t cmds[] = {
        { .command = "status",       .help = "Show gateway & EFR32 status",           .func = &cmd_status },
        { .command = "version",      .help = "Print version, build, HW & lifecycle JSON", .func = &cmd_version_info },
        { .command = "info",         .help = "Alias for version",                     .func = &cmd_version_info },
        { .command = "diag",         .help = "Print persistent DTC fault table JSON", .func = &cmd_diag },
        { .command = "dtc",          .help = "Alias for diag",                        .func = &cmd_diag },
        { .command = "dtc-clear",    .help = "Clear all latched DTCs and persist",    .func = &cmd_dtc_clear },
        { .command = "dbg",          .help = "Print coherent debug monitor JSON",     .func = &cmd_dbg },
        { .command = "prof",         .help = "Print stage profiler (prof reset)",     .func = &cmd_prof },
        { .command = "ftime",        .help = "Sync UTC clock: ftime <unix_utc_s>",    .func = &cmd_ftime },
        { .command = "persist-save", .help = "Checkpoint all A/B NVS records",        .func = &cmd_persist_save },
        { .command = "reboot",       .help = "Mark clean shutdown & reboot ESP32-S3", .func = &cmd_reboot },
        { .command = "net-status",   .help = "Show Ethernet/Wi-Fi IPv4 addresses",    .func = &cmd_net_status },
        { .command = "wifi",         .help = "Connect & save Wi-Fi STA: wifi <ssid> [pass]", .func = &cmd_wifi },
        { .command = "wifi-clear",   .help = "Erase saved Wi-Fi STA credentials from NVS",   .func = &cmd_wifi_clear },
        { .command = "permit-join",  .help = "Open Zigbee join window [seconds]",     .func = &cmd_permit_join },
        { .command = "test-start",   .help = "Start EFR32 bench test [rf|hil]",       .func = &cmd_test_start },
        { .command = "test-report",  .help = "Print 7-gate EFR32 test JSON verdict",  .func = &cmd_test_report },
        { .command = "efr-ping",     .help = "Send host_frame PING over J4 UART0",    .func = &cmd_efr_ping },
        { .command = "efr-version",  .help = "Send host_frame GET_VERSION on UART0",  .func = &cmd_efr_version },
        { .command = "zcl-sim",      .help = "Bench loopback ZCL vitals injection",   .func = &cmd_zcl_sim },
        { .command = "zcl-ext-sim",  .help = "Bench loopback 0xFC00 ext telemetry",   .func = &cmd_zcl_ext_sim },
        { .command = "plug",         .help = "Zigbee Smart Plug On/Off: plug <addr> <ep> <on|off|toggle>", .func = &cmd_plug },
        { .command = "led",          .help = "Control D10 Green/D11 Blue LEDs: led <auto|on|off|blink>", .func = &cmd_led },
        { .command = "mesh",         .help = "Print Zigbee mesh roster, repeaters & RF/WS latency JSON", .func = &cmd_mesh },
        { .command = "mesh-scan",    .help = "Run ZDO Mgmt_Lqi_req neighbor/repeater scan & RF ping", .func = &cmd_mesh_scan },
        { .command = "rf-ping",      .help = "Measure Zigbee RF RTT latency: rf-ping <addr> [ep]",    .func = &cmd_rf_ping },
        { .command = "rules",        .help = "Print deterministic local edge automation rules JSON",   .func = &cmd_rules },
        { .command = "rule-add",     .help = "Add local rule: rule-add <trig> <addr> <ep> <act> [cd]", .func = &cmd_rule_add },
        { .command = "rule-del",     .help = "Delete local edge rule: rule-del <id>",                  .func = &cmd_rule_del },
        { .command = "lan-plugs",    .help = "List configured & discovered LAN Wi-Fi smart plugs",     .func = &cmd_lan_plugs },
        { .command = "lan-plug-add", .help = "Add LAN plug: lan-plug-add <proto> <ip> [port ep ver name id key]", .func = &cmd_lan_plug_add },
        { .command = "lan-plug-cmd", .help = "Control LAN plug: lan-plug-cmd <id> <on|off|toggle>",    .func = &cmd_lan_plug_cmd },
        { .command = "lan-plug-del", .help = "Delete LAN plug: lan-plug-del <id>",                     .func = &cmd_lan_plug_del },
        { .command = "lan-scan",     .help = "Discover Tuya UDP 6666/6667 & mDNS eWeLink/Shelly plugs",.func = &cmd_lan_scan },
        { .command = "aws-status",   .help = "Print unique Device ID, mDNS & AWS IoT Core status JSON",.func = &cmd_aws_status },
        { .command = "aws-config",   .help = "Configure AWS IoT: aws-config <endpoint> [port] [0|1]",  .func = &cmd_aws_config },
        { .command = "ble-setup",    .help = "Direct BLE setup status/toggle: ble-setup [on|off]",     .func = &cmd_ble_setup },
    };
    for (size_t i = 0; i < (sizeof(cmds) / sizeof(cmds[0])); i++) {
        ESP_ERROR_CHECK(esp_console_cmd_register(&cmds[i]));
    }
}

static void usb2_link_task(void *arg)
{
    (void)arg;
    uint8_t rx_buf[128];

    usb_write_raw_str("\r\nEXO-ELEC ESP32_Router USB2 ready (ASCII CLI + auto host_frame v1)\r\nexo-gw> ");

    while (1) {
        int n = usb_serial_jtag_read_bytes(rx_buf, sizeof(rx_buf), pdMS_TO_TICKS(10));
        uint32_t now_ms = exo_gw_now_ms();

        if (xSemaphoreTakeRecursive(s_usb_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
            for (int i = 0; i < n; i++) {
                usb_host_link_feed_byte(&s_usb_link, rx_buf[i], now_ms);
            }
            (void)usb_host_link_tick(&s_usb_link, now_ms);
            if (s_framed_flag) {
                (void)usb_host_link_poll_tx(&s_usb_link, 512u);
            }
            xSemaphoreGiveRecursive(s_usb_lock);
        }
    }
}

esp_err_t exo_uart_bench_start(void)
{
#if CONFIG_EXO_EFR32_BENCH_UART_ENABLE
    const uart_config_t ucfg = {
        .baud_rate = BSP_EFR32_UART_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(BSP_EFR32_UART_PORT, 2048, 512, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(BSP_EFR32_UART_PORT, &ucfg));
    ESP_ERROR_CHECK(uart_set_pin(BSP_EFR32_UART_PORT,
                                 BOARD_PIN_S3_EFR32_UART_TX,
                                 BOARD_PIN_S3_EFR32_UART_RX,
                                 UART_PIN_NO_CHANGE,
                                 UART_PIN_NO_CHANGE));
    xTaskCreate(efr32_uart_rx_task, "efr32_uart_rx", 4096, NULL, 4, NULL);
    ESP_LOGI(TAG, "J4 EFR32 HIL UART0 active (TX=GPIO%u RX=GPIO%u @ %lu)",
             (unsigned)BOARD_PIN_S3_EFR32_UART_TX,
             (unsigned)BOARD_PIN_S3_EFR32_UART_RX,
             (unsigned long)BSP_EFR32_UART_BAUD);
#endif

    esp_console_config_t console_cfg = ESP_CONSOLE_CONFIG_DEFAULT();
    console_cfg.max_cmdline_length = 160;
    console_cfg.max_cmdline_args = 12;
    ESP_ERROR_CHECK(esp_console_init(&console_cfg));
    ESP_ERROR_CHECK(esp_console_register_help_command());
    register_console_commands();

    usb_serial_jtag_driver_config_t jtag_cfg = {
        .rx_buffer_size = 2048,
        .tx_buffer_size = 2048,
    };
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&jtag_cfg));

    s_usb_lock = xSemaphoreCreateRecursiveMutex();
    ESP_ERROR_CHECK(s_usb_lock != NULL ? ESP_OK : ESP_ERR_NO_MEM);

    usb_host_link_cb_t link_cb = {
        .write_fn = usb_link_write_cb,
        .on_mode_change = usb_link_mode_cb_impl,
        .on_ascii_byte = usb_link_ascii_cb_impl,
        .on_cli_rx = usb_link_cli_rx_cb_impl,
        .on_ctrl_cmd = usb_link_ctrl_cb_impl,
        .on_post_tx = usb_link_post_tx_cb_impl,
        .user = NULL,
    };
    usb_host_link_init(&s_usb_link, &link_cb);

    xTaskCreate(usb2_link_task, "usb2_host_link", 8192, NULL, 4, NULL);
    return ESP_OK;
}
