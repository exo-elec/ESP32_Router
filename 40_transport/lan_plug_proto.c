/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 40_transport
 * File         : 40_transport/lan_plug_proto.c
 * Version      : 0.6.0
 *
 * Brief description:
 * Strict-C89 zero-heap LAN Wi-Fi Smart Plug registry & wire-protocol codec implementation
 * (OpenBeken/Tasmota HTTP, Shelly Gen2+ RPC, eWeLink :8081 DIY/LAN, Tuya v3.3/3.4/3.5 :6668).
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#include "40_transport/lan_plug_proto.h"

#include <string.h>

typedef struct {
    char  *buf;
    size_t cap;
    size_t pos;
    int    overflow;
} lbuf_t;

static void lb_init(lbuf_t *b, char *buf, size_t cap)
{
    b->buf = buf;
    b->cap = cap;
    b->pos = 0u;
    b->overflow = 0;
    if ((buf != NULL) && (cap > 0u)) {
        buf[0] = '\0';
    }
}

static void lb_ch(lbuf_t *b, char c)
{
    if (b->pos + 1u < b->cap) {
        b->buf[b->pos++] = c;
        b->buf[b->pos] = '\0';
    } else {
        b->overflow = 1;
    }
}

static void lb_str(lbuf_t *b, const char *s)
{
    if (s == NULL) {
        return;
    }
    while (*s != '\0') {
        lb_ch(b, *s++);
    }
}

static void lb_json_esc(lbuf_t *b, const char *s)
{
    if (s == NULL) {
        return;
    }
    while (*s != '\0') {
        unsigned char c = (unsigned char)(*s++);
        if (c == '"' || c == '\\') {
            lb_ch(b, '\\');
            lb_ch(b, (char)c);
        } else if (c >= 0x20u && c <= 0x7Eu) {
            lb_ch(b, (char)c);
        }
    }
}

static void lb_u32(lbuf_t *b, uint32_t v)
{
    char tmp[12];
    size_t n = 0u;
    if (v == 0u) {
        lb_ch(b, '0');
        return;
    }
    while ((v > 0u) && (n < sizeof(tmp))) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0u) {
        n--;
        lb_ch(b, tmp[n]);
    }
}

static void lb_i32(lbuf_t *b, int32_t v)
{
    if (v < 0) {
        lb_ch(b, '-');
        lb_u32(b, (uint32_t)(-(v + 1)) + 1u);
    } else {
        lb_u32(b, (uint32_t)v);
    }
}

static void lb_hex16(lbuf_t *b, uint16_t v)
{
    static const char hex[] = "0123456789ABCDEF";
    lb_str(b, "\"0x");
    lb_ch(b, hex[(v >> 12u) & 0x0Fu]);
    lb_ch(b, hex[(v >> 8u) & 0x0Fu]);
    lb_ch(b, hex[(v >> 4u) & 0x0Fu]);
    lb_ch(b, hex[v & 0x0Fu]);
    lb_ch(b, '"');
}

static void copy_safe_ascii(char *dst, size_t dst_cap, const char *src)
{
    size_t i = 0u;
    if ((dst == NULL) || (dst_cap == 0u)) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    while ((src[i] != '\0') && ((i + 1u) < dst_cap)) {
        unsigned char c = (unsigned char)src[i];
        if ((c < 0x20u) || (c > 0x7Eu)) {
            break;
        }
        dst[i] = (char)c;
        i++;
    }
    dst[i] = '\0';
}

static void put_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)((v >> 8u) & 0xFFu);
    p[1] = (uint8_t)(v & 0xFFu);
}

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)((v >> 24u) & 0xFFu);
    p[1] = (uint8_t)((v >> 16u) & 0xFFu);
    p[2] = (uint8_t)((v >> 8u) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

static uint32_t get_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24u) |
           ((uint32_t)p[1] << 16u) |
           ((uint32_t)p[2] << 8u)  |
           ((uint32_t)p[3]);
}

void lan_plug_registry_init(lan_plug_registry_t *reg)
{
    if (reg == NULL) {
        return;
    }
    (void)memset(reg, 0, sizeof(*reg));
}

uint16_t lan_plug_slot_to_virt_short(uint8_t slot_id)
{
    if ((slot_id < 1u) || (slot_id > LAN_PLUG_MAX)) {
        return 0u;
    }
    return (uint16_t)(LAN_PLUG_VIRT_SHORT_BASE + (uint16_t)slot_id);
}

