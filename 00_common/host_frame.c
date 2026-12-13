/*==================================================================================================
 * Project      : EFR32_Zigbee & EFR32_HOST (shared canonical gateway wire codec)
 * Layer        : 00_common
 * File         : 00_common/host_frame.c
 * Version      : 1.0
 *
 * Brief description:
 * Strict C89, zero-heap implementation of gateway host_frame v1 encoder, byte-at-a-time
 * streaming decoder with 1-byte-drop resync, table-driven IEEE 802.3 CRC-32 with optional
 * GPCRC hook, and stream 4 control TLV helpers.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#include "00_common/host_frame.h"

#include <string.h>

#define HF_ST_SYNC0     0u
#define HF_ST_SYNC1     1u
#define HF_ST_HDR       2u
#define HF_ST_PAY       3u
#define HF_ST_CRC       4u

#define HF_REPLAY_TAIL_CAP 8u

/* Table-driven 16-entry nibble IEEE 802.3 reflected CRC-32 table (poly 0xEDB88320,
 * matches zlib crc32; 64 B flash footprint, replaceable at runtime via GPCRC hook). */
static const uint32_t k_crc32_nibble[16] = {
    0x00000000UL, 0x1DB71064UL, 0x3B6E20C8UL, 0x26D930ACUL,
    0x76DC4190UL, 0x6B6B51F4UL, 0x4DB26158UL, 0x5005713CUL,
    0xEDB88320UL, 0xF00F9344UL, 0xD6D6A3E8UL, 0xCB61B38CUL,
    0x9B64C2B0UL, 0x86D3D2D4UL, 0xA00AE278UL, 0xBDBDF21CUL
};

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

static int hf_stream_valid(uint8_t stream)
{
    return ((stream >= HOST_STREAM_MIN) && (stream <= HOST_STREAM_MAX)) ? 1 : 0;
}

uint32_t host_frame_crc32_update_sw(uint32_t prev_crc,
                                    const uint8_t *data,
                                    size_t len,
                                    void *user)
{
    uint32_t crc;
    size_t i;

    (void)user;
    crc = ~prev_crc;
    if (data != NULL) {
        for (i = 0u; i < len; ++i) {
            crc ^= (uint32_t)data[i];
            crc = (crc >> 4) ^ k_crc32_nibble[crc & 0x0FUL];
            crc = (crc >> 4) ^ k_crc32_nibble[crc & 0x0FUL];
        }
    }
    return ~crc;
}

uint32_t host_frame_crc32(const uint8_t *data, size_t len)
{
    return host_frame_crc32_update_sw(0UL, data, len, NULL);
}

static uint32_t hf_crc_update(host_frame_crc32_fn fn,
                              void *user,
                              uint32_t prev_crc,
                              const uint8_t *data,
                              size_t len)
{
    if (fn != NULL) {
        return fn(prev_crc, data, len, user);
    }
    return host_frame_crc32_update_sw(prev_crc, data, len, NULL);
}

int host_frame_encode_ex(uint8_t *out,
                         size_t out_cap,
                         uint8_t stream,
                         uint16_t seq,
                         const uint8_t *payload,
                         uint16_t payload_len,
                         host_frame_crc32_fn crc_fn,
                         void *crc_user,
                         size_t *out_len)
{
    size_t total;
    uint32_t crc;

    if ((out == NULL) || (!hf_stream_valid(stream)) || (payload_len > HOST_FRAME_MAX_PAYLOAD)) {
        return -1;
    }
    if ((payload_len > 0u) && (payload == NULL)) {
        return -1;
    }
    total = (size_t)HOST_FRAME_OVERHEAD_BYTES + (size_t)payload_len;
    if (out_cap < total) {
        return -2;
    }

    out[0] = HOST_FRAME_SYNC0;
    out[1] = HOST_FRAME_SYNC1;
    out[2] = HOST_FRAME_VERSION;
    out[3] = stream;
    put_u16_le(&out[4], seq);
    put_u16_le(&out[6], payload_len);
    if (payload_len > 0u) {
        memcpy(&out[HOST_FRAME_HEADER_BYTES], payload, payload_len);
    }
    crc = hf_crc_update(crc_fn, crc_user, 0UL, &out[2], (size_t)6u + (size_t)payload_len);
    put_u32_le(&out[HOST_FRAME_HEADER_BYTES + (size_t)payload_len], crc);
    if (out_len != NULL) {
        *out_len = total;
    }
    return 0;
}

