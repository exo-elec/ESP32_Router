/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 30_network
 * File         : 30_network/zcl_efr32.c
 * Version      : 1.0
 *
 * Brief description:
 * Zigbee 3.0 ZCL EP1..EP6 + IAS Zone (0x0500) state aggregator and mandatory fail-closed safety
 * guard for EFR32_Zigbee nodes.
 *
 * Strict C89, zero heap.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#include "30_network/zcl_efr32.h"

#include <string.h>

static uint16_t rd_u16_le(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0]) | (((uint16_t)p[1]) << 8u));
}

static uint32_t rd_u32_le(const uint8_t *p)
{
    return ((uint32_t)p[0]) |
           (((uint32_t)p[1]) << 8u) |
           (((uint32_t)p[2]) << 16u) |
           (((uint32_t)p[3]) << 24u);
}

/* Decode IEEE-754 little-endian single-precision float safely without strict-aliasing UB.
 * Returns 1 if finite and written to *out, 0 if NaN or +/-Inf. */
static int decode_f32_le_finite(const uint8_t *p, float *out)
{
    uint32_t bits;
    float f;

    bits = rd_u32_le(p);
    /* IEEE-754 exponent 0xFF => NaN or +/-Inf */
    if ((bits & 0x7F800000UL) == 0x7F800000UL) {
        return 0;
    }
    memcpy(&f, &bits, sizeof(f));
    *out = f;
    return 1;
}

static uint16_t clamp_rate_x10(float val, float max_val)
{
    float scaled;

    if (val <= 0.0f) {
        return 0u;
    }
    if (val > max_val) {
        val = max_val;
    }
    scaled = (val * 10.0f) + 0.5f;
    return (uint16_t)scaled;
}

static uint8_t clamp_pct(float val)
{
    if (val <= 0.0f) {
        return 0u;
    }
    if (val >= 100.0f) {
        return 100u;
    }
    return (uint8_t)(val + 0.5f);
}

static void note_ep_seen(zcl_efr32_state_t *st, uint8_t src_ep)
{
    if ((src_ep >= 1u) && (src_ep <= 6u)) {
        st->ep_seen_mask |= (uint8_t)(1u << (src_ep - 1u));
    }
}

void zcl_efr32_init(zcl_efr32_state_t *st)
{
    if (st == NULL) {
        return;
    }
    memset(st, 0, sizeof(*st));
    st->raw_branch_id = 2u; /* Default 'dev/air' wire profile */
    st->raw_awake_member = ZCL_EFR32_AWAKE_AWAY;
}