uint8_t lan_plug_virt_short_to_slot(uint16_t short_addr)
{
    if ((short_addr > LAN_PLUG_VIRT_SHORT_BASE) &&
        (short_addr <= (uint16_t)(LAN_PLUG_VIRT_SHORT_BASE + LAN_PLUG_MAX))) {
        return (uint8_t)(short_addr - LAN_PLUG_VIRT_SHORT_BASE);
    }
    return 0u;
}

const char *lan_plug_proto_name(uint8_t proto)
{
    switch (proto) {
    case LAN_PLUG_PROTO_TASMOTA: return "tasmota";
    case LAN_PLUG_PROTO_SHELLY:  return "shelly";
    case LAN_PLUG_PROTO_EWELINK: return "ewelink";
    case LAN_PLUG_PROTO_TUYA:    return "tuya";
    default:                     return "none";
    }
}

uint8_t lan_plug_proto_from_name(const char *name)
{
    if (name == NULL) {
        return LAN_PLUG_PROTO_NONE;
    }
    if ((strcmp(name, "tasmota") == 0) || (strcmp(name, "openbeken") == 0) || (strcmp(name, "obk") == 0)) {
        return LAN_PLUG_PROTO_TASMOTA;
    }
    if (strcmp(name, "shelly") == 0) {
        return LAN_PLUG_PROTO_SHELLY;
    }
    if ((strcmp(name, "ewelink") == 0) || (strcmp(name, "sonoff") == 0)) {
        return LAN_PLUG_PROTO_EWELINK;
    }
    if ((strcmp(name, "tuya") == 0) || (strcmp(name, "smartlife") == 0)) {
        return LAN_PLUG_PROTO_TUYA;
    }
    return LAN_PLUG_PROTO_NONE;
}

uint16_t lan_plug_default_port(uint8_t proto)
{
    switch (proto) {
    case LAN_PLUG_PROTO_TASMOTA: return 80u;
    case LAN_PLUG_PROTO_SHELLY:  return 80u;
    case LAN_PLUG_PROTO_EWELINK: return 8081u;
    case LAN_PLUG_PROTO_TUYA:    return 6668u;
    default:                     return 0u;
    }
}

int lan_plug_validate_ipv4(const char *ip)
{
    int parts = 0;
    const char *p;
    if ((ip == NULL) || (ip[0] == '\0')) {
        return 0;
    }
    p = ip;
    while (parts < 4) {
        int val = 0;
        int digits = 0;
        while ((*p >= '0') && (*p <= '9')) {
            val = (val * 10) + (int)(*p - '0');
            if (val > 255) {
                return 0;
            }
            digits++;
            p++;
        }
        if ((digits == 0) || (digits > 3)) {
            return 0;
        }
        parts++;
        if (parts < 4) {
            if (*p != '.') {
                return 0;
            }
            p++;
        }
    }
    return (*p == '\0') ? 1 : 0;
}

uint8_t lan_plug_add(lan_plug_registry_t *reg,
                     uint8_t              proto,
                     const char          *ip,
                     uint16_t             port,
                     uint8_t              endpoint,
                     uint8_t              proto_ver,
                     const char          *name,
                     const char          *dev_id,
                     const char          *local_key)
{
    size_t i;
    if ((reg == NULL) || (proto < LAN_PLUG_PROTO_TASMOTA) || (proto > LAN_PLUG_PROTO_TUYA)) {
        return 0u;
    }
    if (!lan_plug_validate_ipv4(ip)) {
        return 0u;
    }
    if (proto == LAN_PLUG_PROTO_TUYA) {
        if ((proto_ver != TUYA_VER_33) && (proto_ver != TUYA_VER_34) && (proto_ver != TUYA_VER_35)) {
            proto_ver = TUYA_VER_34;
        }
    } else {
        proto_ver = 0u;
    }

    for (i = 0u; i < LAN_PLUG_MAX; i++) {
        if (!reg->plugs[i].used) {
            lan_plug_entry_t *e = &reg->plugs[i];
            (void)memset(e, 0, sizeof(*e));
            e->id = (uint8_t)(i + 1u);
            e->used = 1u;
            e->proto = proto;
            e->proto_ver = proto_ver;
            e->port = (port > 0u) ? port : lan_plug_default_port(proto);
            e->endpoint = (endpoint > 0u) ? endpoint : 1u;
            e->power_state = LAN_PLUG_PWR_UNKNOWN;
            copy_safe_ascii(e->ip, sizeof(e->ip), ip);
            if ((name != NULL) && (name[0] != '\0')) {
                copy_safe_ascii(e->name, sizeof(e->name), name);
            } else {
                copy_safe_ascii(e->name, sizeof(e->name), lan_plug_proto_name(proto));
            }
            copy_safe_ascii(e->dev_id, sizeof(e->dev_id), dev_id);
            copy_safe_ascii(e->local_key, sizeof(e->local_key), local_key);
            return e->id;
        }
    }
    return 0u;
}

