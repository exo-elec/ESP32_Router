/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 40_transport
 * File         : 40_transport/aws_iot_proto.c
 * Version      : 0.6.0
 *
 * Brief description:
 * Strict-C89 zero-heap AWS IoT Core topic/shadow/command codec and unique hardware Device ID
 * derivation (eFuse MAC -> "S3-AABBCCDDEEFF" & mDNS host "gw-aabbccddeeff").
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#include "40_transport/aws_iot_proto.h"

#include <string.h>

typedef struct {
    char  *buf;
    size_t cap;
    size_t pos;
    int    overflow;
} abuf_t;

static void ab_init(abuf_t *b, char *buf, size_t cap)
{
    b->buf = buf;
    b->cap = cap;
    b->pos = 0u;
    b->overflow = 0;
    if ((buf != NULL) && (cap > 0u)) {
        buf[0] = '\0';
    }
}

static void ab_ch(abuf_t *b, char c)
{
    if (b->pos + 1u < b->cap) {
        b->buf[b->pos++] = c;
        b->buf[b->pos] = '\0';
    } else {
        b->overflow = 1;
    }
}

static void ab_str(abuf_t *b, const char *s)
{
    if (s == NULL) {
        return;
    }
    while (*s != '\0') {
        ab_ch(b, *s++);
    }
}

static void ab_json_esc(abuf_t *b, const char *s)
{
    if (s == NULL) {
        return;
    }
    while (*s != '\0') {
        unsigned char c = (unsigned char)(*s++);
        if (c == '"' || c == '\\') {
            ab_ch(b, '\\');
            ab_ch(b, (char)c);
        } else if (c >= 0x20u && c <= 0x7Eu) {
            ab_ch(b, (char)c);
        }
    }
}

static void ab_u32(abuf_t *b, uint32_t v)
{
    char tmp[12];
    size_t n = 0u;
    if (v == 0u) {
        ab_ch(b, '0');
        return;
    }
    while ((v > 0u) && (n < sizeof(tmp))) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0u) {
        n--;
        ab_ch(b, tmp[n]);
    }
}

static void ab_i32(abuf_t *b, int32_t v)
{
    if (v < 0) {
        ab_ch(b, '-');
        ab_u32(b, (uint32_t)(-(v + 1)) + 1u);
    } else {
        ab_u32(b, (uint32_t)v);
    }
}

static void copy_str_safe(char *dst, size_t cap, const char *src)
{
    size_t i = 0u;
    if ((dst == NULL) || (cap == 0u)) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    while ((src[i] != '\0') && ((i + 1u) < cap)) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

size_t aws_iot_format_device_id(const uint8_t mac6[6], char *out_buf, size_t out_cap)
{
    static const char HEX_UP[] = "0123456789ABCDEF";
    abuf_t b;
    size_t i;
    if ((mac6 == NULL) || (out_buf == NULL) || (out_cap < 16u)) {
        return 0u;
    }
    ab_init(&b, out_buf, out_cap);
    ab_str(&b, "S3-");
    for (i = 0u; i < 6u; i++) {
        ab_ch(&b, HEX_UP[(mac6[i] >> 4u) & 0x0Fu]);
        ab_ch(&b, HEX_UP[mac6[i] & 0x0Fu]);
    }
    return b.overflow ? 0u : b.pos;
}

size_t aws_iot_format_mdns_host(const uint8_t mac6[6], char *out_buf, size_t out_cap)
{
    static const char HEX_LO[] = "0123456789abcdef";
    abuf_t b;
    size_t i;
    if ((mac6 == NULL) || (out_buf == NULL) || (out_cap < 16u)) {
        return 0u;
    }
    ab_init(&b, out_buf, out_cap);
    ab_str(&b, "gw-");
    for (i = 0u; i < 6u; i++) {
        ab_ch(&b, HEX_LO[(mac6[i] >> 4u) & 0x0Fu]);
        ab_ch(&b, HEX_LO[mac6[i] & 0x0Fu]);
    }
    return b.overflow ? 0u : b.pos;
}

void aws_iot_state_init(aws_iot_state_t *st, const char *thing_name)
{
    if (st == NULL) {
        return;
    }
    (void)memset(st, 0, sizeof(*st));
    st->port = AWS_IOT_PORT_MQTT_TLS;
    st->ws_port = 8765u;
    copy_str_safe(st->thing_name, sizeof(st->thing_name),
                  (thing_name != NULL && thing_name[0] != '\0') ? thing_name : "S3-UNPROVISIONED");
}

int aws_iot_validate_endpoint(const char *endpoint)
{
    size_t i = 0u;
    int dots = 0;
    if ((endpoint == NULL) || (endpoint[0] == '\0')) {
        return 0;
    }
    while (endpoint[i] != '\0') {
        char c = endpoint[i];
        int ok = ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '-' || c == '.');
        if (!ok) {
            return 0;
        }
        if (c == '.') {
            if (i == 0u || endpoint[i + 1u] == '\0' || endpoint[i + 1u] == '.') {
                return 0;
            }
            dots++;
        }
        i++;
        if (i >= AWS_IOT_ENDPOINT_MAX) {
            return 0;
        }
    }
    return (dots >= 1) ? 1 : 0;
}