int host_frame_encode(uint8_t *out,
                      size_t out_cap,
                      uint8_t stream,
                      uint16_t seq,
                      const uint8_t *payload,
                      uint16_t payload_len,
                      size_t *out_len)
{
    return host_frame_encode_ex(out, out_cap, stream, seq, payload, payload_len, NULL, NULL, out_len);
}

void host_frame_decoder_init(host_frame_decoder_t *dec,
                             uint8_t *payload_buf,
                             uint16_t payload_cap)
{
    if (dec == NULL) {
        return;
    }
    memset(dec, 0, sizeof(*dec));
    dec->payload_buf = payload_buf;
    dec->payload_cap = payload_cap;
    dec->state = HF_ST_SYNC0;
}

void host_frame_decoder_reset(host_frame_decoder_t *dec)
{
    if (dec == NULL) {
        return;
    }
    dec->state = HF_ST_SYNC0;
    dec->hdr_pos = 0u;
    dec->expected_len = 0u;
    dec->payload_pos = 0u;
    dec->crc_pos = 0u;
    dec->replay_active = 0u;
    dec->replay_idx = 0u;
    dec->replay_payload_end = 0u;
    dec->replay_tail_idx = 0u;
    dec->replay_tail_len = 0u;
    dec->rx_activity_valid = 0u;
}

void host_frame_decoder_set_crc_hook(host_frame_decoder_t *dec,
                                     host_frame_crc32_fn crc_fn,
                                     void *crc_user)
{
    if (dec == NULL) {
        return;
    }
    dec->crc_fn = crc_fn;
    dec->crc_user = crc_user;
}

void host_frame_decoder_note_activity(host_frame_decoder_t *dec, uint32_t now_ms)
{
    if (dec == NULL) {
        return;
    }
    if (dec->state == HF_ST_SYNC0) {
        dec->rx_activity_valid = 0u;
    } else {
        dec->rx_activity_ms = now_ms;
        dec->rx_activity_valid = 1u;
    }
}

uint8_t host_frame_decoder_check_timeout(host_frame_decoder_t *dec,
                                         uint32_t now_ms,
                                         uint32_t timeout_ms)
{
    if ((dec == NULL) || (timeout_ms == 0UL)) {
        return 0u;
    }
    if (dec->state == HF_ST_SYNC0) {
        dec->rx_activity_valid = 0u;
        return 0u;
    }
    if (dec->rx_activity_valid == 0u) {
        dec->rx_activity_ms = now_ms;
        dec->rx_activity_valid = 1u;
        return 0u;
    }
    if ((uint32_t)(now_ms - dec->rx_activity_ms) >= timeout_ms) {
        host_frame_decoder_reset(dec);
        dec->partial_timeouts += 1UL;
        return 1u;
    }
    return 0u;
}

static void hf_record_valid_frame(host_frame_decoder_t *dec,
                                  uint8_t stream,
                                  uint16_t seq,
                                  uint16_t len,
                                  host_frame_t *out)
{
    uint16_t expected_seq;
    uint16_t gap;

    if (dec->stream_seen[stream] == 0u) {
        dec->stream_seen[stream] = 1u;
    } else {
        expected_seq = (uint16_t)(dec->last_seq[stream] + 1u);
        gap = (uint16_t)(seq - expected_seq);
        if (gap != 0u) {
            dec->seq_gaps[stream] += (uint32_t)gap;
            dec->seq_gaps_total += (uint32_t)gap;
        }
    }
    dec->last_seq[stream] = seq;
    dec->frames_ok += 1UL;

    if (out != NULL) {
        out->version = HOST_FRAME_VERSION;
        out->stream = stream;
        out->seq = seq;
        out->len = len;
        out->payload = (len > 0u) ? dec->payload_buf : NULL;
    }
}

