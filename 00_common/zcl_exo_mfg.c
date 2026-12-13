/*==================================================================================================
 * Project      : EXO-ELEC Shared Zigbee 3.0 Vendor Cluster Codec (EFR32_Zigbee <-> ESP32_Router)
 * Layer        : 00_common
 * File         : 00_common/zcl_exo_mfg.c
 * Version      : 1.0.0
 *
 * Brief description:
 * Strict-C89 deterministic little-endian pack/unpack routines for ZCL Cluster 0xFC00 (mfg 0x1049).
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#include "00_common/zcl_exo_mfg.h"

#include <string.h>

static void wr_u16_le(uint8_t *dst, uint16_t v)
{
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8u) & 0xFFu);
}

static uint16_t rd_u16_le(const uint8_t *src)
{
    return (uint16_t)((uint16_t)src[0] | ((uint16_t)src[1] << 8u));
}

static void wr_u32_le(uint8_t *dst, uint32_t v)
{
    dst[0] = (uint8_t)(v & 0xFFUL);
    dst[1] = (uint8_t)((v >> 8u) & 0xFFUL);
    dst[2] = (uint8_t)((v >> 16u) & 0xFFUL);
    dst[3] = (uint8_t)((v >> 24u) & 0xFFUL);
}

static uint32_t rd_u32_le(const uint8_t *src)
{
    return (uint32_t)src[0]
         | ((uint32_t)src[1] << 8u)
         | ((uint32_t)src[2] << 16u)
         | ((uint32_t)src[3] << 24u);
}

uint16_t zcl_exo_crc16(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFFu;
    size_t i = 0u;

    if (data == NULL) {
        return 0u;
    }
    for (i = 0u; i < len; i++) {
        uint8_t bit = 0u;

        crc ^= (uint16_t)((uint16_t)data[i] << 8u);
        for (bit = 0u; bit < 8u; bit++) {
            if ((crc & 0x8000u) != 0u) {
                crc = (uint16_t)((crc << 1u) ^ 0x1021u);
            } else {
                crc = (uint16_t)(crc << 1u);
            }
        }
    }
    return crc;
}

int zcl_exo_pack_ext_telemetry(const zcl_exo_ext_telemetry_t *in,
                               uint8_t out[ZCL_EXO_EXT_TELEM_BYTES])
{
    uint8_t i = 0u;
    uint8_t conf = 0u;
    uint8_t posture = 0u;
    uint8_t zone = 0u;
    int8_t pmv = 0;
    uint8_t co_cnt = 0u;
    uint16_t crc = 0u;

    if ((in == NULL) || (out == NULL)) {
        return -1;
    }
    (void)memset(out, 0, ZCL_EXO_EXT_TELEM_BYTES);

    posture = (in->posture <= ZCL_EXO_POSTURE_MAX) ? in->posture : ZCL_EXO_POSTURE_UNKNOWN;
    zone = (in->active_zone_type <= 8u) ? in->active_zone_type : 0u;
    conf = (in->state_confidence <= 100u) ? in->state_confidence : 100u;
    pmv = in->hvac_pmv_band;
    if (pmv < -3) {
        pmv = -3;
    } else if (pmv > 3) {
        pmv = 3;
    }
    co_cnt = (in->co_sleep_count <= ZCL_EXO_MAX_CO_SLEEPERS) ? in->co_sleep_count : ZCL_EXO_MAX_CO_SLEEPERS;

    out[0] = (uint8_t)ZCL_EXO_MFG_VERSION;
    out[1] = in->flags;
    out[2] = posture;
    out[3] = zone;
    out[4] = conf;
    out[5] = (uint8_t)pmv;
    wr_u16_le(&out[6], (uint16_t)in->target_x_cm);
    wr_u16_le(&out[8], (uint16_t)in->target_y_cm);
    wr_u16_le(&out[10], in->hrv_rmssd_ms_x10);
    wr_u16_le(&out[12], in->hrv_sdnn_ms_x10);
    wr_u16_le(&out[14], (uint16_t)in->ddisp_um_x10);
    out[16] = co_cnt;
    out[17] = (in->branch_id == 1u) ? 1u : 2u;

    for (i = 0u; i < co_cnt; i++) {
        const zcl_exo_cosleeper_t *cs = &in->co_sleepers[i];
        uint8_t st = (cs->vital_state <= 5u) ? cs->vital_state : 0u;
        uint8_t ps = (cs->posture <= ZCL_EXO_POSTURE_MAX) ? cs->posture : 0u;
        uint8_t packed = (uint8_t)(((cs->occupied != 0u) ? 0x01u : 0x00u) |
                                   ((st & 0x07u) << 1u) |
                                   ((ps & 0x07u) << 4u) |
                                   ((cs->spatially_separated != 0u) ? 0x80u : 0x00u));
        out[18u + (i * 3u)] = cs->hr_bpm;
        out[19u + (i * 3u)] = cs->rr_rpm;
        out[20u + (i * 3u)] = packed;
    }

    crc = zcl_exo_crc16(out, 30u);
    wr_u16_le(&out[30], crc);
    return 0;
}

int zcl_exo_unpack_ext_telemetry(const uint8_t *buf,
                                 size_t len,
                                 zcl_exo_ext_telemetry_t *out)
{
    uint16_t rx_crc = 0u;
    uint16_t calc_crc = 0u;
    int8_t pmv = 0;
    uint8_t i = 0u;

    if ((buf == NULL) || (out == NULL) || (len != ZCL_EXO_EXT_TELEM_BYTES)) {
        return -1;
    }
    if (buf[0] != (uint8_t)ZCL_EXO_MFG_VERSION) {
        return -2;
    }
    rx_crc = rd_u16_le(&buf[30]);
    calc_crc = zcl_exo_crc16(buf, 30u);
    if (rx_crc != calc_crc) {
        return -3;
    }
    if ((buf[2] > ZCL_EXO_POSTURE_MAX) || (buf[3] > 8u) ||
        (buf[4] > 100u) || (buf[16] > ZCL_EXO_MAX_CO_SLEEPERS)) {
        return -4;
    }
    pmv = (int8_t)buf[5];
    if ((pmv < -3) || (pmv > 3)) {
        return -5;
    }

    (void)memset(out, 0, sizeof(*out));
    out->flags = buf[1];
    out->posture = buf[2];
    out->active_zone_type = buf[3];
    out->state_confidence = buf[4];
    out->hvac_pmv_band = pmv;
    out->target_x_cm = (int16_t)rd_u16_le(&buf[6]);
    out->target_y_cm = (int16_t)rd_u16_le(&buf[8]);
    out->hrv_rmssd_ms_x10 = rd_u16_le(&buf[10]);
    out->hrv_sdnn_ms_x10 = rd_u16_le(&buf[12]);
    out->ddisp_um_x10 = (int16_t)rd_u16_le(&buf[14]);
    out->co_sleep_count = buf[16];
    out->branch_id = (buf[17] == 1u) ? 1u : 2u;

    for (i = 0u; i < out->co_sleep_count; i++) {
        uint8_t hr = buf[18u + (i * 3u)];
        uint8_t rr = buf[19u + (i * 3u)];
        uint8_t pk = buf[20u + (i * 3u)];
        uint8_t st = (uint8_t)((pk >> 1u) & 0x07u);
        uint8_t ps = (uint8_t)((pk >> 4u) & 0x07u);

        if ((st > 5u) || (ps > ZCL_EXO_POSTURE_MAX)) {
            return -6;
        }
        out->co_sleepers[i].occupied = (uint8_t)(pk & 0x01u);
        out->co_sleepers[i].hr_bpm = hr;
        out->co_sleepers[i].rr_rpm = rr;
        out->co_sleepers[i].vital_state = st;
        out->co_sleepers[i].posture = ps;
        out->co_sleepers[i].spatially_separated = (uint8_t)((pk >> 7u) & 0x01u);
    }
    return 0;
}

int zcl_exo_pack_ir_tx(const zcl_exo_ir_tx_t *in, uint8_t out[ZCL_EXO_IR_TX_BYTES])
{
    if ((in == NULL) || (out == NULL)) {
        return -1;
    }
    out[0] = in->seq;
    out[1] = in->protocol;
    out[2] = in->power;
    out[3] = in->temp_c;
    out[4] = in->mode;
    out[5] = in->fan;
    wr_u32_le(&out[6], in->code);
    return 0;
}

int zcl_exo_unpack_ir_tx(const uint8_t *buf, size_t len, zcl_exo_ir_tx_t *out)
{
    if ((buf == NULL) || (out == NULL) || (len != ZCL_EXO_IR_TX_BYTES)) {
        return -1;
    }
    out->seq = buf[0];
    out->protocol = buf[1];
    out->power = buf[2];
    out->temp_c = buf[3];
    out->mode = buf[4];
    out->fan = buf[5];
    out->code = rd_u32_le(&buf[6]);
    return 0;
}

int zcl_exo_pack_ir_ack(const zcl_exo_ir_ack_t *in, uint8_t out[ZCL_EXO_IR_ACK_BYTES])
{
    if ((in == NULL) || (out == NULL)) {
        return -1;
    }
    out[0] = in->seq;
    out[1] = in->status;
    out[2] = in->protocol;
    out[3] = 0u;
    return 0;
}

int zcl_exo_unpack_ir_ack(const uint8_t *buf, size_t len, zcl_exo_ir_ack_t *out)
{
    if ((buf == NULL) || (out == NULL) || (len != ZCL_EXO_IR_ACK_BYTES)) {
        return -1;
    }
    out->seq = buf[0];
    out->status = buf[1];
    out->protocol = buf[2];
    out->reserved = buf[3];
    return 0;
}

size_t zcl_exo_pack_zone_cli(const char *ascii_line, uint8_t *out, size_t out_cap)
{
    size_t len = 0u;
    size_t i = 0u;

    if ((ascii_line == NULL) || (out == NULL) || (out_cap == 0u)) {
        return 0u;
    }
    len = strlen(ascii_line);
    while ((len > 0u) && ((ascii_line[len - 1u] == '\r') || (ascii_line[len - 1u] == '\n'))) {
        len--;
    }
    if ((len == 0u) || (len > ZCL_EXO_ZONE_CLI_MAX_BYTES) || (len > out_cap)) {
        return 0u;
    }
    for (i = 0u; i < len; i++) {
        uint8_t ch = (uint8_t)ascii_line[i];
        if ((ch < 0x20u) || (ch > 0x7Eu)) {
            return 0u;
        }
        out[i] = ch;
    }
    return len;
}

const char *zcl_exo_posture_name(uint8_t posture)
{
    switch (posture) {
    case ZCL_EXO_POSTURE_LYING:    return "Lying";
    case ZCL_EXO_POSTURE_SITTING:  return "Sitting";
    case ZCL_EXO_POSTURE_STANDING: return "Standing";
    case ZCL_EXO_POSTURE_FALLEN:   return "Fallen";
    default:                       return "Unknown";
    }
}
