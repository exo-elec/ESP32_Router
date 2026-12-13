/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 60_presentation
 * File         : 60_presentation/ws_json_codec.c
 * Version      : 1.0
 *
 * Brief description:
 * Zero-heap strict-C89 JSON formatter and control command router for EFR32_Flutter WebSocket.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#include "60_presentation/ws_json_codec.h"

#include <string.h>

typedef struct {
    char  *buf;
    size_t cap;
    size_t pos;
    uint8_t overflow;
} jbuf_t;

static void jbuf_init(jbuf_t *jb, char *buf, size_t cap)
{
    jb->buf = buf;
    jb->cap = cap;
    jb->pos = 0u;
    jb->overflow = 0u;
    if ((buf != NULL) && (cap > 0u)) {
        buf[0] = '\0';
    } else {
        jb->overflow = 1u;
    }
}

static void jbuf_putc(jbuf_t *jb, char c)
{
    if ((jb->overflow != 0u) || (jb->pos + 1u >= jb->cap)) {
        jb->overflow = 1u;
        return;
    }
    jb->buf[jb->pos++] = c;
    jb->buf[jb->pos] = '\0';
}

static void jbuf_puts(jbuf_t *jb, const char *s)
{
    if (s == NULL) {
        return;
    }
    while (*s != '\0') {
        jbuf_putc(jb, *s);
        s++;
    }
}

static void jbuf_put_escaped_str(jbuf_t *jb, const char *s)
{
    unsigned char ch;

    jbuf_putc(jb, '"');
    if (s != NULL) {
        while (*s != '\0') {
            ch = (unsigned char)*s;
            if ((ch == '"') || (ch == '\\')) {
                jbuf_putc(jb, '\\');
                jbuf_putc(jb, (char)ch);
            } else if (ch >= 0x20u && ch <= 0x7Eu) {
                jbuf_putc(jb, (char)ch);
            }
            s++;
        }
    }
    jbuf_putc(jb, '"');
}

static void jbuf_put_u32(jbuf_t *jb, uint32_t v)
{
    char tmp[12];
    size_t n;

    n = 0u;
    if (v == 0UL) {
        jbuf_putc(jb, '0');
        return;
    }
    while (v > 0UL) {
        tmp[n++] = (char)('0' + (v % 10UL));
        v /= 10UL;
    }
    while (n > 0u) {
        n--;
        jbuf_putc(jb, tmp[n]);
    }
}

static void jbuf_put_i32(jbuf_t *jb, int32_t v)
{
    uint32_t mag;

    if (v < 0) {
        jbuf_putc(jb, '-');
        mag = (uint32_t)(-(v + 1)) + 1UL;
        jbuf_put_u32(jb, mag);
    } else {
        jbuf_put_u32(jb, (uint32_t)v);
    }
}

static void jbuf_put_fixed1_u16(jbuf_t *jb, uint16_t x10)
{
    jbuf_put_u32(jb, (uint32_t)(x10 / 10u));
    jbuf_putc(jb, '.');
    jbuf_putc(jb, (char)('0' + (x10 % 10u)));
}

static void jbuf_put_fixed1_i16(jbuf_t *jb, int16_t x10)
{
    uint16_t mag;

    if (x10 < 0) {
        jbuf_putc(jb, '-');
        mag = (uint16_t)(-(int32_t)x10);
    } else {
        mag = (uint16_t)x10;
    }
    jbuf_put_fixed1_u16(jb, mag);
}

static void jbuf_put_bool(jbuf_t *jb, uint8_t b)
{
    jbuf_puts(jb, (b != 0u) ? "true" : "false");
}