int lan_plug_delete(lan_plug_registry_t *reg, uint8_t slot_id)
{
    if ((reg == NULL) || (slot_id < 1u) || (slot_id > LAN_PLUG_MAX)) {
        return -1;
    }
    if (!reg->plugs[slot_id - 1u].used) {
        return -1;
    }
    (void)memset(&reg->plugs[slot_id - 1u], 0, sizeof(reg->plugs[slot_id - 1u]));
    return 0;
}

const lan_plug_entry_t *lan_plug_get(const lan_plug_registry_t *reg, uint8_t slot_id)
{
    if ((reg == NULL) || (slot_id < 1u) || (slot_id > LAN_PLUG_MAX)) {
        return NULL;
    }
    if (!reg->plugs[slot_id - 1u].used) {
        return NULL;
    }
    return &reg->plugs[slot_id - 1u];
}

void lan_plug_record_result(lan_plug_registry_t *reg,
                            uint8_t              slot_id,
                            uint8_t              ok,
                            uint8_t              new_power_state,
                            uint16_t             rtt_ms,
                            int16_t              err_code,
                            uint32_t             now_ms)
{
    lan_plug_entry_t *e;
    if ((reg == NULL) || (slot_id < 1u) || (slot_id > LAN_PLUG_MAX)) {
        return;
    }
    e = &reg->plugs[slot_id - 1u];
    if (!e->used) {
        return;
    }
    e->last_cmd_ms = now_ms;
    e->last_err = err_code;
    if (ok) {
        e->cmd_ok++;
        e->last_rtt_ms = rtt_ms;
        if (new_power_state <= LAN_PLUG_PWR_UNKNOWN) {
            e->power_state = new_power_state;
        }
    } else {
        e->cmd_fail++;
    }
}

void lan_plug_begin_scan(lan_plug_registry_t *reg, uint32_t now_ms)
{
    if (reg == NULL) {
        return;
    }
    (void)memset(reg->discovered, 0, sizeof(reg->discovered));
    reg->scan_count++;
    reg->last_scan_ms = now_ms;
}

int lan_plug_upsert_discovered(lan_plug_registry_t *reg,
                               uint8_t              proto,
                               const char          *ip,
                               uint16_t             port,
                               uint8_t              proto_ver,
                               const char          *dev_id,
                               const char          *label,
                               uint32_t             now_ms)
{
    size_t i;
    size_t empty_idx = LAN_PLUG_DISC_MAX;
    if ((reg == NULL) || !lan_plug_validate_ipv4(ip)) {
        return -1;
    }
    for (i = 0u; i < LAN_PLUG_DISC_MAX; i++) {
        if (reg->discovered[i].used) {
            if ((reg->discovered[i].proto == proto) && (strcmp(reg->discovered[i].ip, ip) == 0)) {
                reg->discovered[i].port = (port > 0u) ? port : lan_plug_default_port(proto);
                reg->discovered[i].proto_ver = proto_ver;
                if ((dev_id != NULL) && (dev_id[0] != '\0')) {
                    copy_safe_ascii(reg->discovered[i].dev_id, sizeof(reg->discovered[i].dev_id), dev_id);
                }
                if ((label != NULL) && (label[0] != '\0')) {
                    copy_safe_ascii(reg->discovered[i].label, sizeof(reg->discovered[i].label), label);
                }
                reg->discovered[i].seen_ms = now_ms;
                return (int)i;
            }
        } else if (empty_idx == LAN_PLUG_DISC_MAX) {
            empty_idx = i;
        }
    }
    if (empty_idx == LAN_PLUG_DISC_MAX) {
        return -1;
    }
    (void)memset(&reg->discovered[empty_idx], 0, sizeof(reg->discovered[empty_idx]));
    reg->discovered[empty_idx].used = 1u;
    reg->discovered[empty_idx].proto = proto;
    reg->discovered[empty_idx].proto_ver = proto_ver;
    reg->discovered[empty_idx].port = (port > 0u) ? port : lan_plug_default_port(proto);
    copy_safe_ascii(reg->discovered[empty_idx].ip, sizeof(reg->discovered[empty_idx].ip), ip);
    copy_safe_ascii(reg->discovered[empty_idx].dev_id, sizeof(reg->discovered[empty_idx].dev_id), dev_id);
    copy_safe_ascii(reg->discovered[empty_idx].label, sizeof(reg->discovered[empty_idx].label), label);
    reg->discovered[empty_idx].seen_ms = now_ms;
    return (int)empty_idx;
}

