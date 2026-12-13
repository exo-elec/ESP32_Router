/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 70_application/75_core
 * File         : 70_application/75_core/edge_rules.c
 * Version      : 0.5.0
 *
 * Brief description:
 * Strict-C89 zero-heap deterministic local edge automation engine.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#include "70_application/75_core/edge_rules.h"

#include <string.h>

typedef struct {
    char  *buf;
    size_t cap;
    size_t pos;
    int    overflow;
} rule_jbuf_t;

static void rj_ch(rule_jbuf_t *j, char c)
{
    if (j->pos + 1u < j->cap) {
        j->buf[j->pos++] = c;
        j->buf[j->pos] = '\0';
    } else {
        j->overflow = 1;
    }
}

static void rj_str(rule_jbuf_t *j, const char *s)
{
    if (s == NULL) {
        return;
    }
    while (*s != '\0') {
        rj_ch(j, *s++);
    }
}

static void rj_u32(rule_jbuf_t *j, uint32_t v)
{
    char tmp[12];
    size_t n = 0u;
    if (v == 0u) {
        rj_ch(j, '0');
        return;
    }
    while ((v > 0u) && (n < sizeof(tmp))) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0u) {
        n--;
        rj_ch(j, tmp[n]);
    }
}

static void rj_hex16(rule_jbuf_t *j, uint16_t v)
{
    static const char hex[] = "0123456789ABCDEF";
    rj_str(j, "\"0x");
    rj_ch(j, hex[(v >> 12u) & 0x0Fu]);
    rj_ch(j, hex[(v >> 8u) & 0x0Fu]);
    rj_ch(j, hex[(v >> 4u) & 0x0Fu]);
    rj_ch(j, hex[v & 0x0Fu]);
    rj_ch(j, '"');
}

void edge_rules_init(edge_rules_engine_t *eng)
{
    if (eng == NULL) {
        return;
    }
    (void)memset(eng, 0, sizeof(*eng));
}

uint8_t edge_rules_add(edge_rules_engine_t *eng,
                       uint8_t              trigger,
                       uint16_t             target_short,
                       uint8_t              target_ep,
                       uint8_t              action,
                       uint8_t              cooldown_s)
{
    size_t i;
    if ((eng == NULL) || (trigger < EDGE_TRIG_FALL_ALERT) || (trigger > EDGE_TRIG_WAKE_UP)) {
        return 0u;
    }
    if ((target_short == 0x0000u) || (target_ep == 0u) || (action > EDGE_ACT_PLUG_TOGGLE)) {
        return 0u;
    }
    for (i = 0u; i < EDGE_RULES_MAX; i++) {
        if (!eng->rules[i].used) {
            edge_rule_t *r = &eng->rules[i];
            (void)memset(r, 0, sizeof(*r));
            r->id = (uint8_t)(i + 1u);
            r->enabled = 1u;
            r->trigger = trigger;
            r->action = action;
            r->target_short = target_short;
            r->target_ep = target_ep;
            r->cooldown_s = (cooldown_s > 0u) ? cooldown_s : EDGE_RULE_DEFAULT_COOLDOWN_S;
            r->used = 1u;
            return r->id;
        }
    }
    return 0u;
}

int edge_rules_set_enabled(edge_rules_engine_t *eng, uint8_t rule_id, uint8_t enabled)
{
    if ((eng == NULL) || (rule_id < 1u) || (rule_id > EDGE_RULES_MAX)) {
        return -1;
    }
    if (!eng->rules[rule_id - 1u].used) {
        return -1;
    }
    eng->rules[rule_id - 1u].enabled = enabled ? 1u : 0u;
    return 0;
}

int edge_rules_delete(edge_rules_engine_t *eng, uint8_t rule_id)
{
    if ((eng == NULL) || (rule_id < 1u) || (rule_id > EDGE_RULES_MAX)) {
        return -1;
    }
    if (!eng->rules[rule_id - 1u].used) {
        return -1;
    }
    (void)memset(&eng->rules[rule_id - 1u], 0, sizeof(eng->rules[rule_id - 1u]));
    return 0;
}

static uint8_t is_asleep_state(uint8_t st)
{
    return (uint8_t)((st == 3u) || (st == 4u) || (st == 5u)); /* LIGHT / DEEP / REM */
}