/* Drop hdr[0] and scan hdr[1..count-1] for the earliest valid sync/header prefix. */
static void hf_resync_hdr_tail(host_frame_decoder_t *dec, uint8_t count)
{
    uint8_t tmp[HOST_FRAME_HEADER_BYTES];
    uint8_t start;
    uint8_t rem;

    memcpy(tmp, dec->hdr, count);
    dec->state = HF_ST_SYNC0;
    dec->hdr_pos = 0u;
    dec->resync_bytes += 1UL;

    start = 1u;
    while (start < count) {
        if (tmp[start] != HOST_FRAME_SYNC0) {
            dec->resync_bytes += 1UL;
            start += 1u;
            continue;
        }
        if ((uint8_t)(start + 1u) >= count) {
            dec->hdr[0] = tmp[start];
            dec->hdr_pos = 1u;
            dec->state = HF_ST_SYNC1;
            return;
        }
        if (tmp[start + 1u] != HOST_FRAME_SYNC1) {
            dec->resync_bytes += 1UL;
            start += 1u;
            continue;
        }
        if ((uint8_t)(start + 2u) >= count) {
            dec->hdr[0] = tmp[start];
            dec->hdr[1] = tmp[start + 1u];
            dec->hdr_pos = 2u;
            dec->state = HF_ST_HDR;
            return;
        }
        if (tmp[start + 2u] != HOST_FRAME_VERSION) {
            dec->ver_errors += 1UL;
            dec->resync_bytes += 1UL;
            start += 1u;
            continue;
        }
        if ((uint8_t)(start + 3u) >= count) {
            memcpy(dec->hdr, &tmp[start], 3u);
            dec->hdr_pos = 3u;
            dec->state = HF_ST_HDR;
            return;
        }
        if (!hf_stream_valid(tmp[start + 3u])) {
            dec->stream_errors += 1UL;
            dec->resync_bytes += 1UL;
            start += 1u;
            continue;
        }
        rem = (uint8_t)(count - start);
        memcpy(dec->hdr, &tmp[start], rem);
        dec->hdr_pos = rem;
        dec->state = HF_ST_HDR;
        return;
    }
}

typedef struct {
    const uint8_t *hdr_part;
    uint16_t       hdr_len;
    const uint8_t *pay_part;
    uint16_t       pay_len;
    const uint8_t *tail_part;
    uint16_t       tail_len;
    uint16_t       total;
} hf_vbuf_t;

static uint8_t hf_vbuf_at(const hf_vbuf_t *vb, uint16_t idx)
{
    if (idx < vb->hdr_len) {
        return vb->hdr_part[idx];
    }
    idx = (uint16_t)(idx - vb->hdr_len);
    if (idx < vb->pay_len) {
        return vb->pay_part[idx];
    }
    idx = (uint16_t)(idx - vb->pay_len);
    return vb->tail_part[idx];
}

static void hf_vbuf_copy(const hf_vbuf_t *vb, uint16_t offset, uint8_t *dst, uint16_t n)
{
    uint16_t taken;
    uint16_t seg_off;
    uint16_t chunk;
    uint16_t off;

    taken = 0u;
    off = offset;
    if ((taken < n) && (off < vb->hdr_len)) {
        chunk = (uint16_t)(vb->hdr_len - off);
        if (chunk > (uint16_t)(n - taken)) {
            chunk = (uint16_t)(n - taken);
        }
        memcpy(&dst[taken], &vb->hdr_part[off], chunk);
        taken = (uint16_t)(taken + chunk);
        off = (uint16_t)(off + chunk);
    }
    if ((taken < n) && (off < (uint16_t)(vb->hdr_len + vb->pay_len))) {
        seg_off = (uint16_t)(off - vb->hdr_len);
        chunk = (uint16_t)(vb->pay_len - seg_off);
        if (chunk > (uint16_t)(n - taken)) {
            chunk = (uint16_t)(n - taken);
        }
        memmove(&dst[taken], &vb->pay_part[seg_off], chunk);
        taken = (uint16_t)(taken + chunk);
        off = (uint16_t)(off + chunk);
    }
    if (taken < n) {
        seg_off = (uint16_t)(off - (uint16_t)(vb->hdr_len + vb->pay_len));
        chunk = (uint16_t)(n - taken);
        memcpy(&dst[taken], &vb->tail_part[seg_off], chunk);
    }
}