uint32_t lan_plug_crc32_ieee(const uint8_t *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFUL;
    size_t i;
    int bit;
    if (data == NULL) {
        return 0u;
    }
    for (i = 0u; i < len; i++) {
        crc ^= (uint32_t)data[i];
        for (bit = 0; bit < 8; bit++) {
            if ((crc & 1UL) != 0UL) {
                crc = (crc >> 1u) ^ 0xEDB88320UL;
            } else {
                crc >>= 1u;
            }
        }
    }
    return crc ^ 0xFFFFFFFFUL;
}

void lan_plug_export_persist(const lan_plug_registry_t *reg, lan_plug_persist_blob_t *out_blob)
{
    size_t i;
    uint16_t cnt = 0u;
    if ((reg == NULL) || (out_blob == NULL)) {
        return;
    }
    (void)memset(out_blob, 0, sizeof(*out_blob));
    out_blob->magic = LAN_PLUG_PERSIST_MAGIC;
    out_blob->version = LAN_PLUG_PERSIST_VERSION;
    for (i = 0u; i < LAN_PLUG_MAX; i++) {
        out_blob->slots[i] = reg->plugs[i];
        if (reg->plugs[i].used) {
            /* Do not persist transient runtime counters across clean restore. */
            out_blob->slots[i].cmd_ok = 0u;
            out_blob->slots[i].cmd_fail = 0u;
            out_blob->slots[i].last_rtt_ms = 0u;
            out_blob->slots[i].last_err = 0;
            out_blob->slots[i].last_cmd_ms = 0u;
            out_blob->slots[i].power_state = LAN_PLUG_PWR_UNKNOWN;
            cnt++;
        }
    }
    out_blob->count = cnt;
    out_blob->crc32 = lan_plug_crc32_ieee((const uint8_t *)out_blob,
                                          sizeof(*out_blob) - sizeof(out_blob->crc32));
}

int lan_plug_import_persist(lan_plug_registry_t *reg, const lan_plug_persist_blob_t *blob)
{
    uint32_t calc;
    size_t i;
    if ((reg == NULL) || (blob == NULL)) {
        return -1;
    }
    if ((blob->magic != LAN_PLUG_PERSIST_MAGIC) || (blob->version != LAN_PLUG_PERSIST_VERSION)) {
        return -1;
    }
    calc = lan_plug_crc32_ieee((const uint8_t *)blob, sizeof(*blob) - sizeof(blob->crc32));
    if (calc != blob->crc32) {
        return -1;
    }
    lan_plug_registry_init(reg);
    for (i = 0u; i < LAN_PLUG_MAX; i++) {
        if (blob->slots[i].used && lan_plug_validate_ipv4(blob->slots[i].ip)) {
            reg->plugs[i] = blob->slots[i];
            reg->plugs[i].id = (uint8_t)(i + 1u);
            reg->plugs[i].ip[LAN_PLUG_IP_MAX - 1u] = '\0';
            reg->plugs[i].name[LAN_PLUG_NAME_MAX - 1u] = '\0';
            reg->plugs[i].dev_id[LAN_PLUG_DEVID_MAX - 1u] = '\0';
            reg->plugs[i].local_key[LAN_PLUG_KEY_MAX - 1u] = '\0';
        }
    }
    return 0;
}