int zcl_efr32_on_report_attr(zcl_efr32_state_t *st,
                             uint16_t short_addr,
                             uint8_t src_ep,
                             uint16_t cluster_id,
                             uint16_t attr_id,
                             const uint8_t *raw_val,
                             size_t raw_len,
                             uint8_t lqi,
                             int8_t rssi_dbm,
                             uint32_t now_ms)
{
    float fval;
    uint16_t u16;

    if ((st == NULL) || (raw_val == NULL) || (raw_len == 0u)) {
        if (st != NULL) {
            st->decode_errors++;
        }
        return 0;
    }

    if ((src_ep == ZCL_EFR32_EP_OCCUPANCY_HR) &&
        (cluster_id == ZCL_EFR32_CLUSTER_OCCUPANCY) &&
        (attr_id == ZCL_EFR32_ATTR_OCCUPANCY)) {
        if (raw_len < 1u) {
            st->decode_errors++;
            return 0;
        }
        st->raw_occupied = (uint8_t)((raw_val[0] & 0x01u) != 0u ? 1u : 0u);
    } else if ((src_ep == ZCL_EFR32_EP_OCCUPANCY_HR) &&
               (cluster_id == ZCL_EFR32_CLUSTER_ANALOG_IN) &&
               (attr_id == ZCL_EFR32_ATTR_PRESENT_VALUE)) {
        if ((raw_len < 4u) || (decode_f32_le_finite(raw_val, &fval) == 0)) {
            st->decode_errors++;
            return 0;
        }
        st->raw_hr_bpm_x10 = clamp_rate_x10(fval, 240.0f);
    } else if ((src_ep == ZCL_EFR32_EP_RESPIRATION) &&
               (cluster_id == ZCL_EFR32_CLUSTER_ANALOG_IN) &&
               (attr_id == ZCL_EFR32_ATTR_PRESENT_VALUE)) {
        if ((raw_len < 4u) || (decode_f32_le_finite(raw_val, &fval) == 0)) {
            st->decode_errors++;
            return 0;
        }
        st->raw_rr_rpm_x10 = clamp_rate_x10(fval, 80.0f);
    } else if ((src_ep == ZCL_EFR32_EP_SIGNAL_QUALITY) &&
               (cluster_id == ZCL_EFR32_CLUSTER_ANALOG_IN) &&
               (attr_id == ZCL_EFR32_ATTR_PRESENT_VALUE)) {
        if ((raw_len < 4u) || (decode_f32_le_finite(raw_val, &fval) == 0)) {
            st->decode_errors++;
            return 0;
        }
        st->raw_signal_quality = clamp_pct(fval);
        if (st->raw_state_confidence == 0u) {
            st->raw_state_confidence = st->raw_signal_quality;
        }
    } else if ((src_ep == ZCL_EFR32_EP_SLEEP_STATE) &&
               (cluster_id == ZCL_EFR32_CLUSTER_MULTISTATE) &&
               (attr_id == ZCL_EFR32_ATTR_PRESENT_VALUE)) {
        if (raw_len < 2u) {
            st->decode_errors++;
            return 0;
        }
        u16 = rd_u16_le(raw_val);
        st->raw_vital_state = (u16 < (uint16_t)VITAL_STATE_COUNT)
            ? (uint8_t)u16 : (uint8_t)VITAL_STATE_UNKNOWN;
    } else if ((src_ep == ZCL_EFR32_EP_SAFETY_IAS) &&
               (cluster_id == ZCL_EFR32_CLUSTER_IAS_ZONE) &&
               (attr_id == ZCL_EFR32_ATTR_IAS_STATUS)) {
        if (raw_len < 2u) {
            st->decode_errors++;
            return 0;
        }
        st->raw_ias_status = rd_u16_le(raw_val);
    } else if ((src_ep == ZCL_EFR32_EP_AWAKE_STAGE) &&
               (cluster_id == ZCL_EFR32_CLUSTER_MULTISTATE) &&
               (attr_id == ZCL_EFR32_ATTR_PRESENT_VALUE)) {
        if (raw_len < 2u) {
            st->decode_errors++;
            return 0;
        }
        u16 = rd_u16_le(raw_val);
        st->raw_awake_member = (u16 <= (uint16_t)ZCL_EFR32_AWAKE_EXERCISE)
            ? (uint8_t)u16 : (uint8_t)ZCL_EFR32_AWAKE_NONE;
    } else {
        return 0;
    }

    st->short_addr = short_addr;
    st->lqi_last = lqi;
    st->rssi_last_dbm = rssi_dbm;
    st->last_update_ms = now_ms;
    st->has_data = 1u;
    st->link_stale = 0u;
    st->reports_ok++;
    note_ep_seen(st, src_ep);
    return 1;
}

int zcl_efr32_on_ias_zone_notif(zcl_efr32_state_t *st,
                                uint16_t short_addr,
                                uint8_t src_ep,
                                uint16_t zone_status,
                                uint8_t lqi,
                                int8_t rssi_dbm,
                                uint32_t now_ms)
{
    if ((st == NULL) || (src_ep != ZCL_EFR32_EP_SAFETY_IAS)) {
        return 0;
    }
    st->raw_ias_status = zone_status;
    st->short_addr = short_addr;
    st->lqi_last = lqi;
    st->rssi_last_dbm = rssi_dbm;
    st->last_update_ms = now_ms;
    st->has_data = 1u;
    st->link_stale = 0u;
    st->reports_ok++;
    st->ias_notif_count++;
    note_ep_seen(st, src_ep);
    return 1;
}