/* Locate a JSON key ("key":) inside a bounded input slice. Returns pointer right after ':'. */
static const char *find_json_value(const char *json, size_t len, const char *key)
{
    size_t klen;
    size_t i;

    klen = strlen(key);
    if ((json == NULL) || (len < klen + 3u)) {
        return NULL;
    }

    for (i = 0u; i + klen + 2u < len; i++) {
        if ((json[i] == '"') &&
            (memcmp(&json[i + 1u], key, klen) == 0) &&
            (json[i + 1u + klen] == '"')) {
            size_t j;
            j = i + 2u + klen;
            while ((j < len) && ((json[j] == ' ') || (json[j] == '\t') ||
                                 (json[j] == '\r') || (json[j] == '\n'))) {
                j++;
            }
            if ((j < len) && (json[j] == ':')) {
                j++;
                while ((j < len) && ((json[j] == ' ') || (json[j] == '\t') ||
                                     (json[j] == '\r') || (json[j] == '\n'))) {
                    j++;
                }
                if (j < len) {
                    return &json[j];
                }
            }
        }
    }
    return NULL;
}

static int parse_json_str(const char *json, size_t len, const char *key,
                          char *out, size_t out_cap)
{
    const char *p;
    const char *end;
    size_t n;

    if ((out == NULL) || (out_cap == 0u)) {
        return 0;
    }
    out[0] = '\0';
    p = find_json_value(json, len, key);
    if ((p == NULL) || (*p != '"')) {
        return 0;
    }
    p++;
    end = json + len;
    n = 0u;
    while ((p < end) && (*p != '"')) {
        if ((*p == '\\') && ((p + 1) < end)) {
            p++;
        }
        if (n + 1u < out_cap) {
            out[n++] = *p;
        }
        p++;
    }
    if ((p >= end) || (*p != '"')) {
        out[0] = '\0';
        return 0;
    }
    out[n] = '\0';
    return 1;
}

static int parse_json_i32(const char *json, size_t len, const char *key, int32_t *out)
{
    const char *p;
    const char *end;
    int neg;
    int32_t val;
    int digits;

    p = find_json_value(json, len, key);
    if (p == NULL) {
        return 0;
    }
    end = json + len;
    neg = 0;
    if ((p < end) && (*p == '-')) {
        neg = 1;
        p++;
    }
    val = 0;
    digits = 0;
    while ((p < end) && (*p >= '0') && (*p <= '9')) {
        val = (val * 10) + (int32_t)(*p - '0');
        digits = 1;
        p++;
    }
    if (digits == 0) {
        return 0;
    }
    *out = (neg != 0) ? -val : val;
    return 1;
}

/* Count top-level JSON objects inside `"zones":[ {...}, {...} ]`.
 * Returns -1 if `"zones"` is absent or not a valid JSON array, or non-negative object count. */
static int count_json_zones_array(const char *json, size_t len)
{
    const char *p;
    const char *end;
    int depth_arr;
    int depth_obj;
    int in_str;
    int count;

    p = find_json_value(json, len, "zones");
    if ((p == NULL) || (*p != '[')) {
        return -1;
    }
    end = json + len;
    depth_arr = 0;
    depth_obj = 0;
    in_str = 0;
    count = 0;

    while (p < end) {
        char c;
        c = *p;
        if (in_str != 0) {
            if ((c == '\\') && ((p + 1) < end)) {
                p += 2;
                continue;
            }
            if (c == '"') {
                in_str = 0;
            }
        } else {
            if (c == '"') {
                in_str = 1;
            } else if (c == '[') {
                depth_arr++;
            } else if (c == ']') {
                depth_arr--;
                if (depth_arr == 0) {
                    return count;
                }
            } else if (c == '{') {
                if ((depth_arr == 1) && (depth_obj == 0)) {
                    count++;
                }
                depth_obj++;
            } else if (c == '}') {
                if (depth_obj > 0) {
                    depth_obj--;
                }
            }
        }
        p++;
    }
    return -1;
}

