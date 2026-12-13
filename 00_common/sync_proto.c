/*==================================================================================================
 * Project      : EFR32_Zigbee & EFR32_HOST (shared canonical wire codec)
 * Layer        : 00_common
 * File         : 00_common/sync_proto.c
 * Version      : 2.0
 *
 * Brief description:
 * Strict C89 zero-heap implementation of the 32-byte SPI/UART sync codec.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#include "00_common/sync_proto.h"

#include <string.h>

static void put_u16_le(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void put_u32_le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint16_t get_u16_le(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t get_u32_le(const uint8_t *p)
{
    return ((uint32_t)p[0]) |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

uint16_t efr32_sync_crc16(const uint8_t *data, size_t len)
{
    uint16_t crc;
    size_t i;
    int bit;

    crc = 0xFFFFu;
    if (data == NULL) {
        return crc;
    }
    for (i = 0u; i < len; ++i) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (bit = 0; bit < 8; ++bit) {
            if ((crc & 0x8000u) != 0u) {
                crc = (uint16_t)((crc << 1) ^ 0x1021u);
            } else {
                crc = (uint16_t)(crc << 1);
            }
        }
    }
    return crc;
}

int efr32_sync_encode_raw(uint8_t out[EFR32_SYNC_FRAME_BYTES],
                          uint8_t msg_type,
                          uint8_t seq,
                          const uint8_t *payload,
                          uint8_t payload_len)
{
    uint16_t crc;

    if ((out == NULL) || (payload_len > EFR32_SYNC_MAX_PAYLOAD)) {
        return -1;
    }
    if ((payload_len > 0u) && (payload == NULL)) {
        return -1;
    }

    memset(out, 0, EFR32_SYNC_FRAME_BYTES);
    out[0] = EFR32_SYNC_MAGIC0;
    out[1] = EFR32_SYNC_MAGIC1;
    out[2] = EFR32_SYNC_PROTO_VER;
    out[3] = msg_type;
    out[4] = seq;
    out[5] = payload_len;
    if (payload_len > 0u) {
        memcpy(&out[6], payload, payload_len);
    }
    crc = efr32_sync_crc16(out, EFR32_SYNC_FRAME_BYTES - EFR32_SYNC_CRC_BYTES);
    put_u16_le(&out[30], crc);
    return 0;
}

int efr32_sync_decode_raw(const uint8_t in[EFR32_SYNC_FRAME_BYTES],
                          efr32_sync_frame_t *out)
{
    uint16_t expect_crc;
    uint16_t got_crc;

    if ((in == NULL) || (out == NULL)) {
        return -1;
    }
    if ((in[0] != EFR32_SYNC_MAGIC0) || (in[1] != EFR32_SYNC_MAGIC1)) {
        return -2;
    }
    if (in[2] != EFR32_SYNC_PROTO_VER) {
        return -3;
    }
    if (in[5] > EFR32_SYNC_MAX_PAYLOAD) {
        return -4;
    }
    expect_crc = efr32_sync_crc16(in, EFR32_SYNC_FRAME_BYTES - EFR32_SYNC_CRC_BYTES);
    got_crc = get_u16_le(&in[30]);
    if (expect_crc != got_crc) {
        return -5;
    }

    out->msg_type = in[3];
    out->seq = in[4];
    out->payload_len = in[5];
    memset(out->payload, 0, EFR32_SYNC_MAX_PAYLOAD);
    if (out->payload_len > 0u) {
        memcpy(out->payload, &in[6], out->payload_len);
    }
    return 0;
}

void efr32_sync_parser_init(efr32_sync_parser_t *p)
{
    if (p == NULL) {
        return;
    }
    memset(p, 0, sizeof(*p));
}

int efr32_sync_parser_feed(efr32_sync_parser_t *p, uint8_t byte, efr32_sync_frame_t *out)
{
    int rc;
    uint8_t i;

    if ((p == NULL) || (out == NULL)) {
        return -1;
    }

    if (p->pos == 0u) {
        if (byte == EFR32_SYNC_MAGIC0) {
            p->buf[0] = byte;
            p->pos = 1u;
        }
        return 0;
    }

    if (p->pos == 1u) {
        if (byte == EFR32_SYNC_MAGIC1) {
            p->buf[1] = byte;
            p->pos = 2u;
        } else if (byte == EFR32_SYNC_MAGIC0) {
            p->buf[0] = byte;
            p->pos = 1u;
        } else {
            p->pos = 0u;
        }
        return 0;
    }

    p->buf[p->pos] = byte;
    p->pos = (uint8_t)(p->pos + 1u);

    if (p->pos < EFR32_SYNC_FRAME_BYTES) {
        return 0;
    }

    rc = efr32_sync_decode_raw(p->buf, out);
    if (rc == 0) {
        p->pos = 0u;
        p->frames_ok += 1u;
        return 1;
    }

    /* Resynchronize on any embedded MAGIC0..MAGIC1 sequence inside the rejected buffer */
    p->crc_errors += 1u;
    for (i = 1u; i < EFR32_SYNC_FRAME_BYTES; ++i) {
        if (p->buf[i] == EFR32_SYNC_MAGIC0) {
            if (((i + 1u) < EFR32_SYNC_FRAME_BYTES) && (p->buf[i + 1u] == EFR32_SYNC_MAGIC1)) {
                uint8_t rem = (uint8_t)(EFR32_SYNC_FRAME_BYTES - i);
                memmove(p->buf, &p->buf[i], rem);
                p->pos = rem;
                return 0;
            }
            if ((i + 1u) == EFR32_SYNC_FRAME_BYTES) {
                p->buf[0] = EFR32_SYNC_MAGIC0;
                p->pos = 1u;
                return 0;
            }
        }
    }
    p->pos = 0u;
    return 0;
}