size_t lan_plug_build_tasmota_http(const lan_plug_entry_t *plug,
                                   uint8_t                 action,
                                   char                   *out_buf,
                                   size_t                  out_cap)
{
    lbuf_t b;
    const char *act_str;
    if ((plug == NULL) || (out_buf == NULL) || (out_cap < 64u) || (action > LAN_PLUG_ACT_TOGGLE)) {
        return 0u;
    }
    act_str = (action == LAN_PLUG_ACT_OFF) ? "OFF" :
              (action == LAN_PLUG_ACT_ON)  ? "ON"  : "TOGGLE";
    lb_init(&b, out_buf, out_cap);
    lb_str(&b, "GET /cm?cmnd=Power");
    if (plug->endpoint > 1u) {
        lb_u32(&b, (uint32_t)plug->endpoint);
    }
    lb_str(&b, "%20");
    lb_str(&b, act_str);
    if (plug->local_key[0] != '\0') {
        lb_str(&b, "&user=");
        lb_str(&b, (plug->dev_id[0] != '\0') ? plug->dev_id : "admin");
        lb_str(&b, "&password=");
        lb_str(&b, plug->local_key);
    }
    lb_str(&b, " HTTP/1.1\r\nHost: ");
    lb_str(&b, plug->ip);
    lb_str(&b, "\r\nConnection: close\r\n\r\n");
    return b.overflow ? 0u : b.pos;
}

size_t lan_plug_build_shelly_http(const lan_plug_entry_t *plug,
                                  uint8_t                 action,
                                  char                   *out_buf,
                                  size_t                  out_cap)
{
    lbuf_t b;
    uint32_t sw_id;
    if ((plug == NULL) || (out_buf == NULL) || (out_cap < 64u) || (action > LAN_PLUG_ACT_TOGGLE)) {
        return 0u;
    }
    sw_id = (plug->endpoint > 0u) ? (uint32_t)(plug->endpoint - 1u) : 0u;
    lb_init(&b, out_buf, out_cap);
    if (action == LAN_PLUG_ACT_TOGGLE) {
        lb_str(&b, "GET /rpc/Switch.Toggle?id=");
        lb_u32(&b, sw_id);
    } else {
        lb_str(&b, "GET /rpc/Switch.Set?id=");
        lb_u32(&b, sw_id);
        lb_str(&b, "&on=");
        lb_str(&b, (action == LAN_PLUG_ACT_ON) ? "true" : "false");
    }
    lb_str(&b, " HTTP/1.1\r\nHost: ");
    lb_str(&b, plug->ip);
    lb_str(&b, "\r\nConnection: close\r\n\r\n");
    return b.overflow ? 0u : b.pos;
}

size_t lan_plug_build_ewelink_http(const lan_plug_entry_t *plug,
                                   uint8_t                 action,
                                   const char             *iv_b64,
                                   const char             *encrypted_b64,
                                   char                   *out_buf,
                                   size_t                  out_cap)
{
    char body[256];
    lbuf_t jb;
    lbuf_t hb;
    uint8_t want_on;
    if ((plug == NULL) || (out_buf == NULL) || (out_cap < 96u) || (action > LAN_PLUG_ACT_TOGGLE)) {
        return 0u;
    }
    want_on = (action == LAN_PLUG_ACT_ON) ? 1u :
              (action == LAN_PLUG_ACT_OFF) ? 0u :
              (plug->power_state == LAN_PLUG_PWR_ON ? 0u : 1u);

    lb_init(&jb, body, sizeof(body));
    lb_str(&jb, "{\"deviceid\":\"");
    lb_json_esc(&jb, plug->dev_id);
    if ((encrypted_b64 != NULL) && (iv_b64 != NULL)) {
        lb_str(&jb, "\",\"selfApikey\":\"123\",\"encrypt\":true,\"iv\":\"");
        lb_json_esc(&jb, iv_b64);
        lb_str(&jb, "\",\"data\":\"");
        lb_json_esc(&jb, encrypted_b64);
        lb_str(&jb, "\"}");
    } else {
        lb_str(&jb, "\",\"data\":{\"switch\":\"");
        lb_str(&jb, want_on ? "on" : "off");
        lb_str(&jb, "\"}}");
    }
    if (jb.overflow) {
        return 0u;
    }

    lb_init(&hb, out_buf, out_cap);
    lb_str(&hb, "POST /zeroconf/switch HTTP/1.1\r\nHost: ");
    lb_str(&hb, plug->ip);
    lb_ch(&hb, ':');
    lb_u32(&hb, (uint32_t)plug->port);
    lb_str(&hb, "\r\nContent-Type: application/json\r\nContent-Length: ");
    lb_u32(&hb, (uint32_t)jb.pos);
    lb_str(&hb, "\r\nConnection: close\r\n\r\n");
    lb_str(&hb, body);
    return hb.overflow ? 0u : hb.pos;
}