int zcl_efr32_on_sync_vitals(zcl_efr32_state_t *st,
                             const efr32_vitals_payload_t *v,
                             uint32_t now_ms)
{
    uint16_t ias;

    if ((st == NULL) || (v == NULL)) {
        return 0;
    }

    st->raw_occupied = (uint8_t)(((v->flags & EFR32_VITALS_FLAG_OCCUPIED) != 0u) ? 1u : 0u);
    st->raw_hr_bpm_x10 = ((v->flags & EFR32_VITALS_FLAG_HR_VALID) != 0u) ? v->hr_bpm_x10 : 0u;
    st->raw_rr_rpm_x10 = ((v->flags & EFR32_VITALS_FLAG_RR_VALID) != 0u) ? v->rr_rpm_x10 : 0u;
    st->raw_signal_quality = (v->signal_quality <= 100u) ? v->signal_quality : 100u;
    st->raw_vital_state = (v->vital_state < VITAL_STATE_COUNT)
        ? v->vital_state : (uint8_t)VITAL_STATE_UNKNOWN;
    st->raw_state_confidence = (v->state_confidence <= 100u) ? v->state_confidence : 100u;
    st->raw_ddisp_um_x10 = v->ddisp_um_x10;
    st->raw_branch_id = (v->branch_id == 1u) ? 1u : 2u;
    st->raw_fan_3d_vetoed = (uint8_t)(((v->flags & EFR32_VITALS_FLAG_FAN_3D_VETO) != 0u) ? 1u : 0u);

    ias = 0u;
    if ((v->flags & EFR32_VITALS_FLAG_FALL_ALERT) != 0u) {
        ias |= ZCL_EFR32_IAS_ALARM1_FALL;
    }
    if ((v->flags & EFR32_VITALS_FLAG_BED_EXIT) != 0u) {
        ias |= ZCL_EFR32_IAS_ALARM2_BED_EXIT;
    }
    st->raw_ias_status = ias;

    st->last_update_ms = now_ms;
    st->has_data = 1u;
    st->link_stale = 0u;
    return 1;
}

int zcl_efr32_on_exo_ext_telemetry(zcl_efr32_state_t *st,
                                   uint16_t short_addr,
                                   const zcl_exo_ext_telemetry_t *ext,
                                   uint8_t lqi,
                                   int8_t rssi_dbm,
                                   uint32_t now_ms)
{
    if ((st == NULL) || (ext == NULL)) {
        return 0;
    }
    st->raw_ext = *ext;
    st->has_ext = 1u;
    st->raw_state_confidence = (ext->state_confidence <= 100u) ? ext->state_confidence : 100u;
    st->raw_ddisp_um_x10 = ext->ddisp_um_x10;
    st->raw_branch_id = (ext->branch_id == 1u) ? 1u : 2u;
    st->short_addr = short_addr;
    st->lqi_last = lqi;
    st->rssi_last_dbm = rssi_dbm;
    st->last_update_ms = now_ms;
    st->has_data = 1u;
    st->link_stale = 0u;
    st->ext_telem_ok++;
    return 1;
}

uint8_t zcl_efr32_tick(zcl_efr32_state_t *st, uint32_t now_ms)
{
    uint32_t elapsed;

    if ((st == NULL) || (st->has_data == 0u)) {
        return 0u;
    }
    elapsed = now_ms - st->last_update_ms;
    if (elapsed >= ZCL_EFR32_STALE_TIMEOUT_MS) {
        if (st->link_stale == 0u) {
            st->link_stale = 1u;
            return 1u;
        }
    }
    return 0u;
}