int aws_iot_set_config(aws_iot_state_t *st,
                       const char      *endpoint,
                       uint16_t         port,
                       uint8_t          enabled)
{
    if (st == NULL) {
        return -1;
    }
    if ((endpoint != NULL) && (endpoint[0] != '\0')) {
        if (!aws_iot_validate_endpoint(endpoint)) {
            return -1;
        }
        copy_str_safe(st->endpoint, sizeof(st->endpoint), endpoint);
    }
    if ((port == AWS_IOT_PORT_MQTT_TLS) || (port == AWS_IOT_PORT_ALPN_443)) {
        st->port = port;
    } else if (port == 0u) {
        st->port = AWS_IOT_PORT_MQTT_TLS;
    } else {
        return -1;
    }
    st->enabled = enabled ? 1u : 0u;
    return 0;
}

int aws_iot_is_provisioned(const aws_iot_state_t *st)
{
    if (st == NULL) {
        return 0;
    }
    return (st->endpoint[0] != '\0' && st->has_root_ca && st->has_client_cert && st->has_private_key) ? 1 : 0;
}

static size_t build_topic3(const char *p1, const char *p2, const char *p3, char *out, size_t cap)
{
    abuf_t b;
    if ((out == NULL) || (cap < 16u) || (p2 == NULL) || (p2[0] == '\0')) {
        return 0u;
    }
    ab_init(&b, out, cap);
    ab_str(&b, p1);
    ab_str(&b, p2);
    ab_str(&b, p3);
    return b.overflow ? 0u : b.pos;
}

size_t aws_iot_topic_shadow_update(const aws_iot_state_t *st, char *out, size_t cap)
{
    if (st == NULL) return 0u;
    return build_topic3("$aws/things/", st->thing_name, "/shadow/update", out, cap);
}

size_t aws_iot_topic_shadow_delta(const aws_iot_state_t *st, char *out, size_t cap)
{
    if (st == NULL) return 0u;
    return build_topic3("$aws/things/", st->thing_name, "/shadow/update/delta", out, cap);
}

size_t aws_iot_topic_telemetry(const aws_iot_state_t *st, char *out, size_t cap)
{
    if (st == NULL) return 0u;
    return build_topic3("gw/", st->thing_name, "/telemetry", out, cap);
}

size_t aws_iot_topic_cmd(const aws_iot_state_t *st, char *out, size_t cap)
{
    if (st == NULL) return 0u;
    return build_topic3("gw/", st->thing_name, "/cmd", out, cap);
}

size_t aws_iot_topic_ack(const aws_iot_state_t *st, char *out, size_t cap)
{
    if (st == NULL) return 0u;
    return build_topic3("gw/", st->thing_name, "/ack", out, cap);
}

