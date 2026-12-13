/*==================================================================================================
 * Project      : EXO-ELEC Shared Zigbee 3.0 Vendor Cluster Codec (EFR32_Zigbee <-> ESP32_Router)
 * Layer        : 00_common
 * File         : 00_common/zcl_exo_mfg.h
 * Version      : 1.0.0
 *
 * Brief description:
 * Byte-identical strict-C89 binary codec for EXO Manufacturer-Specific ZCL Cluster 0xFC00
 * (Manufacturer Code 0x1049, Endpoint 1), carrying all 2nd-gen IWR6843AOP + EFR32MG26 features
 * that standard Zigbee HA EP1..EP6 clusters cannot express, while fitting cleanly inside a single
 * unfragmented Zigbee APS frame (<= 64 B):
 *   - 0x01 EXT_TELEMETRY (32 B, EFR32 -> Gateway): 4D posture, 2D (tx, ty, active_zone_type),
 *     state_confidence, HRV (RMSSD/SDNN), resp_pause, HVAC PMV band, fan_3d_veto, radar_sleeping,
 *     radome_blocked, and 4 compact co-sleeper slots (HR/RR/state/posture/separated) + CRC-16.
 *   - 0x02 ZONE_CLI_REPLY (<= 60 B, EFR32 -> Gateway): zone_cli reply lines (FZONE/ZONES/ZONE).
 *   - 0x03 IR_ACK (4 B, EFR32 -> Gateway): IR blaster TX acknowledgement.
 *   - 0x10 ZONE_CLI_REQ (<= 60 B, Gateway -> EFR32): FLASH ZONE * commands from EFR32_Flutter.
 *   - 0x11 PARAMS_CHUNK (<= 24 B, Gateway -> EFR32): 128 B vital_params_store_t OTA chunks.
 *   - 0x12 IR_TX (10 B, Gateway -> EFR32): AC/appliance IR TX command for EFR32 PD02 IR_TX.
 *
 * Strict C89, zero heap, SDK-free. Must stay byte-identical between EFR32_Zigbee and ESP32_Router.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#ifndef EXO_ZCL_EXO_MFG_H
#define EXO_ZCL_EXO_MFG_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZCL_EXO_MFG_CLUSTER_ID          0xFC00u
#define ZCL_EXO_MFG_CODE                0x1049u
#define ZCL_EXO_MFG_ENDPOINT            1u
#define ZCL_EXO_MFG_VERSION             1u

/* Server -> Client (EFR32 -> ESP32_Router) command IDs (never renumbered) */
#define ZCL_EXO_CMD_EXT_TELEMETRY       0x01u
#define ZCL_EXO_CMD_ZONE_CLI_REPLY      0x02u
#define ZCL_EXO_CMD_IR_ACK              0x03u

/* Client -> Server (ESP32_Router -> EFR32) command IDs (never renumbered) */
#define ZCL_EXO_CMD_ZONE_CLI_REQ        0x10u
#define ZCL_EXO_CMD_PARAMS_CHUNK        0x11u
#define ZCL_EXO_CMD_IR_TX               0x12u

/* Wire sizes (all <= 60 B to stay unfragmented inside Zigbee 3.0 APS payload) */
#define ZCL_EXO_EXT_TELEM_BYTES         32u
#define ZCL_EXO_IR_TX_BYTES             10u
#define ZCL_EXO_IR_ACK_BYTES            4u
#define ZCL_EXO_ZONE_CLI_MAX_BYTES      60u
#define ZCL_EXO_MAX_CO_SLEEPERS         4u

/* Explicit invalid sentinel for 2D room coordinates (never fake zero) */
#define ZCL_EXO_COORD_INVALID           ((int16_t)-32768)

/* zcl_exo_ext_telemetry_t.flags bitmask */
#define ZCL_EXO_FLAG_CO_SLEEP_GUARDED   0x01u
#define ZCL_EXO_FLAG_CO_SLEEP_SEPARATED 0x02u
#define ZCL_EXO_FLAG_FAN_3D_VETOED      0x04u
#define ZCL_EXO_FLAG_RESP_PAUSE         0x08u
#define ZCL_EXO_FLAG_RADAR_SLEEPING     0x10u
#define ZCL_EXO_FLAG_RADOME_BLOCKED     0x20u
#define ZCL_EXO_FLAG_TARGET_XY_VALID    0x40u
#define ZCL_EXO_FLAG_PMV_VALID          0x80u

