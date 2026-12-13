/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 30_network
 * File         : 30_network/zb_mesh_registry.c
 * Version      : 0.5.0
 *
 * Brief description:
 * Strict-C89 zero-heap Zigbee 3.0 mesh roster, repeater/neighbor LQI topology table, RF RTT
 * latency tracker, and JSON serializer.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#include "30_network/zb_mesh_registry.h"

#include <string.h>

typedef struct {
    char  *buf;
    size_t cap;
    size_t pos;
    int    overflow;
} mesh_jbuf_t;

static void j_ch(mesh_jbuf_t *j, char c)
{
    if (j->pos + 1u < j->cap) {
        j->buf[j->pos++] = c;
        j->buf[j->pos] = '\0';
    } else {
        j->overflow = 1;
    }
}

static void j_str(mesh_jbuf_t *j, const char *s)
{
    if (s == NULL) {
        return;
    }
    while (*s != '\0') {
        j_ch(j, *s++);
    }
}

static void j_qstr(mesh_jbuf_t *j, const char *s)
{
    j_ch(j, '"');
    if (s != NULL) {
        while (*s != '\0') {
            char c = *s++;
            if ((c == '"') || (c == '\\')) {
                j_ch(j, '\\');
                j_ch(j, c);
            } else if ((unsigned char)c >= 0x20u) {
                j_ch(j, c);
            }
        }
    }
    j_ch(j, '"');
}

static void j_u32(mesh_jbuf_t *j, uint32_t v)
{
    char tmp[12];
    size_t n = 0u;

    if (v == 0u) {
        j_ch(j, '0');
        return;
    }
    while ((v > 0u) && (n < sizeof(tmp))) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0u) {
        n--;
        j_ch(j, tmp[n]);
    }
}

static void j_i32(mesh_jbuf_t *j, int32_t v)
{
    if (v < 0) {
        j_ch(j, '-');
        j_u32(j, (uint32_t)(-(v + 1)) + 1u);
    } else {
        j_u32(j, (uint32_t)v);
    }
}

static void j_hex16(mesh_jbuf_t *j, uint16_t v)
{
    static const char hex[] = "0123456789ABCDEF";
    j_str(j, "\"0x");
    j_ch(j, hex[(v >> 12u) & 0x0Fu]);
    j_ch(j, hex[(v >> 8u) & 0x0Fu]);
    j_ch(j, hex[(v >> 4u) & 0x0Fu]);
    j_ch(j, hex[v & 0x0Fu]);
    j_ch(j, '"');
}

static void j_ieee(mesh_jbuf_t *j, const uint8_t ieee[8])
{
    static const char hex[] = "0123456789abcdef";
    int i;
    j_ch(j, '"');
    for (i = 7; i >= 0; i--) {
        j_ch(j, hex[(ieee[i] >> 4u) & 0x0Fu]);
        j_ch(j, hex[ieee[i] & 0x0Fu]);
    }
    j_ch(j, '"');
}

static const char *role_name(uint8_t role)
{
    switch (role) {
    case ZB_ROLE_COORDINATOR: return "COORDINATOR";
    case ZB_ROLE_ROUTER:      return "ROUTER";
    case ZB_ROLE_END_DEVICE:  return "END_DEVICE";
    default:                  return "UNKNOWN";
    }
}

static const char *dev_type_name(uint8_t dt)
{
    switch (dt) {
    case ZB_DEV_RADAR:      return "RADAR";
    case ZB_DEV_SMART_PLUG: return "SMART_PLUG";
    case ZB_DEV_REPEATER:   return "REPEATER";
    default:                return "GENERIC";
    }
}