int efr32_sync_pack_vitals(uint8_t out[EFR32_SYNC_FRAME_BYTES], uint8_t seq,
                           const efr32_vitals_payload_t *v)
{
    uint8_t p[22];

    if ((out == NULL) || (v == NULL)) {
        return -1;
    }
    if ((v->signal_quality > 100u) || (v->state_confidence > 100u) ||
        (v->vital_state >= VITAL_STATE_COUNT)) {
        return -2;
    }
    put_u16_le(&p[0], v->hr_bpm_x10);
    put_u16_le(&p[2], v->rr_rpm_x10);
    p[4] = v->signal_quality;
    p[5] = v->flags;
    p[6] = v->vital_state;
    p[7] = v->state_confidence;
    put_u16_le(&p[8], (uint16_t)v->ddisp_um_x10);
    put_u16_le(&p[10], (uint16_t)v->snr_db_x10);
    put_u16_le(&p[12], v->range_bin);
    put_u16_le(&p[14], v->target_range_cm);
    p[16] = v->branch_id;
    p[17] = v->modality_mask;
    put_u32_le(&p[18], v->timestamp_ms);
    return efr32_sync_encode_raw(out, EFR32_SYNC_MSG_VITALS, seq, p, 22u);
}

int efr32_sync_unpack_vitals(const efr32_sync_frame_t *f, efr32_vitals_payload_t *v)
{
    if ((f == NULL) || (v == NULL)) {
        return -1;
    }
    if ((f->msg_type != EFR32_SYNC_MSG_VITALS) || (f->payload_len != 22u)) {
        return -2;
    }
    if ((f->payload[4] > 100u) || (f->payload[7] > 100u) ||
        (f->payload[6] >= VITAL_STATE_COUNT)) {
        return -3;
    }
    v->hr_bpm_x10 = get_u16_le(&f->payload[0]);
    v->rr_rpm_x10 = get_u16_le(&f->payload[2]);
    v->signal_quality = f->payload[4];
    v->flags = f->payload[5];
    v->vital_state = f->payload[6];
    v->state_confidence = f->payload[7];
    v->ddisp_um_x10 = (int16_t)get_u16_le(&f->payload[8]);
    v->snr_db_x10 = (int16_t)get_u16_le(&f->payload[10]);
    v->range_bin = get_u16_le(&f->payload[12]);
    v->target_range_cm = get_u16_le(&f->payload[14]);
    v->branch_id = f->payload[16];
    v->modality_mask = f->payload[17];
    v->timestamp_ms = get_u32_le(&f->payload[18]);
    return 0;
}

int efr32_sync_pack_epoch30(uint8_t out[EFR32_SYNC_FRAME_BYTES], uint8_t seq,
                            const efr32_epoch30_payload_t *e)
{
    uint8_t p[22];

    if ((out == NULL) || (e == NULL)) {
        return -1;
    }
    if ((e->stillness_pct > 100u) || (e->kept_pct > 100u) ||
        (e->state_confidence > 100u) || (e->vital_state >= VITAL_STATE_COUNT)) {
        return -2;
    }
    put_u32_le(&p[0], e->epoch_index);
    put_u16_le(&p[4], e->hr_med_x10);
    put_u16_le(&p[6], e->rr_med_x10);
    put_u16_le(&p[8], e->hr_spread_x10);
    put_u16_le(&p[10], e->rr_cv_x100);
    put_u16_le(&p[12], e->motion_um);
    put_u16_le(&p[14], e->breath_depth_um);
    p[16] = e->stillness_pct;
    p[17] = e->kept_pct;
    p[18] = e->vital_state;
    p[19] = e->state_confidence;
    p[20] = e->modality_mask;
    p[21] = e->flags;
    return efr32_sync_encode_raw(out, EFR32_SYNC_MSG_EPOCH30, seq, p, 22u);
}