static uint32_t hf_vbuf_crc(host_frame_decoder_t *dec,
                            const hf_vbuf_t *vb,
                            uint16_t offset,
                            uint16_t n)
{
    uint32_t crc;
    uint16_t taken;
    uint16_t seg_off;
    uint16_t chunk;
    uint16_t off;

    crc = 0UL;
    taken = 0u;
    off = offset;
    if ((taken < n) && (off < vb->hdr_len)) {
        chunk = (uint16_t)(vb->hdr_len - off);
        if (chunk > (uint16_t)(n - taken)) {
            chunk = (uint16_t)(n - taken);
        }
        crc = hf_crc_update(dec->crc_fn, dec->crc_user, crc, &vb->hdr_part[off], chunk);
        taken = (uint16_t)(taken + chunk);
        off = (uint16_t)(off + chunk);
    }
    if ((taken < n) && (off < (uint16_t)(vb->hdr_len + vb->pay_len))) {
        seg_off = (uint16_t)(off - vb->hdr_len);
        chunk = (uint16_t)(vb->pay_len - seg_off);
        if (chunk > (uint16_t)(n - taken)) {
            chunk = (uint16_t)(n - taken);
        }
        crc = hf_crc_update(dec->crc_fn, dec->crc_user, crc, &vb->pay_part[seg_off], chunk);
        taken = (uint16_t)(taken + chunk);
        off = (uint16_t)(off + chunk);
    }
    if (taken < n) {
        seg_off = (uint16_t)(off - (uint16_t)(vb->hdr_len + vb->pay_len));
        chunk = (uint16_t)(n - taken);
        crc = hf_crc_update(dec->crc_fn, dec->crc_user, crc, &vb->tail_part[seg_off], chunk);
    }
    return crc;
}

/* Scan virtual buffer [0..vb->total-1] for either a complete valid frame (returns 1 and
 * saves any unread tail into dec->replay_*) or a valid partial frame prefix (leaves parser
 * primed and returns 0). */