static void copy_name(char *dst, size_t cap, const char *src)
{
    size_t i = 0u;
    if ((dst == NULL) || (cap == 0u)) {
        return;
    }
    if (src != NULL) {
        while ((i + 1u < cap) && (src[i] != '\0')) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

static int ieee_nonzero(const uint8_t ieee[8])
{
    size_t i;
    if (ieee == NULL) {
        return 0;
    }
    for (i = 0u; i < 8u; i++) {
        if (ieee[i] != 0u) {
            return 1;
        }
    }
    return 0;
}

static int find_slot(const zb_mesh_registry_t *reg, uint16_t short_addr, const uint8_t ieee[8])
{
    size_t i;
    if (ieee_nonzero(ieee)) {
        for (i = 0u; i < ZB_MESH_MAX_DEVICES; i++) {
            if (reg->devices[i].used && (memcmp(reg->devices[i].ieee_addr, ieee, 8u) == 0)) {
                return (int)i;
            }
        }
    }
    for (i = 0u; i < ZB_MESH_MAX_DEVICES; i++) {
        if (reg->devices[i].used && (reg->devices[i].short_addr == short_addr)) {
            return (int)i;
        }
    }
    return -1;
}

void zb_mesh_init(zb_mesh_registry_t *reg)
{
    if (reg == NULL) {
        return;
    }
    (void)memset(reg, 0, sizeof(*reg));
}

int zb_mesh_upsert_device(zb_mesh_registry_t *reg,
                          uint16_t            short_addr,
                          const uint8_t       ieee_addr[8],
                          uint8_t             role,
                          uint8_t             dev_type,
                          const char         *name,
                          uint32_t            now_ms)
{
    int idx;
    size_t i;
    zb_mesh_device_t *d;

    if (reg == NULL) {
        return -1;
    }
    idx = find_slot(reg, short_addr, ieee_addr);
    if (idx < 0) {
        for (i = 0u; i < ZB_MESH_MAX_DEVICES; i++) {
            if (!reg->devices[i].used) {
                idx = (int)i;
                break;
            }
        }
        if (idx < 0) {
            return -1;
        }
        (void)memset(&reg->devices[idx], 0, sizeof(reg->devices[idx]));
        reg->devices[idx].used = 1u;
        reg->devices[idx].hop_count = (short_addr == 0x0000u) ? 0u : 1u;
    }
    d = &reg->devices[idx];
    d->short_addr = short_addr;
    if (ieee_nonzero(ieee_addr)) {
        (void)memcpy(d->ieee_addr, ieee_addr, 8u);
    }
    if (role != ZB_ROLE_UNKNOWN) {
        d->role = role;
    }
    if (dev_type != ZB_DEV_GENERIC) {
        d->dev_type = dev_type;
    }
    if ((name != NULL) && (name[0] != '\0')) {
        copy_name(d->name, sizeof(d->name), name);
    }
    d->last_seen_ms = now_ms;
    d->online = 1u;
    return idx;
}

void zb_mesh_on_rx(zb_mesh_registry_t *reg,
                   uint16_t            short_addr,
                   uint8_t             lqi,
                   int8_t              rssi_dbm,
                   uint32_t            now_ms)
{
    int idx;
    zb_mesh_device_t *d;

    if (reg == NULL) {
        return;
    }
    idx = find_slot(reg, short_addr, NULL);
    if (idx < 0) {
        idx = zb_mesh_upsert_device(reg, short_addr, NULL, ZB_ROLE_ROUTER, ZB_DEV_GENERIC, NULL, now_ms);
        if (idx < 0) {
            return;
        }
    }
    d = &reg->devices[idx];
    d->lqi = lqi;
    d->rssi_dbm = rssi_dbm;
    d->last_seen_ms = now_ms;
    d->online = 1u;
    d->rx_packets++;
}

void zb_mesh_on_tx(zb_mesh_registry_t *reg, uint16_t short_addr, uint8_t ok)
{
    int idx;
    if (reg == NULL) {
        return;
    }
    idx = find_slot(reg, short_addr, NULL);
    if (idx < 0) {
        return;
    }
    reg->devices[idx].tx_packets++;
    if (ok == 0u) {
        reg->devices[idx].tx_failures++;
    }
}

void zb_mesh_on_leave(zb_mesh_registry_t *reg, uint16_t short_addr)
{
    int idx;
    if (reg == NULL) {
        return;
    }
    idx = find_slot(reg, short_addr, NULL);
    if (idx >= 0) {
        reg->devices[idx].online = 0u;
        reg->devices[idx].ping_pending = 0u;
    }
}

void zb_mesh_mark_ping_sent(zb_mesh_registry_t *reg, uint16_t short_addr, uint32_t now_ms)
{
    int idx;
    if (reg == NULL) {
        return;
    }
    idx = find_slot(reg, short_addr, NULL);
    if (idx < 0) {
        idx = zb_mesh_upsert_device(reg, short_addr, NULL, ZB_ROLE_ROUTER, ZB_DEV_GENERIC, NULL, now_ms);
        if (idx < 0) {
            return;
        }
    }
    reg->devices[idx].ping_sent_ms = now_ms;
    reg->devices[idx].ping_pending = 1u;
}

int zb_mesh_on_ping_reply(zb_mesh_registry_t *reg,
                          uint16_t            short_addr,
                          uint32_t            now_ms,
                          uint16_t           *out_rtt_ms)
{
    int idx;
    zb_mesh_device_t *d;
    uint32_t delta;
    uint16_t rtt;

    if (reg == NULL) {
        return -1;
    }
    idx = find_slot(reg, short_addr, NULL);
    if ((idx < 0) || (reg->devices[idx].ping_pending == 0u)) {
        return -1;
    }
    d = &reg->devices[idx];
    delta = (uint32_t)(now_ms - d->ping_sent_ms);
    if (delta > 60000UL) {
        delta = 60000UL;
    }
    rtt = (uint16_t)delta;
    d->ping_pending = 0u;
    d->last_seen_ms = now_ms;
    d->online = 1u;
    d->last_rtt_ms = rtt;
    if (d->rtt_samples == 0u) {
        d->avg_rtt_ms = rtt;
        d->max_rtt_ms = rtt;
    } else {
        /* 1/4 EMA keeps average smooth and responsive with zero floating point. */
        d->avg_rtt_ms = (uint16_t)(((uint32_t)d->avg_rtt_ms * 3u + (uint32_t)rtt + 2u) / 4u);
        if (rtt > d->max_rtt_ms) {
            d->max_rtt_ms = rtt;
        }
    }
    if (d->rtt_samples < 65535u) {
        d->rtt_samples++;
    }
    if (out_rtt_ms != NULL) {
        *out_rtt_ms = rtt;
    }
    return 0;
}

void zb_mesh_record_ws_rtt(zb_mesh_registry_t *reg, uint16_t rtt_ms)
{
    if (reg == NULL) {
        return;
    }
    reg->ws_rtt_last_ms = rtt_ms;
    if (reg->ws_rtt_samples == 0u) {
        reg->ws_rtt_avg_ms = rtt_ms;
        reg->ws_rtt_max_ms = rtt_ms;
    } else {
        reg->ws_rtt_avg_ms = (uint16_t)(((uint32_t)reg->ws_rtt_avg_ms * 3u + (uint32_t)rtt_ms + 2u) / 4u);
        if (rtt_ms > reg->ws_rtt_max_ms) {
            reg->ws_rtt_max_ms = rtt_ms;
        }
    }
    reg->ws_rtt_samples++;
}

void zb_mesh_record_e2e_us(zb_mesh_registry_t *reg, uint32_t elapsed_us)
{
    if (reg == NULL) {
        return;
    }
    reg->e2e_zcl_to_ws_us = elapsed_us;
}

void zb_mesh_begin_scan(zb_mesh_registry_t *reg, uint32_t now_ms)
{
    if (reg == NULL) {
        return;
    }
    (void)memset(reg->neighbors, 0, sizeof(reg->neighbors));
    reg->last_scan_ms = now_ms;
    reg->scan_count++;
}

int zb_mesh_upsert_neighbor(zb_mesh_registry_t *reg,
                            uint16_t            src_short,
                            uint16_t            dst_short,
                            uint8_t             lqi,
                            uint8_t             depth,
                            uint8_t             relationship,
                            uint8_t             rx_on_idle,
                            uint8_t             permit_join)
{
    size_t i;
    int free_idx = -1;
    int dev_idx;

    if (reg == NULL) {
        return -1;
    }
    for (i = 0u; i < ZB_MESH_MAX_NEIGHBORS; i++) {
        if (reg->neighbors[i].used &&
            (reg->neighbors[i].src_short == src_short) &&
            (reg->neighbors[i].dst_short == dst_short)) {
            free_idx = (int)i;
            break;
        }
        if (!reg->neighbors[i].used && (free_idx < 0)) {
            free_idx = (int)i;
        }
    }
    if (free_idx < 0) {
        return -1;
    }
    reg->neighbors[free_idx].src_short = src_short;
    reg->neighbors[free_idx].dst_short = dst_short;
    reg->neighbors[free_idx].lqi = lqi;
    reg->neighbors[free_idx].depth = depth;
    reg->neighbors[free_idx].relationship = relationship;
    reg->neighbors[free_idx].rx_on_idle = rx_on_idle ? 1u : 0u;
    reg->neighbors[free_idx].permit_join = permit_join ? 1u : 0u;
    reg->neighbors[free_idx].used = 1u;

    /* Propagate discovered hop depth & parent short to matching device entry. */
    dev_idx = find_slot(reg, dst_short, NULL);
    if (dev_idx >= 0) {
        reg->devices[dev_idx].hop_count = (depth > 0u) ? depth : 1u;
        reg->devices[dev_idx].parent_short = src_short;
        if (lqi > 0u) {
            reg->devices[dev_idx].lqi = lqi;
        }
    }
    return free_idx;
}

uint8_t zb_mesh_tick_stale(zb_mesh_registry_t *reg, uint32_t now_ms)
{
    size_t i;
    uint8_t expired = 0u;

    if (reg == NULL) {
        return 0u;
    }
    for (i = 0u; i < ZB_MESH_MAX_DEVICES; i++) {
        zb_mesh_device_t *d = &reg->devices[i];
        if (!d->used || !d->online || (d->role == ZB_ROLE_COORDINATOR)) {
            continue;
        }
        if ((uint32_t)(now_ms - d->last_seen_ms) > ZB_MESH_STALE_MS) {
            d->online = 0u;
            d->ping_pending = 0u;
            expired++;
        }
    }
    return expired;
}

uint8_t zb_mesh_device_count(const zb_mesh_registry_t *reg, uint8_t online_only)
{
    size_t i;
    uint8_t count = 0u;
    if (reg == NULL) {
        return 0u;
    }
    for (i = 0u; i < ZB_MESH_MAX_DEVICES; i++) {
        if (reg->devices[i].used && ((online_only == 0u) || reg->devices[i].online)) {
            count++;
        }
    }
    return count;
}

uint8_t zb_mesh_router_count(const zb_mesh_registry_t *reg)
{
    size_t i;
    uint8_t count = 0u;
    if (reg == NULL) {
        return 0u;
    }
    for (i = 0u; i < ZB_MESH_MAX_DEVICES; i++) {
        if (reg->devices[i].used && reg->devices[i].online && (reg->devices[i].role == ZB_ROLE_ROUTER)) {
            count++;
        }
    }
    return count;
}

const zb_mesh_device_t *zb_mesh_find(const zb_mesh_registry_t *reg, uint16_t short_addr)
{
    int idx;
    if (reg == NULL) {
        return NULL;
    }
    idx = find_slot(reg, short_addr, NULL);
    return (idx >= 0) ? &reg->devices[idx] : NULL;
}

size_t zb_mesh_format_json(const zb_mesh_registry_t *reg,
                           uint16_t                  pan_id,
                           uint8_t                   channel,
                           uint32_t                  now_ms,
                           char                     *out_buf,
                           size_t                    out_cap)
{
    mesh_jbuf_t j;
    size_t i;
    int first = 1;
    uint32_t rtt_sum = 0u;
    uint32_t rtt_cnt = 0u;
    uint16_t rtt_max = 0u;

    if ((reg == NULL) || (out_buf == NULL) || (out_cap < 32u)) {
        return 0u;
    }
    j.buf = out_buf;
    j.cap = out_cap;
    j.pos = 0u;
    j.overflow = 0;
    out_buf[0] = '\0';

    for (i = 0u; i < ZB_MESH_MAX_DEVICES; i++) {
        const zb_mesh_device_t *d = &reg->devices[i];
        if (d->used && (d->rtt_samples > 0u)) {
            rtt_sum += (uint32_t)d->avg_rtt_ms;
            rtt_cnt++;
            if (d->max_rtt_ms > rtt_max) {
                rtt_max = d->max_rtt_ms;
            }
        }
    }

    j_str(&j, "{\"pan_id\":");
    j_hex16(&j, pan_id);
    j_str(&j, ",\"channel\":");
    j_u32(&j, (uint32_t)channel);
    j_str(&j, ",\"summary\":{\"total\":");
    j_u32(&j, (uint32_t)zb_mesh_device_count(reg, 0u));
    j_str(&j, ",\"online\":");
    j_u32(&j, (uint32_t)zb_mesh_device_count(reg, 1u));
    j_str(&j, ",\"routers\":");
    j_u32(&j, (uint32_t)zb_mesh_router_count(reg));
    j_str(&j, ",\"rf_rtt_avg_ms\":");
    j_u32(&j, (rtt_cnt > 0u) ? (rtt_sum / rtt_cnt) : 0u);
    j_str(&j, ",\"rf_rtt_max_ms\":");
    j_u32(&j, (uint32_t)rtt_max);
    j_str(&j, ",\"ws_rtt_last_ms\":");
    j_u32(&j, (uint32_t)reg->ws_rtt_last_ms);
    j_str(&j, ",\"ws_rtt_avg_ms\":");
    j_u32(&j, (uint32_t)reg->ws_rtt_avg_ms);
    j_str(&j, ",\"e2e_zcl_to_ws_us\":");
    j_u32(&j, reg->e2e_zcl_to_ws_us);
    j_str(&j, ",\"scan_count\":");
    j_u32(&j, reg->scan_count);
    j_str(&j, "},\"devices\":[");

    for (i = 0u; i < ZB_MESH_MAX_DEVICES; i++) {
        const zb_mesh_device_t *d = &reg->devices[i];
        uint32_t age_s;
        if (!d->used) {
            continue;
        }
        if (!first) {
            j_ch(&j, ',');
        }
        first = 0;
        age_s = (uint32_t)(now_ms - d->last_seen_ms) / 1000UL;
        j_str(&j, "{\"short\":");
        j_hex16(&j, d->short_addr);
        j_str(&j, ",\"ieee\":");
        j_ieee(&j, d->ieee_addr);
        j_str(&j, ",\"role\":");
        j_qstr(&j, role_name(d->role));
        j_str(&j, ",\"type\":");
        j_qstr(&j, dev_type_name(d->dev_type));
        j_str(&j, ",\"name\":");
        j_qstr(&j, d->name);
        j_str(&j, ",\"online\":");
        j_str(&j, d->online ? "true" : "false");
        j_str(&j, ",\"lqi\":");
        j_u32(&j, (uint32_t)d->lqi);
        j_str(&j, ",\"rssi\":");
        j_i32(&j, (int32_t)d->rssi_dbm);
        j_str(&j, ",\"hops\":");
        j_u32(&j, (uint32_t)d->hop_count);
        j_str(&j, ",\"parent\":");
        j_hex16(&j, d->parent_short);
        j_str(&j, ",\"rtt_ms\":");
        j_u32(&j, (uint32_t)d->last_rtt_ms);
        j_str(&j, ",\"rtt_avg_ms\":");
        j_u32(&j, (uint32_t)d->avg_rtt_ms);
        j_str(&j, ",\"rx\":");
        j_u32(&j, d->rx_packets);
        j_str(&j, ",\"tx_fail\":");
        j_u32(&j, d->tx_failures);
        j_str(&j, ",\"age_s\":");
        j_u32(&j, age_s);
        j_ch(&j, '}');
    }

    j_str(&j, "],\"neighbors\":[");
    first = 1;
    for (i = 0u; i < ZB_MESH_MAX_NEIGHBORS; i++) {
        const zb_mesh_neighbor_t *nb = &reg->neighbors[i];
        if (!nb->used) {
            continue;
        }
        if (!first) {
            j_ch(&j, ',');
        }
        first = 0;
        j_str(&j, "{\"src\":");
        j_hex16(&j, nb->src_short);
        j_str(&j, ",\"dst\":");
        j_hex16(&j, nb->dst_short);
        j_str(&j, ",\"lqi\":");
        j_u32(&j, (uint32_t)nb->lqi);
        j_str(&j, ",\"depth\":");
        j_u32(&j, (uint32_t)nb->depth);
        j_str(&j, ",\"rel\":");
        j_u32(&j, (uint32_t)nb->relationship);
        j_str(&j, ",\"rx_on_idle\":");
        j_str(&j, nb->rx_on_idle ? "true" : "false");
        j_ch(&j, '}');
    }
    j_str(&j, "]}");
    return j.overflow ? 0u : j.pos;
}