size_t edge_rules_evaluate(edge_rules_engine_t        *eng,
                           const zcl_efr32_snapshot_t *snap,
                           uint32_t                    now_ms,
                           edge_rule_fire_t           *out_fires,
                           size_t                      max_fires)
{
    uint8_t cur_occ;
    uint8_t cur_fall;
    uint8_t cur_bed;
    uint8_t cur_asleep;
    uint8_t trig_mask = 0u;
    size_t i;
    size_t fired = 0u;

    if ((eng == NULL) || (snap == NULL) || (snap->link_stale != 0u)) {
        return 0u;
    }
    cur_occ = snap->occupied ? 1u : 0u;
    cur_fall = snap->fall_alert ? 1u : 0u;
    cur_bed = snap->bed_exit ? 1u : 0u;
    cur_asleep = (cur_occ && is_asleep_state(snap->vital_state)) ? 1u : 0u;

    if (!eng->prev_valid) {
        /* First valid sample: still fire immediately on active safety alerts (fall/bed-exit). */
        if (cur_fall) {
            trig_mask |= (uint8_t)(1u << EDGE_TRIG_FALL_ALERT);
        }
        if (cur_bed) {
            trig_mask |= (uint8_t)(1u << EDGE_TRIG_BED_EXIT);
        }
    } else {
        if (cur_fall && !eng->prev_fall) {
            trig_mask |= (uint8_t)(1u << EDGE_TRIG_FALL_ALERT);
        }
        if (cur_bed && !eng->prev_bed_exit) {
            trig_mask |= (uint8_t)(1u << EDGE_TRIG_BED_EXIT);
        }
        if (cur_occ && !eng->prev_occupied) {
            trig_mask |= (uint8_t)(1u << EDGE_TRIG_OCCUPIED);
        }
        if (!cur_occ && eng->prev_occupied) {
            trig_mask |= (uint8_t)(1u << EDGE_TRIG_VACANT);
        }
        if (cur_asleep && !eng->prev_asleep) {
            trig_mask |= (uint8_t)(1u << EDGE_TRIG_SLEEP_DEEP);
        }
        if (!cur_asleep && eng->prev_asleep) {
            trig_mask |= (uint8_t)(1u << EDGE_TRIG_WAKE_UP);
        }
    }

    eng->prev_valid = 1u;
    eng->prev_occupied = cur_occ;
    eng->prev_fall = cur_fall;
    eng->prev_bed_exit = cur_bed;
    eng->prev_asleep = cur_asleep;

    if (trig_mask == 0u) {
        return 0u;
    }

    for (i = 0u; i < EDGE_RULES_MAX; i++) {
        edge_rule_t *r = &eng->rules[i];
        uint32_t cd_ms;
        if (!r->used || !r->enabled) {
            continue;
        }
        if ((trig_mask & (uint8_t)(1u << r->trigger)) == 0u) {
            continue;
        }
        cd_ms = (uint32_t)r->cooldown_s * 1000UL;
        if (r->has_fired && ((uint32_t)(now_ms - r->last_fire_ms) < cd_ms)) {
            continue;
        }
        r->last_fire_ms = now_ms;
        r->has_fired = 1u;
        r->fire_count++;
        eng->total_fires++;
        if ((out_fires != NULL) && (fired < max_fires)) {
            out_fires[fired].rule_id = r->id;
            out_fires[fired].trigger = r->trigger;
            out_fires[fired].target_short = r->target_short;
            out_fires[fired].target_ep = r->target_ep;
            out_fires[fired].action = r->action;
        }
        fired++;
    }
    return fired;
}

const char *edge_rules_trigger_name(uint8_t trigger)
{
    switch (trigger) {
    case EDGE_TRIG_FALL_ALERT: return "FALL_ALERT";
    case EDGE_TRIG_BED_EXIT:   return "BED_EXIT";
    case EDGE_TRIG_OCCUPIED:   return "OCCUPIED";
    case EDGE_TRIG_VACANT:     return "VACANT";
    case EDGE_TRIG_SLEEP_DEEP: return "SLEEP_DEEP";
    case EDGE_TRIG_WAKE_UP:    return "WAKE_UP";
    default:                   return "NONE";
    }
}

const char *edge_rules_action_name(uint8_t action)
{
    switch (action) {
    case EDGE_ACT_PLUG_OFF:    return "PLUG_OFF";
    case EDGE_ACT_PLUG_ON:     return "PLUG_ON";
    case EDGE_ACT_PLUG_TOGGLE: return "PLUG_TOGGLE";
    default:                   return "UNKNOWN";
    }
}

size_t edge_rules_format_json(const edge_rules_engine_t *eng, char *out_buf, size_t out_cap)
{
    rule_jbuf_t j;
    size_t i;
    int first = 1;

    if ((eng == NULL) || (out_buf == NULL) || (out_cap < 32u)) {
        return 0u;
    }
    j.buf = out_buf;
    j.cap = out_cap;
    j.pos = 0u;
    j.overflow = 0;
    out_buf[0] = '\0';

    rj_str(&j, "{\"total_fires\":");
    rj_u32(&j, eng->total_fires);
    rj_str(&j, ",\"rules\":[");
    for (i = 0u; i < EDGE_RULES_MAX; i++) {
        const edge_rule_t *r = &eng->rules[i];
        if (!r->used) {
            continue;
        }
        if (!first) {
            rj_ch(&j, ',');
        }
        first = 0;
        rj_str(&j, "{\"id\":");
        rj_u32(&j, (uint32_t)r->id);
        rj_str(&j, ",\"enabled\":");
        rj_str(&j, r->enabled ? "true" : "false");
        rj_str(&j, ",\"trigger\":\"");
        rj_str(&j, edge_rules_trigger_name(r->trigger));
        rj_str(&j, "\",\"trigger_id\":");
        rj_u32(&j, (uint32_t)r->trigger);
        rj_str(&j, ",\"target_short\":");
        rj_hex16(&j, r->target_short);
        rj_str(&j, ",\"target_ep\":");
        rj_u32(&j, (uint32_t)r->target_ep);
        rj_str(&j, ",\"action\":\"");
        rj_str(&j, edge_rules_action_name(r->action));
        rj_str(&j, "\",\"action_id\":");
        rj_u32(&j, (uint32_t)r->action);
        rj_str(&j, ",\"cooldown_s\":");
        rj_u32(&j, (uint32_t)r->cooldown_s);
        rj_str(&j, ",\"fire_count\":");
        rj_u32(&j, r->fire_count);
        rj_ch(&j, '}');
    }
    rj_str(&j, "]}");
    return j.overflow ? 0u : j.pos;
}