static int hf_scan_vbuf(host_frame_decoder_t *dec,
                        const hf_vbuf_t *vb,
                        uint16_t pay_base,
                        host_frame_t *out)
{
    uint16_t pos;
    uint16_t rem;
    uint8_t cand_hdr[HOST_FRAME_HEADER_BYTES];
    uint8_t cand_crc_bytes[HOST_FRAME_CRC_BYTES];
    uint16_t cand_len;
    uint16_t frame_bytes;
    uint16_t end_pos;
    uint32_t expect_crc;
    uint32_t got_crc;

    dec->state = HF_ST_SYNC0;
    dec->hdr_pos = 0u;
    dec->payload_pos = 0u;
    dec->crc_pos = 0u;
    dec->replay_active = 0u;

    pos = 0u;
    while (pos < vb->total) {
        if (hf_vbuf_at(vb, pos) != HOST_FRAME_SYNC0) {
            dec->resync_bytes += 1UL;
            pos += 1u;
            continue;
        }
        rem = (uint16_t)(vb->total - pos);
        if (rem == 1u) {
            dec->hdr[0] = HOST_FRAME_SYNC0;
            dec->hdr_pos = 1u;
            dec->state = HF_ST_SYNC1;
            return 0;
        }
        if (hf_vbuf_at(vb, (uint16_t)(pos + 1u)) != HOST_FRAME_SYNC1) {
            dec->resync_bytes += 1UL;
            pos += 1u;
            continue;
        }
        if (rem == 2u) {
            dec->hdr[0] = HOST_FRAME_SYNC0;
            dec->hdr[1] = HOST_FRAME_SYNC1;
            dec->hdr_pos = 2u;
            dec->state = HF_ST_HDR;
            return 0;
        }
        if (hf_vbuf_at(vb, (uint16_t)(pos + 2u)) != HOST_FRAME_VERSION) {
            dec->ver_errors += 1UL;
            dec->resync_bytes += 1UL;
            pos += 1u;
            continue;
        }
        if (rem == 3u) {
            hf_vbuf_copy(vb, pos, dec->hdr, 3u);
            dec->hdr_pos = 3u;
            dec->state = HF_ST_HDR;
            return 0;
        }
        if (!hf_stream_valid(hf_vbuf_at(vb, (uint16_t)(pos + 3u)))) {
            dec->stream_errors += 1UL;
            dec->resync_bytes += 1UL;
            pos += 1u;
            continue;
        }
        if (rem < HOST_FRAME_HEADER_BYTES) {
            hf_vbuf_copy(vb, pos, dec->hdr, rem);
            dec->hdr_pos = (uint8_t)rem;
            dec->state = HF_ST_HDR;
            return 0;
        }

        hf_vbuf_copy(vb, pos, cand_hdr, HOST_FRAME_HEADER_BYTES);
        cand_len = get_u16_le(&cand_hdr[6]);
        if ((cand_len > HOST_FRAME_MAX_PAYLOAD) || (cand_len > dec->payload_cap)) {
            dec->len_errors += 1UL;
            dec->resync_bytes += 1UL;
            pos += 1u;
            continue;
        }

        frame_bytes = (uint16_t)(HOST_FRAME_OVERHEAD_BYTES + cand_len);
        if (rem < frame_bytes) {
            uint16_t have_after_hdr;
            memcpy(dec->hdr, cand_hdr, HOST_FRAME_HEADER_BYTES);
            dec->hdr_pos = HOST_FRAME_HEADER_BYTES;
            dec->expected_len = cand_len;
            have_after_hdr = (uint16_t)(rem - HOST_FRAME_HEADER_BYTES);
            if (have_after_hdr < cand_len) {
                if (have_after_hdr > 0u) {
                    hf_vbuf_copy(vb, (uint16_t)(pos + HOST_FRAME_HEADER_BYTES),
                                 dec->payload_buf, have_after_hdr);
                }
                dec->payload_pos = have_after_hdr;
                dec->crc_pos = 0u;
                dec->state = HF_ST_PAY;
            } else {
                uint16_t have_crc;
                if (cand_len > 0u) {
                    hf_vbuf_copy(vb, (uint16_t)(pos + HOST_FRAME_HEADER_BYTES),
                                 dec->payload_buf, cand_len);
                }
                have_crc = (uint16_t)(have_after_hdr - cand_len);
                if (have_crc > 0u) {
                    hf_vbuf_copy(vb, (uint16_t)(pos + HOST_FRAME_HEADER_BYTES + cand_len),
                                 dec->crc_buf, have_crc);
                }
                dec->payload_pos = cand_len;
                dec->crc_pos = (uint8_t)have_crc;
                dec->state = HF_ST_CRC;
            }
            return 0;
        }

        expect_crc = hf_vbuf_crc(dec, vb, (uint16_t)(pos + 2u), (uint16_t)(6u + cand_len));
        hf_vbuf_copy(vb, (uint16_t)(pos + HOST_FRAME_HEADER_BYTES + cand_len),
                     cand_crc_bytes, HOST_FRAME_CRC_BYTES);
        got_crc = get_u32_le(cand_crc_bytes);
        if (expect_crc != got_crc) {
            dec->crc_errors += 1UL;
            dec->resync_bytes += 1UL;
            pos += 1u;
            continue;
        }

        /* Complete valid frame found inside resync buffer!
         * Note: cand_len <= end_pos - 12 and hdr_len <= 7, so writing payload_buf[0..cand_len-1]
         * never overlaps any unread tail in payload_buf[pay_base + (end_pos - hdr_len)..]. */
        if (cand_len > 0u) {
            hf_vbuf_copy(vb, (uint16_t)(pos + HOST_FRAME_HEADER_BYTES),
                         dec->payload_buf, cand_len);
        }
        end_pos = (uint16_t)(pos + frame_bytes);
        if (end_pos < vb->total) {
            uint16_t pay_end_v;
            pay_end_v = (uint16_t)(vb->hdr_len + vb->pay_len);
            dec->replay_active = 1u;
            if (end_pos < pay_end_v) {
                dec->replay_idx = (uint16_t)(pay_base + (end_pos - vb->hdr_len));
                dec->replay_payload_end = (uint16_t)(pay_base + vb->pay_len);
                dec->replay_tail_idx = 0u;
                dec->replay_tail_len = (uint8_t)vb->tail_len;
                if (vb->tail_len > 0u) {
                    memcpy(dec->replay_tail, vb->tail_part, vb->tail_len);
                }
            } else {
                uint16_t t_off;
                uint16_t t_rem;
                t_off = (uint16_t)(end_pos - pay_end_v);
                t_rem = (uint16_t)(vb->tail_len - t_off);
                dec->replay_idx = 0u;
                dec->replay_payload_end = 0u;
                dec->replay_tail_idx = 0u;
                dec->replay_tail_len = (uint8_t)t_rem;
                if (t_rem > 0u) {
                    memcpy(dec->replay_tail, &vb->tail_part[t_off], t_rem);
                }
            }
        }
        hf_record_valid_frame(dec, cand_hdr[3], get_u16_le(&cand_hdr[4]), cand_len, out);
        return 1;
    }

    return 0;
}