void zcl_efr32_snapshot(const zcl_efr32_state_t *st, zcl_efr32_snapshot_t *out)
{
    uint8_t occ;
    uint8_t qual;
    uint8_t state;
    uint8_t conf;
    uint8_t awake;

    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->branch_id = 2u;
    out->awake_member = ZCL_EFR32_AWAKE_AWAY;
    out->target_x_cm = ZCL_EXO_COORD_INVALID;
    out->target_y_cm = ZCL_EXO_COORD_INVALID;

    if (st == NULL) {
        out->link_stale = 1u;
        return;
    }

    out->short_addr = st->short_addr;
    out->lqi = st->lqi_last;
    out->rssi_dbm = st->rssi_last_dbm;
    out->timestamp_ms = st->last_update_ms;
    out->branch_id = (st->raw_branch_id == 1u) ? 1u : 2u;
    out->fan_3d_vetoed = (uint8_t)((st->raw_fan_3d_vetoed != 0u) ||
                                   ((st->has_ext != 0u) &&
                                    ((st->raw_ext.flags & ZCL_EXO_FLAG_FAN_3D_VETOED) != 0u)) ? 1u : 0u);

    if ((st->has_data == 0u) || (st->link_stale != 0u)) {
        out->link_stale = 1u;
        out->radar_trouble = (uint8_t)((st->link_stale != 0u) ? 1u : 0u);
        return;
    }

    occ = (uint8_t)((st->raw_occupied != 0u) ? 1u : 0u);
    qual = (st->raw_signal_quality <= 100u) ? st->raw_signal_quality : 100u;

    /* Mandatory fail-closed safety rule (EFR32_Zigbee & EFR32_Flutter parity):
     * Unoccupied or signal_quality < 25% MUST coerce vital_state to UNKNOWN and confidence to 0. */
    if ((occ != 0u) && (qual >= ZCL_EFR32_MIN_QUALITY_PCT)) {
        state = (st->raw_vital_state < VITAL_STATE_COUNT)
            ? st->raw_vital_state : (uint8_t)VITAL_STATE_UNKNOWN;
        conf = (state == VITAL_STATE_UNKNOWN) ? 0u : st->raw_state_confidence;
        if (conf > 100u) {
            conf = 100u;
        }
    } else {
        state = VITAL_STATE_UNKNOWN;
        conf = 0u;
    }

    if (occ == 0u) {
        awake = ZCL_EFR32_AWAKE_AWAY;
    } else if (state == VITAL_STATE_AWAKE) {
        awake = (st->raw_awake_member <= ZCL_EFR32_AWAKE_EXERCISE)
            ? st->raw_awake_member : (uint8_t)ZCL_EFR32_AWAKE_NONE;
    } else {
        awake = ZCL_EFR32_AWAKE_NONE;
    }

    out->occupied = occ;
    out->hr_bpm_x10 = (occ != 0u) ? st->raw_hr_bpm_x10 : 0u;
    out->rr_rpm_x10 = (occ != 0u) ? st->raw_rr_rpm_x10 : 0u;
    out->signal_quality = qual;
    out->vital_state = state;
    out->state_confidence = conf;
    out->awake_member = awake;
    out->ddisp_um_x10 = (occ != 0u) ? st->raw_ddisp_um_x10 : 0;
    out->fall_alert = (uint8_t)(((occ != 0u) && ((st->raw_ias_status & ZCL_EFR32_IAS_ALARM1_FALL) != 0u)) ? 1u : 0u);
    out->bed_exit = (uint8_t)(((occ != 0u) && ((st->raw_ias_status & ZCL_EFR32_IAS_ALARM2_BED_EXIT) != 0u)) ? 1u : 0u);
    out->radar_trouble = (uint8_t)(((st->raw_ias_status & ZCL_EFR32_IAS_TROUBLE_RADAR) != 0u) ? 1u : 0u);
    out->link_stale = 0u;

    /* 2nd-gen EXO 0xFC00 extended telemetry with strict fail-closed occupancy & quality coercion */
    if (st->has_ext != 0u) {
        out->radar_sleeping = (uint8_t)(((st->raw_ext.flags & ZCL_EXO_FLAG_RADAR_SLEEPING) != 0u) ? 1u : 0u);
        out->radome_blocked = (uint8_t)(((st->raw_ext.flags & ZCL_EXO_FLAG_RADOME_BLOCKED) != 0u) ? 1u : 0u);
        if ((st->raw_ext.flags & ZCL_EXO_FLAG_PMV_VALID) != 0u) {
            out->has_pmv = 1u;
            out->hvac_pmv_band = st->raw_ext.hvac_pmv_band;
        }
        if (occ != 0u) {
            uint8_t ci;
            uint8_t ccnt;

            out->posture = (st->raw_ext.posture <= ZCL_EXO_POSTURE_MAX)
                ? st->raw_ext.posture : (uint8_t)ZCL_EXO_POSTURE_UNKNOWN;
            if (((st->raw_ext.flags & ZCL_EXO_FLAG_TARGET_XY_VALID) != 0u) &&
                (st->raw_ext.target_x_cm != ZCL_EXO_COORD_INVALID) &&
                (st->raw_ext.target_y_cm != ZCL_EXO_COORD_INVALID)) {
                out->has_target_xy = 1u;
                out->target_x_cm = st->raw_ext.target_x_cm;
                out->target_y_cm = st->raw_ext.target_y_cm;
                out->active_zone_type = (st->raw_ext.active_zone_type <= 8u)
                    ? st->raw_ext.active_zone_type : 0u;
            }
            if (qual >= ZCL_EFR32_MIN_QUALITY_PCT) {
                out->hrv_rmssd_ms_x10 = st->raw_ext.hrv_rmssd_ms_x10;
                out->hrv_sdnn_ms_x10 = st->raw_ext.hrv_sdnn_ms_x10;
                out->resp_pause_flag = (uint8_t)(((st->raw_ext.flags & ZCL_EXO_FLAG_RESP_PAUSE) != 0u) ? 1u : 0u);
            }
            out->co_sleep_guarded = (uint8_t)(((st->raw_ext.flags & ZCL_EXO_FLAG_CO_SLEEP_GUARDED) != 0u) ? 1u : 0u);
            out->co_sleep_separated = (uint8_t)(((st->raw_ext.flags & ZCL_EXO_FLAG_CO_SLEEP_SEPARATED) != 0u) ? 1u : 0u);
            ccnt = (st->raw_ext.co_sleep_count <= ZCL_EXO_MAX_CO_SLEEPERS)
                ? st->raw_ext.co_sleep_count : (uint8_t)ZCL_EXO_MAX_CO_SLEEPERS;
            out->co_sleep_count = ccnt;
            for (ci = 0u; ci < ccnt; ci++) {
                out->co_sleepers[ci] = st->raw_ext.co_sleepers[ci];
            }
        }
    }
}