/* Minimal strict-C89 JSON field helpers for flat AWS command & shadow delta payloads. */
static const char *find_json_key(const char *json, size_t len, const char *key)
{
    size_t klen = strlen(key);
    size_t i;
    if (len < klen + 3u) {
        return NULL;
    }
    for (i = 0u; i + klen + 2u < len; i++) {
        if ((json[i] == '"') &&
            (memcmp(&json[i + 1u], key, klen) == 0) &&
            (json[i + 1u + klen] == '"')) {
            const char *p = &json[i + 2u + klen];
            while ((size_t)(p - json) < len && (*p == ' ' || *p == '\t' || *p == ':')) {
                p++;
            }
            return p;
        }
    }
    return NULL;
}

static int parse_json_str(const char *json, size_t len, const char *key, char *out, size_t cap)
{
    const char *p = find_json_key(json, len, key);
    size_t i = 0u;
    if ((p == NULL) || ((size_t)(p - json) >= len) || (*p != '"')) {
        return 0;
    }
    p++;
    while (((size_t)(p - json) < len) && (*p != '"') && ((i + 1u) < cap)) {
        out[i++] = *p++;
    }
    out[i] = '\0';
    return 1;
}

static int parse_json_u32(const char *json, size_t len, const char *key, uint32_t *out_val)
{
    const char *p = find_json_key(json, len, key);
    uint32_t v = 0u;
    int digits = 0;
    if ((p == NULL) || ((size_t)(p - json) >= len)) {
        return 0;
    }
    if (*p == '"') {
        p++;
    }
    if (((size_t)(p - json) + 2u <= len) && (p[0] == '0') && (p[1] == 'x' || p[1] == 'X')) {
        p += 2;
        while ((size_t)(p - json) < len) {
            char c = *p;
            uint32_t d;
            if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
            else if (c >= 'a' && c <= 'f') d = (uint32_t)(10 + c - 'a');
            else if (c >= 'A' && c <= 'F') d = (uint32_t)(10 + c - 'A');
            else break;
            v = (v << 4u) | d;
            digits++;
            p++;
        }
    } else {
        while (((size_t)(p - json) < len) && (*p >= '0') && (*p <= '9')) {
            v = (v * 10u) + (uint32_t)(*p - '0');
            digits++;
            p++;
        }
    }
    if (digits == 0) {
        return 0;
    }
    *out_val = v;
    return 1;
}