int efr32_sync_unpack_epoch30(const efr32_sync_frame_t *f, efr32_epoch30_payload_t *e)
{
    if ((f == NULL) || (e == NULL)) {
        return -1;
    }
    if ((f->msg_type != EFR32_SYNC_MSG_EPOCH30) || (f->payload_len != 22u)) {
        return -2;
    }
    if ((f->payload[16] > 100u) || (f->payload[17] > 100u) ||
        (f->payload[19] > 100u) || (f->payload[18] >= VITAL_STATE_COUNT)) {
        return -3;
    }
    e->epoch_index = get_u32_le(&f->payload[0]);
    e->hr_med_x10 = get_u16_le(&f->payload[4]);
    e->rr_med_x10 = get_u16_le(&f->payload[6]);
    e->hr_spread_x10 = get_u16_le(&f->payload[8]);
    e->rr_cv_x100 = get_u16_le(&f->payload[10]);
    e->motion_um = get_u16_le(&f->payload[12]);
    e->breath_depth_um = get_u16_le(&f->payload[14]);
    e->stillness_pct = f->payload[16];
    e->kept_pct = f->payload[17];
    e->vital_state = f->payload[18];
    e->state_confidence = f->payload[19];
    e->modality_mask = f->payload[20];
    e->flags = f->payload[21];
    return 0;
}

int efr32_sync_pack_params_chunk(uint8_t out[EFR32_SYNC_FRAME_BYTES], uint8_t seq,
                                 const efr32_params_chunk_t *c)
{
    uint8_t p[24];

    if ((out == NULL) || (c == NULL) || (c->chunk_len > 18u)) {
        return -1;
    }
    memset(p, 0, sizeof(p));
    put_u16_le(&p[0], c->offset);
    put_u16_le(&p[2], c->total_len);
    p[4] = c->chunk_len;
    p[5] = c->flags;
    if (c->chunk_len > 0u) {
        memcpy(&p[6], c->data, c->chunk_len);
    }
    return efr32_sync_encode_raw(out, EFR32_SYNC_MSG_PARAMS_CHUNK, seq,
                                 p, (uint8_t)(6u + c->chunk_len));
}

int efr32_sync_unpack_params_chunk(const efr32_sync_frame_t *f, efr32_params_chunk_t *c)
{
    uint8_t clen;

    if ((f == NULL) || (c == NULL)) {
        return -1;
    }
    if ((f->msg_type != EFR32_SYNC_MSG_PARAMS_CHUNK) || (f->payload_len < 6u)) {
        return -2;
    }
    clen = f->payload[4];
    if ((clen > 18u) || ((uint8_t)(6u + clen) != f->payload_len)) {
        return -3;
    }
    memset(c, 0, sizeof(*c));
    c->offset = get_u16_le(&f->payload[0]);
    c->total_len = get_u16_le(&f->payload[2]);
    c->chunk_len = clen;
    c->flags = f->payload[5];
    if (clen > 0u) {
        memcpy(c->data, &f->payload[6], clen);
    }
    return 0;
}

int efr32_sync_pack_zigbee_status(uint8_t out[EFR32_SYNC_FRAME_BYTES], uint8_t seq,
                                  const efr32_zigbee_status_t *s)
{
    uint8_t p[20];

    if ((out == NULL) || (s == NULL) || (s->ota_progress_pct > 100u)) {
        return -1;
    }
    p[0] = s->flags;
    p[1] = s->channel;
    put_u16_le(&p[2], s->pan_id);
    put_u16_le(&p[4], s->node_id);
    p[6] = s->branch_id;
    p[7] = s->ota_progress_pct;
    put_u32_le(&p[8], s->params_crc32);
    put_u32_le(&p[12], s->rx_frames);
    put_u16_le(&p[16], s->rx_crc_errors);
    put_u16_le(&p[18], s->fw_version_packed);
    return efr32_sync_encode_raw(out, EFR32_SYNC_MSG_ZIGBEE_STAT, seq, p, 20u);
}

int efr32_sync_unpack_zigbee_status(const efr32_sync_frame_t *f, efr32_zigbee_status_t *s)
{
    if ((f == NULL) || (s == NULL)) {
        return -1;
    }
    if ((f->msg_type != EFR32_SYNC_MSG_ZIGBEE_STAT) || (f->payload_len != 20u)) {
        return -2;
    }
    if (f->payload[7] > 100u) {
        return -3;
    }
    s->flags = f->payload[0];
    s->channel = f->payload[1];
    s->pan_id = get_u16_le(&f->payload[2]);
    s->node_id = get_u16_le(&f->payload[4]);
    s->branch_id = f->payload[6];
    s->ota_progress_pct = f->payload[7];
    s->params_crc32 = get_u32_le(&f->payload[8]);
    s->rx_frames = get_u32_le(&f->payload[12]);
    s->rx_crc_errors = get_u16_le(&f->payload[16]);
    s->fw_version_packed = get_u16_le(&f->payload[18]);
    return 0;
}