int zcl_efr32_pack_sync_frame(const zcl_efr32_snapshot_t *snap,
                              uint8_t seq,
                              uint8_t out[EFR32_SYNC_FRAME_BYTES])
{
    efr32_vitals_payload_t v;
    uint8_t flags;

    if ((snap == NULL) || (out == NULL)) {
        return -1;
    }

    memset(&v, 0, sizeof(v));
    flags = 0u;
    if (snap->occupied != 0u) {
        flags |= EFR32_VITALS_FLAG_OCCUPIED;
        if (snap->hr_bpm_x10 > 0u) {
            flags |= EFR32_VITALS_FLAG_HR_VALID;
        }
        if (snap->rr_rpm_x10 > 0u) {
            flags |= EFR32_VITALS_FLAG_RR_VALID;
        }
        if (snap->fall_alert != 0u) {
            flags |= EFR32_VITALS_FLAG_FALL_ALERT;
        }
        if (snap->bed_exit != 0u) {
            flags |= EFR32_VITALS_FLAG_BED_EXIT;
        }
    }
    if (snap->fan_3d_vetoed != 0u) {
        flags |= EFR32_VITALS_FLAG_FAN_3D_VETO;
    }

    v.hr_bpm_x10 = snap->hr_bpm_x10;
    v.rr_rpm_x10 = snap->rr_rpm_x10;
    v.signal_quality = snap->signal_quality;
    v.flags = flags;
    v.vital_state = snap->vital_state;
    v.state_confidence = snap->state_confidence;
    v.ddisp_um_x10 = snap->ddisp_um_x10;
    v.snr_db_x10 = (int16_t)(((int16_t)snap->rssi_dbm) * 10);
    v.range_bin = 0u;
    v.target_range_cm = 0u;
    v.branch_id = (snap->branch_id == 1u) ? 1u : 2u;
    v.modality_mask = MODALITY_BIT_RADAR_PHASE;
    v.timestamp_ms = snap->timestamp_ms;

    return efr32_sync_pack_vitals(out, seq, &v);
}

const char *zcl_efr32_vital_state_name(uint8_t vital_state)
{
    switch (vital_state) {
    case VITAL_STATE_AWAKE:    return "AWAKE";
    case VITAL_STATE_RESTLESS: return "RESTLESS";
    case VITAL_STATE_LIGHT:    return "LIGHT";
    case VITAL_STATE_DEEP:     return "DEEP";
    case VITAL_STATE_REM:      return "REM";
    default:                   return "UNKNOWN";
    }
}

const char *zcl_efr32_awake_member_name(uint8_t awake_member)
{
    switch (awake_member) {
    case ZCL_EFR32_AWAKE_AWAY:     return "Away";
    case ZCL_EFR32_AWAKE_RESTING:  return "Resting";
    case ZCL_EFR32_AWAKE_QUIET:    return "Quiet";
    case ZCL_EFR32_AWAKE_ACTIVE:   return "Active";
    case ZCL_EFR32_AWAKE_EXERCISE: return "Exercise";
    default:                       return "None";
    }
}
