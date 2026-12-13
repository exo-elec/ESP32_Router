/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 70_application/75_core
 * File         : 70_application/75_core/edge_rules.h
 * Version      : 0.5.0
 *
 * Brief description:
 * Deterministic local edge automation engine (Apple Home Hub local-execution model).
 * Evaluates rising/falling transitions on EFR32 radar vitals & IAS safety alerts in < 50 us
 * directly on ESP32-S3 with zero phone/cloud dependency, per-rule cooldown anti-chatter, and
 * Zigbee Smart Plug On/Off (0x0006) action dispatch.
 * Strict C89, zero heap, SDK-free.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#ifndef EDGE_RULES_H
#define EDGE_RULES_H

#include <stddef.h>
#include <stdint.h>

#include "30_network/zcl_efr32.h"

#ifdef __cplusplus
extern "C" {
#endif

#define EDGE_RULES_MAX                8u
#define EDGE_RULE_DEFAULT_COOLDOWN_S  10u

/* Trigger IDs */
#define EDGE_TRIG_NONE                0u
#define EDGE_TRIG_FALL_ALERT          1u
#define EDGE_TRIG_BED_EXIT            2u
#define EDGE_TRIG_OCCUPIED            3u
#define EDGE_TRIG_VACANT              4u
#define EDGE_TRIG_SLEEP_DEEP          5u
#define EDGE_TRIG_WAKE_UP             6u

/* Action IDs (match ZCL On/Off 0x0006 commands) */
#define EDGE_ACT_PLUG_OFF             0u
#define EDGE_ACT_PLUG_ON              1u
#define EDGE_ACT_PLUG_TOGGLE          2u

typedef struct {
    uint8_t  id;
    uint8_t  enabled;
    uint8_t  trigger;
    uint8_t  action;
    uint16_t target_short;
    uint8_t  target_ep;
    uint8_t  cooldown_s;
    uint32_t last_fire_ms;
    uint32_t fire_count;
    uint8_t  has_fired;
    uint8_t  used;
} edge_rule_t;

typedef struct {
    uint8_t  rule_id;
    uint8_t  trigger;
    uint16_t target_short;
    uint8_t  target_ep;
    uint8_t  action;
} edge_rule_fire_t;

typedef struct {
    edge_rule_t rules[EDGE_RULES_MAX];
    uint8_t     prev_valid;
    uint8_t     prev_occupied;
    uint8_t     prev_fall;
    uint8_t     prev_bed_exit;
    uint8_t     prev_asleep;
    uint32_t    total_fires;
} edge_rules_engine_t;

void edge_rules_init(edge_rules_engine_t *eng);

/* Add a new rule. Returns rule id (1..8) or 0 on full / invalid args. */
uint8_t edge_rules_add(edge_rules_engine_t *eng,
                       uint8_t              trigger,
                       uint16_t             target_short,
                       uint8_t              target_ep,
                       uint8_t              action,
                       uint8_t              cooldown_s);

int edge_rules_set_enabled(edge_rules_engine_t *eng, uint8_t rule_id, uint8_t enabled);
int edge_rules_delete(edge_rules_engine_t *eng, uint8_t rule_id);

/* Evaluate live snapshot transitions. Populates out_fires[0..max_fires-1]; returns count fired. */
size_t edge_rules_evaluate(edge_rules_engine_t        *eng,
                           const zcl_efr32_snapshot_t *snap,
                           uint32_t                    now_ms,
                           edge_rule_fire_t           *out_fires,
                           size_t                      max_fires);

const char *edge_rules_trigger_name(uint8_t trigger);
const char *edge_rules_action_name(uint8_t action);

size_t edge_rules_format_json(const edge_rules_engine_t *eng, char *out_buf, size_t out_cap);

#ifdef __cplusplus
}
#endif

#endif /* EDGE_RULES_H */