static int hf_resync_after_crc_fail(host_frame_decoder_t *dec, host_frame_t *out)
{
    uint8_t hdr_copy[HOST_FRAME_HEADER_BYTES - 1u];
    uint8_t crc_copy[HOST_FRAME_CRC_BYTES];
    hf_vbuf_t vb;

    memcpy(hdr_copy, &dec->hdr[1], HOST_FRAME_HEADER_BYTES - 1u);
    memcpy(crc_copy, dec->crc_buf, HOST_FRAME_CRC_BYTES);
    dec->resync_bytes += 1UL;

    vb.hdr_part = hdr_copy;
    vb.hdr_len = (uint16_t)(HOST_FRAME_HEADER_BYTES - 1u);
    vb.pay_part = dec->payload_buf;
    vb.pay_len = dec->expected_len;
    vb.tail_part = crc_copy;
    vb.tail_len = HOST_FRAME_CRC_BYTES;
    vb.total = (uint16_t)(vb.hdr_len + vb.pay_len + vb.tail_len);

    return hf_scan_vbuf(dec, &vb, 0u, out);
}

int host_frame_decoder_drain(host_frame_decoder_t *dec, host_frame_t *out)
{
    uint8_t tail_copy[HF_REPLAY_TAIL_CAP];
    uint16_t pay_base;
    uint16_t pay_len;
    uint8_t tail_len;
    hf_vbuf_t vb;

    if (dec == NULL) {
        return -1;
    }
    if (dec->replay_active == 0u) {
        return 0;
    }

    pay_base = dec->replay_idx;
    pay_len = (uint16_t)(dec->replay_payload_end - dec->replay_idx);
    tail_len = (uint8_t)(dec->replay_tail_len - dec->replay_tail_idx);
    if (tail_len > 0u) {
        memcpy(tail_copy, &dec->replay_tail[dec->replay_tail_idx], tail_len);
    }

    vb.hdr_part = NULL;
    vb.hdr_len = 0u;
    vb.pay_part = (pay_len > 0u) ? &dec->payload_buf[pay_base] : NULL;
    vb.pay_len = pay_len;
    vb.tail_part = tail_copy;
    vb.tail_len = tail_len;
    vb.total = (uint16_t)(pay_len + (uint16_t)tail_len);

    return hf_scan_vbuf(dec, &vb, pay_base, out);
}