int efr32_sync_pack_iwr_phase(uint8_t out[EFR32_SYNC_FRAME_BYTES], uint8_t seq,
                              const efr32_iwr_phase_t *ph)
{
    uint8_t p[20];

    if ((out == NULL) || (ph == NULL)) {
        return -1;
    }
    put_u32_le(&p[0], ph->frame_id);
    put_u16_le(&p[4], ph->range_bin);
    put_u16_le(&p[6], ph->target_range_cm);
    put_u16_le(&p[8], (uint16_t)ph->dphase_mrad);
    put_u16_le(&p[10], (uint16_t)ph->ddisp_um_x10);
    put_u16_le(&p[12], (uint16_t)ph->snr_db_x10);
    put_u32_le(&p[14], ph->carrier_mhz);
    p[18] = ph->flags;
    p[19] = ph->branch_id;
    return efr32_sync_encode_raw(out, EFR32_SYNC_MSG_IWR_PHASE, seq, p, 20u);
}

int efr32_sync_unpack_iwr_phase(const efr32_sync_frame_t *f, efr32_iwr_phase_t *ph)
{
    if ((f == NULL) || (ph == NULL)) {
        return -1;
    }
    if ((f->msg_type != EFR32_SYNC_MSG_IWR_PHASE) || (f->payload_len != 20u)) {
        return -2;
    }
    ph->frame_id = get_u32_le(&f->payload[0]);
    ph->range_bin = get_u16_le(&f->payload[4]);
    ph->target_range_cm = get_u16_le(&f->payload[6]);
    ph->dphase_mrad = (int16_t)get_u16_le(&f->payload[8]);
    ph->ddisp_um_x10 = (int16_t)get_u16_le(&f->payload[10]);
    ph->snr_db_x10 = (int16_t)get_u16_le(&f->payload[12]);
    ph->carrier_mhz = get_u32_le(&f->payload[14]);
    ph->flags = f->payload[18];
    ph->branch_id = f->payload[19];
    return 0;
}

int efr32_sync_pack_enter_blt(uint8_t out[EFR32_SYNC_FRAME_BYTES], uint8_t seq,
                              const efr32_enter_blt_t *req)
{
    uint8_t p[4];

    if ((out == NULL) || (req == NULL) || (req->cookie != EFR32_ENTER_BLT_COOKIE)) {
        return -1;
    }
    if ((req->mode != EFR32_BLT_MODE_UART_DFU) && (req->mode != EFR32_BLT_MODE_BLE_INSTALL)) {
        return -2;
    }
    put_u16_le(&p[0], req->cookie);
    p[2] = req->mode;
    p[3] = req->reserved;
    return efr32_sync_encode_raw(out, EFR32_SYNC_MSG_ENTER_BLT, seq, p, 4u);
}

int efr32_sync_unpack_enter_blt(const efr32_sync_frame_t *f, efr32_enter_blt_t *req)
{
    uint16_t cookie;

    if ((f == NULL) || (req == NULL)) {
        return -1;
    }
    if ((f->msg_type != EFR32_SYNC_MSG_ENTER_BLT) || (f->payload_len != 4u)) {
        return -2;
    }
    cookie = get_u16_le(&f->payload[0]);
    if (cookie != EFR32_ENTER_BLT_COOKIE) {
        return -3;
    }
    if ((f->payload[2] != EFR32_BLT_MODE_UART_DFU) &&
        (f->payload[2] != EFR32_BLT_MODE_BLE_INSTALL)) {
        return -4;
    }
    req->cookie = cookie;
    req->mode = f->payload[2];
    req->reserved = f->payload[3];
    return 0;
}

int16_t efr32_dphase_mrad_to_ddisp_um_x10(int16_t dphase_mrad, uint16_t um_per_rad_x100)
{
    int32_t num;
    int32_t res;

    if (dphase_mrad == (int16_t)-32768) {
        return (int16_t)-32768;
    }
    /* ddisp_um_x10 = dphase_mrad * (um_per_rad_x100 / 100) * 10 / 1000
     *              = dphase_mrad * um_per_rad_x100 / 10000 */
    num = (int32_t)dphase_mrad * (int32_t)um_per_rad_x100;
    if (num >= 0) {
        res = (num + 5000) / 10000;
    } else {
        res = (num - 5000) / 10000;
    }
    if (res > 32767) {
        res = 32767;
    }
    if (res < -32767) {
        res = -32767;
    }
    return (int16_t)res;
}
