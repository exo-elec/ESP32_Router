/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 40_transport
 * File         : 40_transport/ble_setup_proto.c
 * Version      : 0.6.0
 *
 * Brief description:
 * Strict-C89 zero-heap BLE Direct Setup GATT parser & info JSON serializer.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#include "40_transport/ble_setup_proto.h"
#include "40_transport/lan_plug_proto.h"

#include <string.h>

typedef struct {
    char  *buf;
    size_t cap;
    size_t pos;
    int    overflow;
} bbuf_t;

static void bb_init(bbuf_t *b, char *buf, size_t cap)
{
    b->buf = buf;
    b->cap = cap;
    b->pos = 0u;
    b->overflow = 0;
    if ((buf != NULL) && (cap > 0u)) {
        buf[0] = '\0';
    }
}

static void bb_ch(bbuf_t *b, char c)
{
    if (b->pos + 1u < b->cap) {
        b->buf[b->pos++] = c;
        b->buf[b->pos] = '\0';
    } else {
        b->overflow = 1;
    }
}

static void bb_str(bbuf_t *b, const char *s)
{
    if (s == NULL) return;
    while (*s != '\0') bb_ch(b, *s++);
}

static void bb_json_esc(bbuf_t *b, const char *s)
{
    if (s == NULL) return;
    while (*s != '\0') {
        unsigned char c = (unsigned char)(*s++);
        if (c == '"' || c == '\\') {
            bb_ch(b, '\\');
            bb_ch(b, (char)c);
        } else if (c >= 0x20u && c <= 0x7Eu) {
            bb_ch(b, (char)c);
        }
    }
}

static void bb_u32(bbuf_t *b, uint32_t v)
{
    char tmp[12];
    size_t n = 0u;
    if (v == 0u) {
        bb_ch(b, '0');
        return;
    }
    while ((v > 0u) && (n < sizeof(tmp))) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0u) {
        n--;
        bb_ch(b, tmp[n]);
    }
}

static void bb_hex16(bbuf_t *b, uint16_t v)
{
    static const char H[] = "0123456789ABCDEF";
    bb_str(b, "\"0x");
    bb_ch(b, H[(v >> 12u) & 0x0Fu]);
    bb_ch(b, H[(v >> 8u) & 0x0Fu]);
    bb_ch(b, H[(v >> 4u) & 0x0Fu]);
    bb_ch(b, H[v & 0x0Fu]);
    bb_ch(b, '"');
}

size_t ble_setup_format_adv_name(const uint8_t mac6[6], char *out_buf, size_t out_cap)
{
    static const char H[] = "0123456789ABCDEF";
    bbuf_t b;
    if ((mac6 == NULL) || (out_buf == NULL) || (out_cap < 16u)) {
        return 0u;
    }
    bb_init(&b, out_buf, out_cap);
    bb_str(&b, "Hub-GW-");
    bb_ch(&b, H[(mac6[4] >> 4u) & 0x0Fu]);
    bb_ch(&b, H[mac6[4] & 0x0Fu]);
    bb_ch(&b, H[(mac6[5] >> 4u) & 0x0Fu]);
    bb_ch(&b, H[mac6[5] & 0x0Fu]);
    return b.overflow ? 0u : b.pos;
}

static size_t next_field(const char *s, size_t len, size_t *off, char *dst, size_t dst_cap)
{
    size_t i = *off;
    size_t n = 0u;
    if (dst != NULL && dst_cap > 0u) dst[0] = '\0';
    if (i > len) return 0u;
    while ((i < len) && (s[i] != '|') && (s[i] != '\r') && (s[i] != '\n')) {
        if ((dst != NULL) && ((n + 1u) < dst_cap)) {
            dst[n++] = s[i];
        }
        i++;
    }
    if (dst != NULL && dst_cap > 0u) dst[n] = '\0';
    if ((i < len) && (s[i] == '|')) {
        i++;
    }
    *off = i;
    return n;
}

static uint32_t parse_u32_simple(const char *s)
{
    uint32_t v = 0u;
    if (s == NULL) return 0u;
    while ((*s >= '0') && (*s <= '9')) {
        v = (v * 10u) + (uint32_t)(*s - '0');
        s++;
    }
    return v;
}