int host_frame_decoder_feed(host_frame_decoder_t *dec, uint8_t byte, host_frame_t *out)
{
    uint32_t expect_crc;
    uint32_t got_crc;

    if (dec == NULL) {
        return -1;
    }

    /* Flush any pending tail left over from an earlier CRC-resync emission. */
    if (dec->replay_active != 0u) {
        if (host_frame_decoder_drain(dec, out) == 1) {
            if (dec->replay_active == 0u) {
                dec->replay_active = 1u;
                dec->replay_idx = 0u;
                dec->replay_payload_end = 0u;
                dec->replay_tail_idx = 0u;
                dec->replay_tail_len = 0u;
            }
            if (dec->replay_tail_len < HF_REPLAY_TAIL_CAP) {
                dec->replay_tail[dec->replay_tail_len++] = byte;
            }
            return 1;
        }
    }

    switch (dec->state) {
    case HF_ST_SYNC0:
        if (byte == HOST_FRAME_SYNC0) {
            dec->hdr[0] = byte;
            dec->hdr_pos = 1u;
            dec->state = HF_ST_SYNC1;
        } else {
            dec->resync_bytes += 1UL;
        }
        return 0;

    case HF_ST_SYNC1:
        if (byte == HOST_FRAME_SYNC1) {
            dec->hdr[1] = byte;
            dec->hdr_pos = 2u;
            dec->state = HF_ST_HDR;
        } else if (byte == HOST_FRAME_SYNC0) {
            dec->resync_bytes += 1UL;
            dec->hdr[0] = byte;
            dec->hdr_pos = 1u;
            dec->state = HF_ST_SYNC1;
        } else {
            dec->resync_bytes += 2UL;
            dec->hdr_pos = 0u;
            dec->state = HF_ST_SYNC0;
        }
        return 0;

    case HF_ST_HDR:
        dec->hdr[dec->hdr_pos++] = byte;
        if (dec->hdr_pos == 3u) {
            if (dec->hdr[2] != HOST_FRAME_VERSION) {
                dec->ver_errors += 1UL;
                hf_resync_hdr_tail(dec, 3u);
                return 0;
            }
        } else if (dec->hdr_pos == 4u) {
            if (!hf_stream_valid(dec->hdr[3])) {
                dec->stream_errors += 1UL;
                hf_resync_hdr_tail(dec, 4u);
                return 0;
            }
        } else if (dec->hdr_pos == HOST_FRAME_HEADER_BYTES) {
            dec->expected_len = get_u16_le(&dec->hdr[6]);
            if ((dec->expected_len > HOST_FRAME_MAX_PAYLOAD) ||
                (dec->expected_len > dec->payload_cap)) {
                dec->len_errors += 1UL;
                hf_resync_hdr_tail(dec, HOST_FRAME_HEADER_BYTES);
                return 0;
            }
            if ((dec->expected_len > 0u) && (dec->payload_buf == NULL)) {
                dec->len_errors += 1UL;
                hf_resync_hdr_tail(dec, HOST_FRAME_HEADER_BYTES);
                return 0;
            }
            dec->payload_pos = 0u;
            dec->crc_pos = 0u;
            dec->state = (dec->expected_len == 0u) ? HF_ST_CRC : HF_ST_PAY;
        }
        return 0;

    case HF_ST_PAY:
        dec->payload_buf[dec->payload_pos++] = byte;
        if (dec->payload_pos >= dec->expected_len) {
            dec->crc_pos = 0u;
            dec->state = HF_ST_CRC;
        }
        return 0;

    case HF_ST_CRC:
        dec->crc_buf[dec->crc_pos++] = byte;
        if (dec->crc_pos >= HOST_FRAME_CRC_BYTES) {
            expect_crc = hf_crc_update(dec->crc_fn, dec->crc_user, 0UL, &dec->hdr[2], 6u);
            if (dec->expected_len > 0u) {
                expect_crc = hf_crc_update(dec->crc_fn, dec->crc_user, expect_crc,
                                           dec->payload_buf, dec->expected_len);
            }
            got_crc = get_u32_le(dec->crc_buf);
            if (expect_crc != got_crc) {
                dec->crc_errors += 1UL;
                return hf_resync_after_crc_fail(dec, out);
            }
            hf_record_valid_frame(dec, dec->hdr[3], get_u16_le(&dec->hdr[4]),
                                  dec->expected_len, out);
            dec->state = HF_ST_SYNC0;
            dec->hdr_pos = 0u;
            return 1;
        }
        return 0;

    default:
        host_frame_decoder_reset(dec);
        return 0;
    }
}