static void copy_cstr(char *dst, size_t dst_cap, const char *src)
{
    size_t i;

    if ((dst == NULL) || (dst_cap == 0u)) {
        return;
    }
    i = 0u;
    if (src != NULL) {
        while ((src[i] != '\0') && ((i + 1u) < dst_cap)) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

static ws_room_layout_meta_t *find_or_alloc_room(ws_codec_state_t *ctx,
                                                 const char *room_id,
                                                 int create_if_missing)
{
    size_t i;
    ws_room_layout_meta_t *empty_slot;

    empty_slot = NULL;
    for (i = 0u; i < WS_CODEC_MAX_ROOMS; i++) {
        if ((ctx->rooms[i].valid != 0u) && (strcmp(ctx->rooms[i].room_id, room_id) == 0)) {
            return &ctx->rooms[i];
        }
        if ((ctx->rooms[i].valid == 0u) && (empty_slot == NULL)) {
            empty_slot = &ctx->rooms[i];
        }
    }
    if (create_if_missing == 0) {
        return NULL;
    }
    if (empty_slot == NULL) {
        empty_slot = &ctx->rooms[0];
    }
    memset(empty_slot, 0, sizeof(*empty_slot));
    copy_cstr(empty_slot->room_id, sizeof(empty_slot->room_id), room_id);
    empty_slot->valid = 1u;
    return empty_slot;
}

void ws_codec_init(ws_codec_state_t *ctx)
{
    if (ctx == NULL) {
        return;
    }
    memset(ctx, 0, sizeof(*ctx));
}

size_t ws_codec_format_vitals_json(ws_codec_state_t *ctx,
                                   const zcl_efr32_snapshot_t *snap,
                                   char *out,
                                   size_t out_cap)
{
    jbuf_t jb;
    const char *branch_str;

    if ((snap == NULL) || (out == NULL) || (out_cap < 32u)) {
        if (ctx != NULL) {
            ctx->format_errors++;
        }
        return 0u;
    }

    branch_str = (snap->branch_id == 1u) ? "dev/car" : "dev/air";
    jbuf_init(&jb, out, out_cap);

    jbuf_puts(&jb, "{\"occupied\":");
    jbuf_put_bool(&jb, snap->occupied);

    jbuf_puts(&jb, ",\"heart_rate_bpm\":");
    if ((snap->occupied != 0u) && (snap->hr_bpm_x10 > 0u)) {
        jbuf_put_fixed1_u16(&jb, snap->hr_bpm_x10);
    } else {
        jbuf_puts(&jb, "null");
    }

    jbuf_puts(&jb, ",\"respiration_rate_rpm\":");
    if ((snap->occupied != 0u) && (snap->rr_rpm_x10 > 0u)) {
        jbuf_put_fixed1_u16(&jb, snap->rr_rpm_x10);
    } else {
        jbuf_puts(&jb, "null");
    }

    jbuf_puts(&jb, ",\"signal_quality\":");
    jbuf_put_u32(&jb, (uint32_t)snap->signal_quality);

    jbuf_puts(&jb, ",\"vital_state\":");
    jbuf_put_escaped_str(&jb, zcl_efr32_vital_state_name(snap->vital_state));

    jbuf_puts(&jb, ",\"state_confidence\":");
    jbuf_put_u32(&jb, (uint32_t)snap->state_confidence);

    jbuf_puts(&jb, ",\"ddisp_um\":");
    jbuf_put_fixed1_i16(&jb, snap->ddisp_um_x10);

    jbuf_puts(&jb, ",\"branch\":");
    jbuf_put_escaped_str(&jb, branch_str);

    jbuf_puts(&jb, ",\"timestamp_ms\":");
    jbuf_put_u32(&jb, snap->timestamp_ms);

    jbuf_puts(&jb, ",\"awake_member\":");
    jbuf_put_escaped_str(&jb, zcl_efr32_awake_member_name(snap->awake_member));

    jbuf_puts(&jb, ",\"fall_alert\":");
    jbuf_put_bool(&jb, snap->fall_alert);

    jbuf_puts(&jb, ",\"bed_exit\":");
    jbuf_put_bool(&jb, snap->bed_exit);

    jbuf_puts(&jb, ",\"fan_3d_vetoed\":");
    jbuf_put_bool(&jb, snap->fan_3d_vetoed);

    jbuf_puts(&jb, ",\"radar_trouble\":");
    jbuf_put_bool(&jb, snap->radar_trouble);

    jbuf_puts(&jb, ",\"link_stale\":");
    jbuf_put_bool(&jb, snap->link_stale);

    jbuf_puts(&jb, ",\"lqi\":");
    jbuf_put_u32(&jb, (uint32_t)snap->lqi);

    jbuf_puts(&jb, ",\"rssi_dbm\":");
    jbuf_put_i32(&jb, (int32_t)snap->rssi_dbm);

    jbuf_puts(&jb, ",\"posture\":");
    jbuf_put_escaped_str(&jb, zcl_exo_posture_name(snap->posture));

    jbuf_puts(&jb, ",\"target_x_cm\":");
    if (snap->has_target_xy != 0u) {
        jbuf_put_i32(&jb, (int32_t)snap->target_x_cm);
    } else {
        jbuf_puts(&jb, "null");
    }

    jbuf_puts(&jb, ",\"target_y_cm\":");
    if (snap->has_target_xy != 0u) {
        jbuf_put_i32(&jb, (int32_t)snap->target_y_cm);
    } else {
        jbuf_puts(&jb, "null");
    }

    jbuf_puts(&jb, ",\"active_zone_type\":");
    jbuf_put_u32(&jb, (uint32_t)snap->active_zone_type);

    jbuf_puts(&jb, ",\"hrv_rmssd_ms\":");
    if (snap->hrv_rmssd_ms_x10 > 0u) {
        jbuf_put_fixed1_u16(&jb, snap->hrv_rmssd_ms_x10);
    } else {
        jbuf_puts(&jb, "null");
    }

    jbuf_puts(&jb, ",\"hrv_sdnn_ms\":");
    if (snap->hrv_sdnn_ms_x10 > 0u) {
        jbuf_put_fixed1_u16(&jb, snap->hrv_sdnn_ms_x10);
    } else {
        jbuf_puts(&jb, "null");
    }

    jbuf_puts(&jb, ",\"resp_pause_flag\":");
    jbuf_put_bool(&jb, snap->resp_pause_flag);

    jbuf_puts(&jb, ",\"hvac_pmv_band\":");
    if (snap->has_pmv != 0u) {
        jbuf_put_i32(&jb, (int32_t)snap->hvac_pmv_band);
    } else {
        jbuf_puts(&jb, "null");
    }

    jbuf_puts(&jb, ",\"radar_sleeping\":");
    jbuf_put_bool(&jb, snap->radar_sleeping);

    jbuf_puts(&jb, ",\"radome_blocked\":");
    jbuf_put_bool(&jb, snap->radome_blocked);

    jbuf_puts(&jb, ",\"co_sleep_guarded\":");
    jbuf_put_bool(&jb, snap->co_sleep_guarded);

    jbuf_puts(&jb, ",\"co_sleep_separated\":");
    jbuf_put_bool(&jb, snap->co_sleep_separated);

    jbuf_puts(&jb, ",\"co_sleepers\":[");
    {
        uint8_t ci;
        uint8_t ccnt = (snap->co_sleep_count <= ZCL_EXO_MAX_CO_SLEEPERS)
            ? snap->co_sleep_count : (uint8_t)ZCL_EXO_MAX_CO_SLEEPERS;
        for (ci = 0u; ci < ccnt; ci++) {
            const zcl_exo_cosleeper_t *cs = &snap->co_sleepers[ci];
            if (ci > 0u) {
                jbuf_putc(&jb, ',');
            }
            jbuf_puts(&jb, "{\"occupied\":");
            jbuf_put_bool(&jb, cs->occupied);
            jbuf_puts(&jb, ",\"heart_rate_bpm\":");
            jbuf_put_u32(&jb, (uint32_t)cs->hr_bpm);
            jbuf_puts(&jb, ",\"respiration_rate_rpm\":");
            jbuf_put_u32(&jb, (uint32_t)cs->rr_rpm);
            jbuf_puts(&jb, ",\"vital_state\":");
            jbuf_put_escaped_str(&jb, zcl_efr32_vital_state_name(cs->vital_state));
            jbuf_puts(&jb, ",\"posture\":");
            jbuf_put_escaped_str(&jb, zcl_exo_posture_name(cs->posture));
            jbuf_puts(&jb, ",\"spatially_separated\":");
            jbuf_put_bool(&jb, cs->spatially_separated);
            jbuf_putc(&jb, '}');
        }
    }
    jbuf_putc(&jb, ']');

    jbuf_putc(&jb, '}');

    if (jb.overflow != 0u) {
        if (ctx != NULL) {
            ctx->format_errors++;
        }
        return 0u;
    }
    if (ctx != NULL) {
        ctx->tx_vitals_frames++;
    }
    return jb.pos;
}

size_t ws_codec_handle_client_json(ws_codec_state_t *ctx,
                                   const char *in_json,
                                   size_t in_len,
                                   char *reply_out,
                                   size_t reply_cap)
{
    char cmd[WS_CODEC_MAX_CMD_NAME];
    char room_id[WS_CODEC_MAX_ROOM_ID];
    char dev_id[WS_CODEC_MAX_DEVICE_ID];
    int32_t seq;
    int32_t tmp_i32;
    jbuf_t jb;

    if ((ctx == NULL) || (in_json == NULL) || (in_len == 0u) ||
        (reply_out == NULL) || (reply_cap < 32u)) {
        return 0u;
    }

    if (parse_json_str(in_json, in_len, "cmd", cmd, sizeof(cmd)) == 0) {
        return 0u;
    }
    ctx->rx_ctrl_cmds++;
    jbuf_init(&jb, reply_out, reply_cap);

    if (strcmp(cmd, "flash_zone.push") == 0) {
        int zone_count;
        ws_room_layout_meta_t *slot;

        seq = 0;
        (void)parse_json_i32(in_json, in_len, "seq", &seq);
        if ((parse_json_str(in_json, in_len, "room_id", room_id, sizeof(room_id)) == 0) ||
            (room_id[0] == '\0')) {
            jbuf_puts(&jb, "{\"type\":\"flash_zone.ack\",\"ok\":false,\"room_id\":\"\",\"seq\":");
            jbuf_put_i32(&jb, seq);
            jbuf_puts(&jb, ",\"error\":\"missing room_id\"}");
            return (jb.overflow == 0u) ? jb.pos : 0u;
        }
        zone_count = count_json_zones_array(in_json, in_len);
        if ((zone_count < 0) || (zone_count > (int)WS_CODEC_MAX_ZONES)) {
            jbuf_puts(&jb, "{\"type\":\"flash_zone.ack\",\"ok\":false,\"room_id\":");
            jbuf_put_escaped_str(&jb, room_id);
            jbuf_puts(&jb, ",\"seq\":");
            jbuf_put_i32(&jb, seq);
            jbuf_puts(&jb, ",\"error\":\"zones must be a list of at most 12 entries\"}");
            return (jb.overflow == 0u) ? jb.pos : 0u;
        }
        slot = find_or_alloc_room(ctx, room_id, 1);
        slot->zone_count = (uint8_t)zone_count;
        slot->preset_id = (parse_json_i32(in_json, in_len, "preset_id", &tmp_i32) != 0)
            ? (uint8_t)tmp_i32 : 0u;
        slot->width_cm = (parse_json_i32(in_json, in_len, "width_cm", &tmp_i32) != 0)
            ? (uint16_t)tmp_i32 : 400u;
        slot->depth_cm = (parse_json_i32(in_json, in_len, "depth_cm", &tmp_i32) != 0)
            ? (uint16_t)tmp_i32 : 500u;
        slot->mount_x_cm = (parse_json_i32(in_json, in_len, "mount_x_cm", &tmp_i32) != 0)
            ? (int16_t)tmp_i32 : 0;
        slot->room_flags = (parse_json_i32(in_json, in_len, "room_flags", &tmp_i32) != 0)
            ? (uint8_t)tmp_i32 : 1u;
        ctx->zone_pushes_ok++;

        jbuf_puts(&jb, "{\"type\":\"flash_zone.ack\",\"ok\":true,\"room_id\":");
        jbuf_put_escaped_str(&jb, room_id);
        jbuf_puts(&jb, ",\"zone_count\":");
        jbuf_put_u32(&jb, (uint32_t)slot->zone_count);
        jbuf_puts(&jb, ",\"seq\":");
        jbuf_put_i32(&jb, seq);
        jbuf_putc(&jb, '}');
        return (jb.overflow == 0u) ? jb.pos : 0u;
    }

    if (strcmp(cmd, "flash_zone.pull") == 0) {
        ws_room_layout_meta_t *slot;
        ws_room_layout_meta_t def_meta;

        (void)parse_json_str(in_json, in_len, "room_id", room_id, sizeof(room_id));
        slot = find_or_alloc_room(ctx, room_id, 0);
        if (slot == NULL) {
            memset(&def_meta, 0, sizeof(def_meta));
            copy_cstr(def_meta.room_id, sizeof(def_meta.room_id), room_id);
            def_meta.width_cm = 400u;
            def_meta.depth_cm = 500u;
            slot = &def_meta;
        }
        jbuf_puts(&jb, "{\"type\":\"flash_zone.state\",\"room_id\":");
        jbuf_put_escaped_str(&jb, slot->room_id);
        jbuf_puts(&jb, ",\"preset_id\":");
        jbuf_put_u32(&jb, (uint32_t)slot->preset_id);
        jbuf_puts(&jb, ",\"width_cm\":");
        jbuf_put_u32(&jb, (uint32_t)slot->width_cm);
        jbuf_puts(&jb, ",\"depth_cm\":");
        jbuf_put_u32(&jb, (uint32_t)slot->depth_cm);
        jbuf_puts(&jb, ",\"mount_x_cm\":");
        jbuf_put_i32(&jb, (int32_t)slot->mount_x_cm);
        jbuf_puts(&jb, ",\"room_flags\":");
        jbuf_put_u32(&jb, (uint32_t)slot->room_flags);
        jbuf_puts(&jb, ",\"zone_count\":");
        jbuf_put_u32(&jb, (uint32_t)slot->zone_count);
        jbuf_puts(&jb, ",\"zones\":[]}");
        return (jb.overflow == 0u) ? jb.pos : 0u;
    }

    if ((strncmp(cmd, "ir.", 3u) == 0) ||
        (strncmp(cmd, "plug.", 5u) == 0) ||
        (strncmp(cmd, "room.", 5u) == 0) ||
        (strncmp(cmd, "hub.", 4u) == 0) ||
        (strncmp(cmd, "home.", 5u) == 0) ||
        (strncmp(cmd, "automation.", 11u) == 0) ||
        (strncmp(cmd, "device.", 7u) == 0) ||
        (strncmp(cmd, "hvac.", 5u) == 0) ||
        (strncmp(cmd, "activity.", 9u) == 0)) {
        dev_id[0] = '\0';
        if (parse_json_str(in_json, in_len, "device_id", dev_id, sizeof(dev_id)) == 0) {
            (void)parse_json_str(in_json, in_len, "target", dev_id, sizeof(dev_id));
        }
        ctx->hub_cmds_ok++;
        jbuf_puts(&jb, "{\"type\":\"hub_cmd.ack\",\"ok\":true,\"cmd\":");
        jbuf_put_escaped_str(&jb, cmd);
        jbuf_puts(&jb, ",\"device_id\":");
        if (dev_id[0] != '\0') {
            jbuf_put_escaped_str(&jb, dev_id);
        } else {
            jbuf_puts(&jb, "null");
        }
        jbuf_putc(&jb, '}');
        return (jb.overflow == 0u) ? jb.pos : 0u;
    }

    return 0u;
}