int ble_setup_parse_cmd(const char *raw, size_t raw_len, ble_setup_cmd_t *out_cmd)
{
    size_t off = 0u;
    char op_tok[20];
    char num_buf[16];

    if ((raw == NULL) || (raw_len == 0u) || (out_cmd == NULL)) {
        return -1;
    }
    (void)memset(out_cmd, 0, sizeof(*out_cmd));
    if (next_field(raw, raw_len, &off, op_tok, sizeof(op_tok)) == 0u) {
        return -1;
    }
    if (strcmp(op_tok, "wifi") == 0) {
        if (next_field(raw, raw_len, &off, out_cmd->arg1, sizeof(out_cmd->arg1)) == 0u) {
            return -1;
        }
        (void)next_field(raw, raw_len, &off, out_cmd->arg2, sizeof(out_cmd->arg2));
        out_cmd->op = BLE_SETUP_OP_WIFI;
        return 0;
    }
    if (strcmp(op_tok, "aws") == 0) {
        if (next_field(raw, raw_len, &off, out_cmd->arg1, sizeof(out_cmd->arg1)) == 0u) {
            return -1;
        }
        (void)next_field(raw, raw_len, &off, num_buf, sizeof(num_buf));
        out_cmd->port = (uint16_t)parse_u32_simple(num_buf);
        if (out_cmd->port == 0u) out_cmd->port = 8883u;
        (void)next_field(raw, raw_len, &off, num_buf, sizeof(num_buf));
        out_cmd->flag = (num_buf[0] == '0') ? 0u : 1u;
        out_cmd->op = BLE_SETUP_OP_AWS;
        return 0;
    }
    if (strcmp(op_tok, "permit-join") == 0) {
        (void)next_field(raw, raw_len, &off, num_buf, sizeof(num_buf));
        out_cmd->flag = (num_buf[0] != '\0') ? (uint8_t)parse_u32_simple(num_buf) : 180u;
        if (out_cmd->flag > 254u) out_cmd->flag = 254u;
        out_cmd->op = BLE_SETUP_OP_PERMIT_JOIN;
        return 0;
    }
    if (strcmp(op_tok, "lan-scan") == 0) {
        out_cmd->op = BLE_SETUP_OP_LAN_SCAN;
        return 0;
    }
    if (strcmp(op_tok, "status") == 0) {
        out_cmd->op = BLE_SETUP_OP_STATUS;
        return 0;
    }
    if (strcmp(op_tok, "lan-plug-add") == 0) {
        char proto_tok[16];
        (void)next_field(raw, raw_len, &off, proto_tok, sizeof(proto_tok));
        out_cmd->proto = lan_plug_proto_from_name(proto_tok);
        if (out_cmd->proto == LAN_PLUG_PROTO_NONE) return -1;
        if (next_field(raw, raw_len, &off, out_cmd->arg1, sizeof(out_cmd->arg1)) == 0u) return -1;
        (void)next_field(raw, raw_len, &off, num_buf, sizeof(num_buf));
        out_cmd->port = (uint16_t)parse_u32_simple(num_buf);
        (void)next_field(raw, raw_len, &off, num_buf, sizeof(num_buf));
        out_cmd->flag = (num_buf[0] != '\0') ? (uint8_t)parse_u32_simple(num_buf) : 1u;
        (void)next_field(raw, raw_len, &off, num_buf, sizeof(num_buf));
        out_cmd->ver = (uint8_t)parse_u32_simple(num_buf);
        (void)next_field(raw, raw_len, &off, out_cmd->arg2, sizeof(out_cmd->arg2));
        (void)next_field(raw, raw_len, &off, out_cmd->arg3, sizeof(out_cmd->arg3));
        (void)next_field(raw, raw_len, &off, out_cmd->arg4, sizeof(out_cmd->arg4));
        out_cmd->op = BLE_SETUP_OP_LAN_PLUG_ADD;
        return 0;
    }
    return -1;
}

size_t ble_setup_format_info_json(const char *device_id,
                                  const char *adv_name,
                                  const char *mdns_host,
                                  const char *fw_ver,
                                  const char *lan_ip,
                                  uint16_t    ws_port,
                                  uint8_t     eth_up,
                                  uint8_t     wifi_up,
                                  uint8_t     aws_connected,
                                  uint8_t     ble_advertising,
                                  uint8_t     ble_connected,
                                  uint16_t    zb_pan,
                                  uint8_t     zb_ch,
                                  char       *out_buf,
                                  size_t      out_cap)
{
    bbuf_t b;
    if ((out_buf == NULL) || (out_cap < 128u)) {
        return 0u;
    }
    bb_init(&b, out_buf, out_cap);
    bb_str(&b, "{\"device_id\":\"");
    bb_json_esc(&b, (device_id != NULL) ? device_id : "");
    bb_str(&b, "\",\"adv_name\":\"");
    bb_json_esc(&b, (adv_name != NULL) ? adv_name : "");
    bb_str(&b, "\",\"mdns_host\":\"");
    bb_json_esc(&b, (mdns_host != NULL) ? mdns_host : "zigbee-gw");
    bb_str(&b, ".local\",\"fw\":\"");
    bb_json_esc(&b, (fw_ver != NULL) ? fw_ver : "0.6.0");
    bb_str(&b, "\",\"lan_ip\":\"");
    bb_json_esc(&b, (lan_ip != NULL) ? lan_ip : "");
    bb_str(&b, "\",\"ws_port\":");
    bb_u32(&b, (uint32_t)ws_port);
    bb_str(&b, ",\"eth\":");
    bb_str(&b, eth_up ? "true" : "false");
    bb_str(&b, ",\"wifi\":");
    bb_str(&b, wifi_up ? "true" : "false");
    bb_str(&b, ",\"aws\":");
    bb_str(&b, aws_connected ? "true" : "false");
    bb_str(&b, ",\"ble_adv\":");
    bb_str(&b, ble_advertising ? "true" : "false");
    bb_str(&b, ",\"ble_conn\":");
    bb_str(&b, ble_connected ? "true" : "false");
    bb_str(&b, ",\"zb_pan\":");
    bb_hex16(&b, zb_pan);
    bb_str(&b, ",\"zb_ch\":");
    bb_u32(&b, (uint32_t)zb_ch);
    bb_ch(&b, '}');
    return b.overflow ? 0u : b.pos;
}