size_t lan_plug_pkcs7_pad(const uint8_t *in, size_t in_len, uint8_t *out, size_t out_cap)
{
    size_t pad_len;
    size_t total;
    size_t i;
    if ((in == NULL) || (out == NULL)) {
        return 0u;
    }
    pad_len = 16u - (in_len % 16u);
    total = in_len + pad_len;
    if (total > out_cap) {
        return 0u;
    }
    if (in_len > 0u) {
        (void)memmove(out, in, in_len);
    }
    for (i = 0u; i < pad_len; i++) {
        out[in_len + i] = (uint8_t)pad_len;
    }
    return total;
}

size_t lan_plug_pkcs7_unpad(const uint8_t *in, size_t in_len)
{
    uint8_t pad;
    size_t i;
    if ((in == NULL) || (in_len == 0u) || ((in_len % 16u) != 0u)) {
        return 0u;
    }
    pad = in[in_len - 1u];
    if ((pad < 1u) || (pad > 16u) || ((size_t)pad > in_len)) {
        return 0u;
    }
    for (i = 0u; i < (size_t)pad; i++) {
        if (in[in_len - 1u - i] != pad) {
            return 0u;
        }
    }
    return in_len - (size_t)pad;
}

size_t lan_plug_tuya_build_dp_json(const lan_plug_entry_t *plug,
                                   uint8_t                 target_on,
                                   uint32_t                unix_s,
                                   char                   *out_buf,
                                   size_t                  out_cap)
{
    lbuf_t b;
    uint8_t dp_id;
    if ((plug == NULL) || (out_buf == NULL) || (out_cap < 64u)) {
        return 0u;
    }
    dp_id = (plug->endpoint > 0u) ? plug->endpoint : 1u;
    lb_init(&b, out_buf, out_cap);
    if (plug->proto_ver == TUYA_VER_33) {
        lb_str(&b, "{\"gwId\":\"");
        lb_json_esc(&b, plug->dev_id);
        lb_str(&b, "\",\"devId\":\"");
        lb_json_esc(&b, plug->dev_id);
        lb_str(&b, "\",\"uid\":\"");
        lb_json_esc(&b, plug->dev_id);
        lb_str(&b, "\",\"t\":\"");
        lb_u32(&b, unix_s);
        lb_str(&b, "\",\"dps\":{\"");
        lb_u32(&b, (uint32_t)dp_id);
        lb_str(&b, "\":");
        lb_str(&b, target_on ? "true" : "false");
        lb_str(&b, "}}");
    } else {
        /* Tuya v3.4 & v3.5 protocol-5 CONTROL_NEW payload */
        lb_str(&b, "{\"protocol\":5,\"t\":");
        lb_u32(&b, unix_s);
        lb_str(&b, ",\"data\":{\"dps\":{\"");
        lb_u32(&b, (uint32_t)dp_id);
        lb_str(&b, "\":");
        lb_str(&b, target_on ? "true" : "false");
        lb_str(&b, "}}}");
    }
    return b.overflow ? 0u : b.pos;
}

size_t lan_plug_tuya_build_55aa_frame(uint32_t       seq,
                                      uint32_t       cmd,
                                      const uint8_t *payload,
                                      size_t         payload_len,
                                      const uint8_t *hmac32,
                                      uint8_t       *out_buf,
                                      size_t         out_cap)
{
    size_t hash_len = (hmac32 != NULL) ? 32u : 4u;
    size_t len_field = payload_len + hash_len + 4u;
    size_t total_len = 16u + len_field;
    if ((out_buf == NULL) || (total_len > out_cap)) {
        return 0u;
    }
    if ((payload_len > 0u) && (payload == NULL)) {
        return 0u;
    }
    put_be32(&out_buf[0], TUYA_55AA_PREFIX);
    put_be32(&out_buf[4], seq);
    put_be32(&out_buf[8], cmd);
    put_be32(&out_buf[12], (uint32_t)len_field);
    if (payload_len > 0u) {
        (void)memcpy(&out_buf[16], payload, payload_len);
    }
    if (hmac32 != NULL) {
        (void)memcpy(&out_buf[16u + payload_len], hmac32, 32u);
    } else {
        uint32_t crc = lan_plug_crc32_ieee(out_buf, 16u + payload_len);
        put_be32(&out_buf[16u + payload_len], crc);
    }
    put_be32(&out_buf[16u + payload_len + hash_len], TUYA_55AA_SUFFIX);
    return total_len;
}