int aws_iot_parse_command(const char    *topic,
                          const char    *payload,
                          size_t         payload_len,
                          aws_iot_cmd_t *out_cmd)
{
    char cmd_str[24];
    uint32_t v = 0u;
    if ((payload == NULL) || (payload_len == 0u) || (out_cmd == NULL)) {
        return -1;
    }
    (void)memset(out_cmd, 0, sizeof(*out_cmd));
    (void)parse_json_str(payload, payload_len, "req_id", out_cmd->req_id, sizeof(out_cmd->req_id));

    /* Check Device Shadow delta first: {"state":{"lan_plug_1":true}} */
    if ((topic != NULL) && (strstr(topic, "/shadow/update/delta") != NULL)) {
        uint8_t slot;
        for (slot = 1u; slot <= 8u; slot++) {
            char kname[16];
            const char *vp;
            kname[0] = 'l'; kname[1] = 'a'; kname[2] = 'n'; kname[3] = '_';
            kname[4] = 'p'; kname[5] = 'l'; kname[6] = 'u'; kname[7] = 'g';
            kname[8] = '_'; kname[9] = (char)('0' + slot); kname[10] = '\0';
            vp = find_json_key(payload, payload_len, kname);
            if (vp != NULL) {
                out_cmd->type = AWS_CMD_SHADOW_DELTA_LAN;
                out_cmd->slot_id = slot;
                if (((size_t)(vp - payload) + 4u <= payload_len) && (memcmp(vp, "true", 4u) == 0)) {
                    out_cmd->action = 1u;
                    return 0;
                }
                if (((size_t)(vp - payload) + 5u <= payload_len) && (memcmp(vp, "false", 5u) == 0)) {
                    out_cmd->action = 0u;
                    return 0;
                }
            }
        }
        return -1;
    }

    if (!parse_json_str(payload, payload_len, "cmd", cmd_str, sizeof(cmd_str))) {
        return -1;
    }
    if (strcmp(cmd_str, "lan_plug") == 0) {
        uint32_t id = 0u, act = 2u;
        if (!parse_json_u32(payload, payload_len, "id", &id) || (id < 1u) || (id > 8u)) {
            return -1;
        }
        (void)parse_json_u32(payload, payload_len, "act", &act);
        if (act > 2u) return -1;
        out_cmd->type = AWS_CMD_LAN_PLUG;
        out_cmd->slot_id = (uint8_t)id;
        out_cmd->action = (uint8_t)act;
        return 0;
    }
    if (strcmp(cmd_str, "zb_plug") == 0) {
        uint32_t sh = 0u, ep = 1u, act = 2u;
        if (!parse_json_u32(payload, payload_len, "short", &sh) || (sh == 0u) || (sh > 0xFFFFu)) {
            return -1;
        }
        (void)parse_json_u32(payload, payload_len, "ep", &ep);
        (void)parse_json_u32(payload, payload_len, "act", &act);
        if ((ep == 0u) || (ep > 240u) || (act > 2u)) return -1;
        out_cmd->type = AWS_CMD_ZIGBEE_PLUG;
        out_cmd->short_addr = (uint16_t)sh;
        out_cmd->ep = (uint8_t)ep;
        out_cmd->action = (uint8_t)act;
        return 0;
    }
    if (strcmp(cmd_str, "permit_join") == 0) {
        uint32_t sec = 180u;
        (void)parse_json_u32(payload, payload_len, "sec", &sec);
        if (sec > 254u) sec = 254u;
        out_cmd->type = AWS_CMD_PERMIT_JOIN;
        out_cmd->action = (uint8_t)sec;
        return 0;
    }
    if (strcmp(cmd_str, "lan_scan") == 0) {
        out_cmd->type = AWS_CMD_LAN_SCAN;
        return 0;
    }
    if (strcmp(cmd_str, "status") == 0) {
        out_cmd->type = AWS_CMD_STATUS_REQ;
        return 0;
    }
    (void)v;
    return -1;
}

size_t aws_iot_format_shadow_reported(const aws_iot_state_t *st,
                                      const char            *fw_ver,
                                      uint8_t                occupied,
                                      uint16_t               hr_bpm_x10,
                                      uint16_t               rr_rpm_x10,
                                      uint8_t                fall_alert,
                                      uint8_t                bed_exit,
                                      uint8_t                zb_devices,
                                      uint8_t                lan_plug_mask,
                                      uint8_t                lan_power_mask,
                                      char                  *out,
                                      size_t                 cap)
{
    abuf_t b;
    uint8_t i;
    if ((st == NULL) || (out == NULL) || (cap < 128u)) {
        return 0u;
    }
    ab_init(&b, out, cap);
    ab_str(&b, "{\"state\":{\"reported\":{\"device_id\":\"");
    ab_json_esc(&b, st->thing_name);
    ab_str(&b, "\",\"fw\":\"");
    ab_json_esc(&b, (fw_ver != NULL) ? fw_ver : "0.6.0");
    ab_str(&b, "\",\"local_ip\":\"");
    ab_json_esc(&b, st->lan_ip);
    ab_str(&b, "\",\"ws_port\":");
    ab_u32(&b, (uint32_t)st->ws_port);
    ab_str(&b, ",\"online\":true,\"occupied\":");
    ab_str(&b, occupied ? "true" : "false");
    ab_str(&b, ",\"hr_x10\":");
    ab_u32(&b, (uint32_t)hr_bpm_x10);
    ab_str(&b, ",\"rr_x10\":");
    ab_u32(&b, (uint32_t)rr_rpm_x10);
    ab_str(&b, ",\"fall\":");
    ab_str(&b, fall_alert ? "true" : "false");
    ab_str(&b, ",\"bed_exit\":");
    ab_str(&b, bed_exit ? "true" : "false");
    ab_str(&b, ",\"zb_devices\":");
    ab_u32(&b, (uint32_t)zb_devices);
    for (i = 0u; i < 8u; i++) {
        if ((lan_plug_mask & (uint8_t)(1u << i)) != 0u) {
            ab_str(&b, ",\"lan_plug_");
            ab_u32(&b, (uint32_t)(i + 1u));
            ab_str(&b, "\":");
            ab_str(&b, ((lan_power_mask & (uint8_t)(1u << i)) != 0u) ? "true" : "false");
        }
    }
    ab_str(&b, "}}}");
    return b.overflow ? 0u : b.pos;
}