int host_ctrl_encode_req(uint8_t *out,
                         size_t out_cap,
                         uint8_t cmd,
                         uint8_t req_id,
                         const uint8_t *body,
                         uint16_t body_len,
                         uint16_t *out_len)
{
    size_t total;

    if ((out == NULL) || ((cmd & HOST_CTRL_REPLY_FLAG) != 0u)) {
        return -1;
    }
    if ((body_len > 0u) && (body == NULL)) {
        return -1;
    }
    total = (size_t)HOST_CTRL_HDR_BYTES + (size_t)body_len;
    if ((total > HOST_FRAME_MAX_PAYLOAD) || (out_cap < total)) {
        return -2;
    }
    out[0] = cmd;
    out[1] = req_id;
    if (body_len > 0u) {
        memcpy(&out[HOST_CTRL_HDR_BYTES], body, body_len);
    }
    if (out_len != NULL) {
        *out_len = (uint16_t)total;
    }
    return 0;
}

int host_ctrl_decode_req(const uint8_t *payload,
                         uint16_t payload_len,
                         host_ctrl_req_t *out)
{
    if ((payload == NULL) || (out == NULL) || (payload_len < HOST_CTRL_HDR_BYTES)) {
        return -1;
    }
    if ((payload[0] & HOST_CTRL_REPLY_FLAG) != 0u) {
        return -2;
    }
    out->cmd = payload[0];
    out->req_id = payload[1];
    out->body_len = (uint16_t)(payload_len - HOST_CTRL_HDR_BYTES);
    out->body = (out->body_len > 0u) ? &payload[HOST_CTRL_HDR_BYTES] : NULL;
    return 0;
}

int host_ctrl_encode_reply(uint8_t *out,
                           size_t out_cap,
                           uint8_t cmd,
                           uint8_t req_id,
                           uint8_t status,
                           const uint8_t *body,
                           uint16_t body_len,
                           uint16_t *out_len)
{
    size_t total;

    if (out == NULL) {
        return -1;
    }
    if ((body_len > 0u) && (body == NULL)) {
        return -1;
    }
    total = (size_t)HOST_CTRL_REPLY_HDR_BYTES + (size_t)body_len;
    if ((total > HOST_FRAME_MAX_PAYLOAD) || (out_cap < total)) {
        return -2;
    }
    out[0] = (uint8_t)(cmd | HOST_CTRL_REPLY_FLAG);
    out[1] = req_id;
    out[2] = status;
    if (body_len > 0u) {
        memcpy(&out[HOST_CTRL_REPLY_HDR_BYTES], body, body_len);
    }
    if (out_len != NULL) {
        *out_len = (uint16_t)total;
    }
    return 0;
}

int host_ctrl_decode_reply(const uint8_t *payload,
                           uint16_t payload_len,
                           host_ctrl_reply_t *out)
{
    if ((payload == NULL) || (out == NULL) || (payload_len < HOST_CTRL_REPLY_HDR_BYTES)) {
        return -1;
    }
    if ((payload[0] & HOST_CTRL_REPLY_FLAG) == 0u) {
        return -2;
    }
    out->cmd = payload[0];
    out->req_id = payload[1];
    out->status = payload[2];
    out->body_len = (uint16_t)(payload_len - HOST_CTRL_REPLY_HDR_BYTES);
    out->body = (out->body_len > 0u) ? &payload[HOST_CTRL_REPLY_HDR_BYTES] : NULL;
    return 0;
}