int lan_plug_tuya_parse_55aa_frame(const uint8_t      *buf,
                                   size_t              buf_len,
                                   uint8_t             is_hmac32,
                                   tuya_55aa_parsed_t *out)
{
    size_t hash_len = is_hmac32 ? 32u : 4u;
    uint32_t len_field;
    size_t total_len;
    size_t body_len;

    if ((buf == NULL) || (out == NULL) || (buf_len < (16u + hash_len + 4u))) {
        return -1;
    }
    if (get_be32(&buf[0]) != TUYA_55AA_PREFIX) {
        return -1;
    }
    len_field = get_be32(&buf[12]);
    if (len_field < (hash_len + 4u)) {
        return -1;
    }
    total_len = 16u + (size_t)len_field;
    if (total_len > buf_len) {
        return -1;
    }
    if (get_be32(&buf[total_len - 4u]) != TUYA_55AA_SUFFIX) {
        return -1;
    }
    body_len = (size_t)len_field - hash_len - 4u;
    if (!is_hmac32) {
        uint32_t want_crc = get_be32(&buf[16u + body_len]);
        uint32_t calc_crc = lan_plug_crc32_ieee(buf, 16u + body_len);
        if (want_crc != calc_crc) {
            return -1;
        }
    }
    out->seq = get_be32(&buf[4]);
    out->cmd = get_be32(&buf[8]);
    out->frame_len = total_len;
    if (body_len >= 4u) {
        out->retcode = get_be32(&buf[16]);
        out->payload = &buf[20];
        out->payload_len = body_len - 4u;
    } else {
        out->retcode = 0u;
        out->payload = &buf[16];
        out->payload_len = body_len;
    }
    return 0;
}

size_t lan_plug_tuya_build_6699_header(uint32_t seq,
                                       uint32_t cmd,
                                       size_t   ct_len,
                                       uint8_t  out_hdr[18])
{
    if (out_hdr == NULL) {
        return 0u;
    }
    put_be32(&out_hdr[0], TUYA_6699_PREFIX);
    put_be16(&out_hdr[4], 0u);
    put_be32(&out_hdr[6], seq);
    put_be32(&out_hdr[10], cmd);
    put_be32(&out_hdr[14], (uint32_t)(12u + ct_len + 16u));
    return 18u;
}

size_t lan_plug_tuya_build_6699_frame(uint32_t       seq,
                                      uint32_t       cmd,
                                      const uint8_t  iv12[12],
                                      const uint8_t *ct,
                                      size_t         ct_len,
                                      const uint8_t  tag16[16],
                                      uint8_t       *out_buf,
                                      size_t         out_cap)
{
    size_t total_len = 18u + 12u + ct_len + 16u + 4u;
    if ((out_buf == NULL) || (iv12 == NULL) || (tag16 == NULL) || (total_len > out_cap)) {
        return 0u;
    }
    if ((ct_len > 0u) && (ct == NULL)) {
        return 0u;
    }
    (void)lan_plug_tuya_build_6699_header(seq, cmd, ct_len, out_buf);
    (void)memcpy(&out_buf[18], iv12, 12u);
    if (ct_len > 0u) {
        (void)memcpy(&out_buf[30], ct, ct_len);
    }
    (void)memcpy(&out_buf[30u + ct_len], tag16, 16u);
    put_be32(&out_buf[30u + ct_len + 16u], TUYA_6699_SUFFIX);
    return total_len;
}

int lan_plug_tuya_parse_6699_frame(const uint8_t      *buf,
                                   size_t              buf_len,
                                   tuya_6699_parsed_t *out)
{
    uint32_t len_field;
    size_t total_len;
    size_t ct_len;

    if ((buf == NULL) || (out == NULL) || (buf_len < (18u + 12u + 16u + 4u))) {
        return -1;
    }
    if (get_be32(&buf[0]) != TUYA_6699_PREFIX) {
        return -1;
    }
    len_field = get_be32(&buf[14]);
    if (len_field < 28u) {
        return -1;
    }
    total_len = 18u + (size_t)len_field + 4u;
    if (total_len > buf_len) {
        return -1;
    }
    if (get_be32(&buf[total_len - 4u]) != TUYA_6699_SUFFIX) {
        return -1;
    }
    ct_len = (size_t)len_field - 28u;
    out->seq = get_be32(&buf[6]);
    out->cmd = get_be32(&buf[10]);
    out->aad = &buf[4];
    out->aad_len = 14u;
    out->iv12 = &buf[18];
    out->ct = &buf[30];
    out->ct_len = ct_len;
    out->tag16 = &buf[30u + ct_len];
    out->frame_len = total_len;
    return 0;
}