size_t aws_iot_format_ack(const aws_iot_state_t *st,
                          const char            *req_id,
                          uint8_t                ok,
                          const char            *detail,
                          char                  *out,
                          size_t                 cap)
{
    abuf_t b;
    if ((st == NULL) || (out == NULL) || (cap < 64u)) {
        return 0u;
    }
    ab_init(&b, out, cap);
    ab_str(&b, "{\"device_id\":\"");
    ab_json_esc(&b, st->thing_name);
    ab_str(&b, "\",\"req_id\":\"");
    ab_json_esc(&b, (req_id != NULL) ? req_id : "");
    ab_str(&b, "\",\"ok\":");
    ab_str(&b, ok ? "true" : "false");
    ab_str(&b, ",\"detail\":\"");
    ab_json_esc(&b, (detail != NULL) ? detail : "");
    ab_str(&b, "\"}");
    return b.overflow ? 0u : b.pos;
}

size_t aws_iot_format_status_json(const aws_iot_state_t *st,
                                  const char            *mdns_host,
                                  char                  *out,
                                  size_t                 cap)
{
    abuf_t b;
    if ((st == NULL) || (out == NULL) || (cap < 128u)) {
        return 0u;
    }
    ab_init(&b, out, cap);
    ab_str(&b, "{\"device_id\":\"");
    ab_json_esc(&b, st->thing_name);
    ab_str(&b, "\",\"mdns_host\":\"");
    ab_json_esc(&b, (mdns_host != NULL) ? mdns_host : "zigbee-gw");
    ab_str(&b, ".local\",\"lan_ip\":\"");
    ab_json_esc(&b, st->lan_ip);
    ab_str(&b, "\",\"ws_port\":");
    ab_u32(&b, (uint32_t)st->ws_port);
    ab_str(&b, ",\"endpoint\":\"");
    ab_json_esc(&b, st->endpoint);
    ab_str(&b, "\",\"port\":");
    ab_u32(&b, (uint32_t)st->port);
    ab_str(&b, ",\"enabled\":");
    ab_str(&b, st->enabled ? "true" : "false");
    ab_str(&b, ",\"provisioned\":");
    ab_str(&b, aws_iot_is_provisioned(st) ? "true" : "false");
    ab_str(&b, ",\"connected\":");
    ab_str(&b, st->connected ? "true" : "false");
    ab_str(&b, ",\"has_ca\":");
    ab_str(&b, st->has_root_ca ? "true" : "false");
    ab_str(&b, ",\"has_cert\":");
    ab_str(&b, st->has_client_cert ? "true" : "false");
    ab_str(&b, ",\"has_key\":");
    ab_str(&b, st->has_private_key ? "true" : "false");
    ab_str(&b, ",\"pub_ok\":");
    ab_u32(&b, st->pub_ok);
    ab_str(&b, ",\"pub_fail\":");
    ab_u32(&b, st->pub_fail);
    ab_str(&b, ",\"cmd_rx\":");
    ab_u32(&b, st->cmd_rx);
    ab_str(&b, ",\"reconnects\":");
    ab_u32(&b, st->reconnects);
    ab_str(&b, ",\"last_err\":");
    ab_i32(&b, st->last_err);
    ab_ch(&b, '}');
    return b.overflow ? 0u : b.pos;
}
