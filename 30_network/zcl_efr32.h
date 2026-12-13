/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 30_network
 * File         : 30_network/zcl_efr32.h
 * Version      : 1.0
 *
 * Brief description:
 * Canonical Zigbee 3.0 ZCL EP1..EP6 + IAS Zone (0x0500) network state aggregator and fail-closed
 * safety guard matching EFR32_Zigbee (dev/B520) app.c / tier2_fusion.h and EFR32_Flutter.
 *
 * Strict C89, zero heap, zero ESP-IDF header dependencies.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#ifndef EXO_ZCL_EFR32_H
#define EXO_ZCL_EFR32_H

#include <stddef.h>
#include <stdint.h>

#include "00_common/sync_proto.h"
#include "00_common/zcl_exo_mfg.h"

#ifdef __cplusplus
extern "C" {
#endif

/* EFR32_Zigbee ZCL Endpoints (exact parity with EFR32_Zigbee/app.c lines 69-82) */
#define ZCL_EFR32_EP_OCCUPANCY_HR      1u
#define ZCL_EFR32_EP_RESPIRATION       2u
#define ZCL_EFR32_EP_SIGNAL_QUALITY    3u
#define ZCL_EFR32_EP_SLEEP_STATE       4u
#define ZCL_EFR32_EP_SAFETY_IAS        5u
#define ZCL_EFR32_EP_AWAKE_STAGE       6u
#define ZCL_EFR32_EP_ALL_MASK          0x3Fu

/* Standard ZCL Cluster & Attribute IDs */
#define ZCL_EFR32_CLUSTER_BASIC        0x0000u
#define ZCL_EFR32_CLUSTER_IDENTIFY     0x0003u
#define ZCL_EFR32_CLUSTER_ANALOG_IN    0x000Cu
#define ZCL_EFR32_CLUSTER_MULTISTATE   0x0012u
#define ZCL_EFR32_CLUSTER_OCCUPANCY    0x0406u
#define ZCL_EFR32_CLUSTER_IAS_ZONE     0x0500u

#define ZCL_EFR32_ATTR_OCCUPANCY       0x0000u
#define ZCL_EFR32_ATTR_IAS_STATUS      0x0002u
#define ZCL_EFR32_ATTR_PRESENT_VALUE   0x0055u

/* ZCL IAS Zone (0x0500) ZoneStatus bits (exact parity with EFR32_Zigbee/tier2_fusion.h) */
#define ZCL_EFR32_IAS_ALARM1_FALL      0x0001u
#define ZCL_EFR32_IAS_ALARM2_BED_EXIT  0x0002u
#define ZCL_EFR32_IAS_TROUBLE_RADAR    0x0040u

/* Awake sub-state members (matches EFR32_Flutter AwakeMember enum 0..5) */
#define ZCL_EFR32_AWAKE_NONE           0u
#define ZCL_EFR32_AWAKE_AWAY           1u
#define ZCL_EFR32_AWAKE_RESTING        2u
#define ZCL_EFR32_AWAKE_QUIET          3u
#define ZCL_EFR32_AWAKE_ACTIVE         4u
#define ZCL_EFR32_AWAKE_EXERCISE       5u

/* Fail-closed safety thresholds (matches EFR32_Zigbee & EFR32_Flutter) */
#define ZCL_EFR32_MIN_QUALITY_PCT      25u
#define ZCL_EFR32_STALE_TIMEOUT_MS     65000UL

/* Safe snapshot emitted after fail-closed safety coercion */
typedef struct {
    uint8_t  occupied;
    uint16_t hr_bpm_x10;
    uint16_t rr_rpm_x10;
    uint8_t  signal_quality;
    uint8_t  vital_state;
    uint8_t  state_confidence;
    uint8_t  awake_member;
    int16_t  ddisp_um_x10;
    uint8_t  branch_id;
    uint8_t  fall_alert;
    uint8_t  bed_exit;
    uint8_t  radar_trouble;
    uint8_t  fan_3d_vetoed;
    uint8_t  link_stale;
    uint8_t  lqi;
    int8_t   rssi_dbm;
    uint16_t short_addr;
    uint32_t timestamp_ms;

    /* 2nd-gen extended telemetry from EXO Vendor Cluster 0xFC00 (mfg 0x1049) */
    uint8_t  posture;            /* ZCL_EXO_POSTURE_* (0..4) */
    uint8_t  active_zone_type;   /* 0=none, 1..8 room zone type */
    uint8_t  has_target_xy;      /* 1 when target_x_cm/target_y_cm valid */
    int16_t  target_x_cm;        /* ZCL_EXO_COORD_INVALID when unknown */
    int16_t  target_y_cm;        /* ZCL_EXO_COORD_INVALID when unknown */
    uint16_t hrv_rmssd_ms_x10;   /* 0.1 ms (0 = unavailable) */
    uint16_t hrv_sdnn_ms_x10;    /* 0.1 ms (0 = unavailable) */
    uint8_t  resp_pause_flag;
    uint8_t  has_pmv;
    int8_t   hvac_pmv_band;      /* -3..+3 when has_pmv != 0 */
    uint8_t  co_sleep_guarded;
    uint8_t  co_sleep_separated;
    uint8_t  co_sleep_count;     /* 0..4 */
    uint8_t  radar_sleeping;
    uint8_t  radome_blocked;
    zcl_exo_cosleeper_t co_sleepers[ZCL_EXO_MAX_CO_SLEEPERS];
} zcl_efr32_snapshot_t;

typedef struct {
    /* Raw last-received fields (before safety coercion) */
    uint8_t  raw_occupied;
    uint16_t raw_hr_bpm_x10;
    uint16_t raw_rr_rpm_x10;
    uint8_t  raw_signal_quality;
    uint8_t  raw_vital_state;
    uint8_t  raw_state_confidence;
    uint8_t  raw_awake_member;
    int16_t  raw_ddisp_um_x10;
    uint8_t  raw_branch_id;
    uint8_t  raw_fan_3d_vetoed;
    uint16_t raw_ias_status;

    /* Network & diagnostic metadata */
    uint16_t short_addr;
    uint8_t  ep_seen_mask;
    uint8_t  has_data;
    uint8_t  link_stale;
    uint8_t  lqi_last;
    int8_t   rssi_last_dbm;
    uint8_t  pad0;
    uint32_t last_update_ms;
    uint32_t reports_ok;
    uint32_t decode_errors;
    uint32_t ias_notif_count;
    uint32_t ext_telem_ok;
    uint8_t  has_ext;
    uint8_t  pad1[3];
    zcl_exo_ext_telemetry_t raw_ext;
} zcl_efr32_state_t;

void zcl_efr32_init(zcl_efr32_state_t *st);

/* Ingest one ZCL Report Attribute value (little-endian raw payload bytes).
 * Returns 1 if recognized and applied, 0 if ignored/invalid (increments decode_errors on bad len). */
int zcl_efr32_on_report_attr(zcl_efr32_state_t *st,
                             uint16_t short_addr,
                             uint8_t src_ep,
                             uint16_t cluster_id,
                             uint16_t attr_id,
                             const uint8_t *raw_val,
                             size_t raw_len,
                             uint8_t lqi,
                             int8_t rssi_dbm,
                             uint32_t now_ms);

/* Ingest one ZCL IAS Zone StatusChangeNotification (EP5, cluster 0x0500). Returns 1 on success. */
int zcl_efr32_on_ias_zone_notif(zcl_efr32_state_t *st,
                                uint16_t short_addr,
                                uint8_t src_ep,
                                uint16_t zone_status,
                                uint8_t lqi,
                                int8_t rssi_dbm,
                                uint32_t now_ms);

/* Ingest one wired/BLE efr32_vitals_payload_t (sync_proto v2 MSG_VITALS). Returns 1 on success. */
int zcl_efr32_on_sync_vitals(zcl_efr32_state_t *st,
                             const efr32_vitals_payload_t *v,
                             uint32_t now_ms);

/* Ingest one EXO Vendor Cluster 0xFC00 EXT_TELEMETRY (0x01) payload. Returns 1 on success. */
int zcl_efr32_on_exo_ext_telemetry(zcl_efr32_state_t *st,
                                   uint16_t short_addr,
                                   const zcl_exo_ext_telemetry_t *ext,
                                   uint8_t lqi,
                                   int8_t rssi_dbm,
                                   uint32_t now_ms);

/* Enforce 65 s fail-closed link expiry. Returns 1 if link transitioned to stale. */
uint8_t zcl_efr32_tick(zcl_efr32_state_t *st, uint32_t now_ms);

/* Produce a fail-closed, safety-coerced snapshot matching EFR32_Flutter rules. */
void zcl_efr32_snapshot(const zcl_efr32_state_t *st, zcl_efr32_snapshot_t *out);

/* Pack a safety-coerced snapshot into an exact 32-byte sync_proto v2 MSG_VITALS frame. */
int zcl_efr32_pack_sync_frame(const zcl_efr32_snapshot_t *snap,
                              uint8_t seq,
                              uint8_t out[EFR32_SYNC_FRAME_BYTES]);

/* Human-readable enum strings matching EFR32_Flutter VitalState & AwakeMember. */
const char *zcl_efr32_vital_state_name(uint8_t vital_state);
const char *zcl_efr32_awake_member_name(uint8_t awake_member);

#ifdef __cplusplus
}
#endif

#endif /* EXO_ZCL_EFR32_H */