static const char *power_state_name(uint8_t st)
{
    if (st == LAN_PLUG_PWR_ON)  return "on";
    if (st == LAN_PLUG_PWR_OFF) return "off";
    return "unknown";
}

size_t lan_plug_format_json(const lan_plug_registry_t *reg,
                            uint32_t                   now_ms,
                            char                      *out_buf,
                            size_t                     out_cap)
{
    lbuf_t b;
    size_t i;
    int first;

    if ((reg == NULL) || (out_buf == NULL) || (out_cap < 64u)) {
        return 0u;
    }
    lb_init(&b, out_buf, out_cap);
    lb_str(&b, "{\"scan_count\":");
    lb_u32(&b, reg->scan_count);
    lb_str(&b, ",\"last_scan_age_s\":");
    lb_u32(&b, (reg->scan_count > 0u) ? ((uint32_t)(now_ms - reg->last_scan_ms) / 1000u) : 0u);
    lb_str(&b, ",\"plugs\":[");

    first = 1;
    for (i = 0u; i < LAN_PLUG_MAX; i++) {
        const lan_plug_entry_t *e = &reg->plugs[i];
        if (!e->used) {
            continue;
        }
        if (!first) {
            lb_ch(&b, ',');
        }
        first = 0;
        lb_str(&b, "{\"id\":");
        lb_u32(&b, (uint32_t)e->id);
        lb_str(&b, ",\"virt_short\":");
        lb_hex16(&b, lan_plug_slot_to_virt_short(e->id));
        lb_str(&b, ",\"proto\":\"");
        lb_str(&b, lan_plug_proto_name(e->proto));
        lb_str(&b, "\",\"ver\":");
        lb_u32(&b, (uint32_t)e->proto_ver);
        lb_str(&b, ",\"ip\":\"");
        lb_json_esc(&b, e->ip);
        lb_str(&b, "\",\"port\":");
        lb_u32(&b, (uint32_t)e->port);
        lb_str(&b, ",\"ep\":");
        lb_u32(&b, (uint32_t)e->endpoint);
        lb_str(&b, ",\"name\":\"");
        lb_json_esc(&b, e->name);
        lb_str(&b, "\",\"dev_id\":\"");
        lb_json_esc(&b, e->dev_id);
        lb_str(&b, "\",\"has_key\":");
        lb_str(&b, (e->local_key[0] != '\0') ? "true" : "false");
        lb_str(&b, ",\"power\":\"");
        lb_str(&b, power_state_name(e->power_state));
        lb_str(&b, "\",\"ok\":");
        lb_u32(&b, e->cmd_ok);
        lb_str(&b, ",\"fail\":");
        lb_u32(&b, e->cmd_fail);
        lb_str(&b, ",\"rtt_ms\":");
        lb_u32(&b, (uint32_t)e->last_rtt_ms);
        lb_str(&b, ",\"last_err\":");
        lb_i32(&b, (int32_t)e->last_err);
        lb_ch(&b, '}');
    }

    lb_str(&b, "],\"discovered\":[");
    first = 1;
    for (i = 0u; i < LAN_PLUG_DISC_MAX; i++) {
        const lan_plug_disc_t *d = &reg->discovered[i];
        if (!d->used) {
            continue;
        }
        if (!first) {
            lb_ch(&b, ',');
        }
        first = 0;
        lb_str(&b, "{\"proto\":\"");
        lb_str(&b, lan_plug_proto_name(d->proto));
        lb_str(&b, "\",\"ver\":");
        lb_u32(&b, (uint32_t)d->proto_ver);
        lb_str(&b, ",\"ip\":\"");
        lb_json_esc(&b, d->ip);
        lb_str(&b, "\",\"port\":");
        lb_u32(&b, (uint32_t)d->port);
        lb_str(&b, ",\"dev_id\":\"");
        lb_json_esc(&b, d->dev_id);
        lb_str(&b, "\",\"label\":\"");
        lb_json_esc(&b, d->label);
        lb_str(&b, "\"}");
    }
    lb_str(&b, "]}");
    return b.overflow ? 0u : b.pos;
}