/* 4D SpatialPosture enum (matches EFR32_Zigbee spatial_4d.h & EFR32_Flutter SpatialPosture) */
#define ZCL_EXO_POSTURE_UNKNOWN         0u
#define ZCL_EXO_POSTURE_LYING           1u
#define ZCL_EXO_POSTURE_SITTING         2u
#define ZCL_EXO_POSTURE_STANDING        3u
#define ZCL_EXO_POSTURE_FALLEN          4u
#define ZCL_EXO_POSTURE_MAX             4u

typedef struct {
    uint8_t occupied;
    uint8_t hr_bpm;              /* integer BPM (0..250) */
    uint8_t rr_rpm;              /* integer RPM (0..80) */
    uint8_t vital_state;         /* 0..5 */
    uint8_t posture;             /* 0..4 */
    uint8_t spatially_separated; /* 0 or 1 */
} zcl_exo_cosleeper_t;

typedef struct {
    uint8_t  flags;
    uint8_t  posture;            /* ZCL_EXO_POSTURE_* (0..4) */
    uint8_t  active_zone_type;   /* 0=none, 1..8 room zone type */
    uint8_t  state_confidence;   /* 0..100 */
    int8_t   hvac_pmv_band;      /* -3..+3 when PMV_VALID set */
    int16_t  target_x_cm;        /* ZCL_EXO_COORD_INVALID if unknown */
    int16_t  target_y_cm;        /* ZCL_EXO_COORD_INVALID if unknown */
    uint16_t hrv_rmssd_ms_x10;   /* 0.1 ms, 0 if unavailable */
    uint16_t hrv_sdnn_ms_x10;    /* 0.1 ms, 0 if unavailable */
    int16_t  ddisp_um_x10;       /* 0.1 um chest displacement */
    uint8_t  co_sleep_count;     /* 0..4 */
    uint8_t  branch_id;          /* 1=dev/car, 2=dev/air */
    zcl_exo_cosleeper_t co_sleepers[ZCL_EXO_MAX_CO_SLEEPERS];
} zcl_exo_ext_telemetry_t;

typedef struct {
    uint8_t  seq;
    uint8_t  protocol; /* 0=NEC, 1=Panasonic, 2=Daikin, 3=Mitsubishi, 4=LG, 5=Samsung, 6=Raw */
    uint8_t  power;    /* 0=off, 1=on, 2=toggle */
    uint8_t  temp_c;   /* 16..30 (0 = unchanged) */
    uint8_t  mode;     /* 0=auto, 1=cool, 2=dry, 3=fan, 4=heat */
    uint8_t  fan;      /* 0=auto, 1=low, 2=med, 3=high, 4=quiet */
    uint32_t code;     /* protocol-specific 32-bit IR key code */
} zcl_exo_ir_tx_t;

typedef struct {
    uint8_t seq;
    uint8_t status;   /* 0=OK, 1=BUSY, 2=UNSUPPORTED, 3=HW_ERR */
    uint8_t protocol;
    uint8_t reserved;
} zcl_exo_ir_ack_t;

/* CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF -- matches sync_proto.c). */
uint16_t zcl_exo_crc16(const uint8_t *data, size_t len);

/* Pack/unpack 32-byte EXT_TELEMETRY (0x01). Return 0 on success, < 0 on invalid input/CRC. */
int zcl_exo_pack_ext_telemetry(const zcl_exo_ext_telemetry_t *in,
                               uint8_t out[ZCL_EXO_EXT_TELEM_BYTES]);

int zcl_exo_unpack_ext_telemetry(const uint8_t *buf,
                                 size_t len,
                                 zcl_exo_ext_telemetry_t *out);

/* Pack/unpack 10-byte IR_TX (0x12) and 4-byte IR_ACK (0x03). Return 0 on success, < 0 on error. */
int zcl_exo_pack_ir_tx(const zcl_exo_ir_tx_t *in, uint8_t out[ZCL_EXO_IR_TX_BYTES]);
int zcl_exo_unpack_ir_tx(const uint8_t *buf, size_t len, zcl_exo_ir_tx_t *out);

int zcl_exo_pack_ir_ack(const zcl_exo_ir_ack_t *in, uint8_t out[ZCL_EXO_IR_ACK_BYTES]);
int zcl_exo_unpack_ir_ack(const uint8_t *buf, size_t len, zcl_exo_ir_ack_t *out);

/* Validate/pack printable ASCII zone_cli payload (<= 60 B, strips trailing CR/LF).
 * Returns byte length (> 0) on success, 0 on empty/non-printable/overflow. */
size_t zcl_exo_pack_zone_cli(const char *ascii_line, uint8_t *out, size_t out_cap);

/* Human-readable posture name matching EFR32_Flutter SpatialPosture. */
const char *zcl_exo_posture_name(uint8_t posture);

#ifdef __cplusplus
}
#endif

#endif /* EXO_ZCL_EXO_MFG_H */
