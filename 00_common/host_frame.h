/*==================================================================================================
 * Project      : EFR32_Zigbee & EFR32_HOST (shared canonical gateway wire codec)
 * Layer        : 00_common
 * File         : 00_common/host_frame.h
 * Version      : 1.0
 *
 * Brief description:
 * Strict C89, zero-heap encoder, streaming byte-at-a-time decoder with resync,
 * table-driven IEEE 802.3 CRC-32 (with optional GPCRC hook), and control TLV helpers
 * for the gateway host frame protocol (docs/architecture/GATEWAY-PASS-THROUGH.md 11.1 v1).
 *
 * Wire format:
 *   [0..1]       sync    : 0xA5 0x5A
 *   [2]          version : 1
 *   [3]          stream  : 1..5
 *   [4..5]       seq     : uint16 LE, per stream, wraps
 *   [6..7]       len     : uint16 LE, payload length 0..4096
 *   [8..8+len-1] payload : len bytes
 *   [8+len..+3]  crc32   : uint32 LE, zlib CRC32 over bytes 2..8+len-1
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#ifndef EFR32_HOST_FRAME_H
#define EFR32_HOST_FRAME_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HOST_FRAME_SYNC0            0xA5u
#define HOST_FRAME_SYNC1            0x5Au
#define HOST_FRAME_VERSION          1u

#define HOST_FRAME_HEADER_BYTES     8u
#define HOST_FRAME_CRC_BYTES        4u
#define HOST_FRAME_OVERHEAD_BYTES   (HOST_FRAME_HEADER_BYTES + HOST_FRAME_CRC_BYTES)
#define HOST_FRAME_MAX_PAYLOAD      4096u
#define HOST_FRAME_MAX_WIRE         (HOST_FRAME_OVERHEAD_BYTES + HOST_FRAME_MAX_PAYLOAD)

/* v1 stream IDs (GATEWAY-PASS-THROUGH.md section 11.1) */
#define HOST_STREAM_RELAY           1u
#define HOST_STREAM_CLI             2u
#define HOST_STREAM_TELEMETRY       3u
#define HOST_STREAM_CONTROL         4u
#define HOST_STREAM_LOG             5u
#define HOST_STREAM_MIN             HOST_STREAM_RELAY
#define HOST_STREAM_MAX             HOST_STREAM_LOG

/* Stream 4 control TLV constants */
#define HOST_CTRL_HDR_BYTES         2u
#define HOST_CTRL_REPLY_HDR_BYTES   3u
#define HOST_CTRL_REPLY_FLAG        0x80u

#define HOST_CTRL_STATUS_OK             0u
#define HOST_CTRL_STATUS_UNKNOWN_CMD    1u
#define HOST_CTRL_STATUS_BAD_ARGS       2u
#define HOST_CTRL_STATUS_BUSY           3u
#define HOST_CTRL_STATUS_DENIED         4u

#define HOST_CTRL_CMD_PING              0x01u
#define HOST_CTRL_CMD_GET_VERSION       0x02u
#define HOST_CTRL_CMD_SET_RELAY_MASK    0x03u
#define HOST_CTRL_CMD_IWR_RESET         0x04u
#define HOST_CTRL_CMD_BRIDGE            0x05u
#define HOST_CTRL_CMD_IWR_FLASH         0x06u

#define HOST_IWR_RESET_NORMAL           0u
#define HOST_IWR_RESET_HOLD             1u
#define HOST_IWR_RESET_ROM_LOADER       2u

#define HOST_IWR_FLASH_SUB_BEGIN        1u
#define HOST_IWR_FLASH_SUB_CHUNK        2u
#define HOST_IWR_FLASH_SUB_COMMIT       3u

/* Incremental IEEE 802.3 CRC-32 callback (zlib convention: pass prev_crc=0UL to start,
 * returns finalized CRC so chained header+payload calls work with hardware GPCRC). */
typedef uint32_t (*host_frame_crc32_fn)(uint32_t prev_crc,
                                        const uint8_t *data,
                                        size_t len,
                                        void *user);

typedef struct {
    uint8_t        version;
    uint8_t        stream;
    uint16_t       seq;
    uint16_t       len;
    const uint8_t *payload;
} host_frame_t;

typedef struct {
    uint8_t            *payload_buf;
    uint16_t            payload_cap;
    host_frame_crc32_fn crc_fn;
    void               *crc_user;

    uint8_t             state;
    uint8_t             hdr[HOST_FRAME_HEADER_BYTES];
    uint8_t             hdr_pos;
    uint16_t            expected_len;
    uint16_t            payload_pos;
    uint8_t             crc_buf[HOST_FRAME_CRC_BYTES];
    uint8_t             crc_pos;

    /* Pending tail left after emitting an embedded frame during CRC resync */
    uint8_t             replay_active;
    uint16_t            replay_idx;
    uint16_t            replay_payload_end;
    uint8_t             replay_tail[8];
    uint8_t             replay_tail_idx;
    uint8_t             replay_tail_len;

    /* Per-stream sequence gap tracking (indexed 1..HOST_STREAM_MAX) */
    uint8_t             stream_seen[HOST_STREAM_MAX + 1u];
    uint16_t            last_seq[HOST_STREAM_MAX + 1u];
    uint32_t            seq_gaps[HOST_STREAM_MAX + 1u];
    uint32_t            seq_gaps_total;

    /* Diagnostic counters */
    uint32_t            frames_ok;
    uint32_t            crc_errors;
    uint32_t            len_errors;
    uint32_t            ver_errors;
    uint32_t            stream_errors;
    uint32_t            resync_bytes;

    /* Partial-frame idle timeout state (C2000 c3c1bc3 500 ms recovery) */
    uint32_t            rx_activity_ms;
    uint32_t            partial_timeouts;
    uint8_t             rx_activity_valid;
    uint8_t             pad_hf[3];
} host_frame_decoder_t;

#define HOST_FRAME_PARTIAL_TIMEOUT_MS 500UL

typedef struct {
    uint8_t        cmd;
    uint8_t        req_id;
    const uint8_t *body;
    uint16_t       body_len;
} host_ctrl_req_t;

typedef struct {
    uint8_t        cmd;
    uint8_t        req_id;
    uint8_t        status;
    const uint8_t *body;
    uint16_t       body_len;
} host_ctrl_reply_t;

/* Table-driven IEEE 802.3 CRC-32 (zlib crc32). */
uint32_t host_frame_crc32_update_sw(uint32_t prev_crc,
                                    const uint8_t *data,
                                    size_t len,
                                    void *user);
uint32_t host_frame_crc32(const uint8_t *data, size_t len);

/* Encode a host frame into caller-supplied buffer out[0..out_cap-1].
 * Returns 0 on success, < 0 on invalid arguments or insufficient capacity. */
int host_frame_encode(uint8_t *out,
                      size_t out_cap,
                      uint8_t stream,
                      uint16_t seq,
                      const uint8_t *payload,
                      uint16_t payload_len,
                      size_t *out_len);

int host_frame_encode_ex(uint8_t *out,
                         size_t out_cap,
                         uint8_t stream,
                         uint16_t seq,
                         const uint8_t *payload,
                         uint16_t payload_len,
                         host_frame_crc32_fn crc_fn,
                         void *crc_user,
                         size_t *out_len);

/* Streaming byte-at-a-time decoder (caller supplies payload_buf[0..payload_cap-1]). */
void host_frame_decoder_init(host_frame_decoder_t *dec,
                             uint8_t *payload_buf,
                             uint16_t payload_cap);
void host_frame_decoder_reset(host_frame_decoder_t *dec);
void host_frame_decoder_set_crc_hook(host_frame_decoder_t *dec,
                                     host_frame_crc32_fn crc_fn,
                                     void *crc_user);
void host_frame_decoder_note_activity(host_frame_decoder_t *dec, uint32_t now_ms);
uint8_t host_frame_decoder_check_timeout(host_frame_decoder_t *dec,
                                         uint32_t now_ms,
                                         uint32_t timeout_ms);

/* Feed one byte. Returns 1 if a valid frame was decoded into *out (out->payload points
 * into dec->payload_buf until the next feed/drain call), 0 if incomplete, < 0 on error. */
int host_frame_decoder_feed(host_frame_decoder_t *dec, uint8_t byte, host_frame_t *out);

/* Drain any additional embedded valid frame queued during CRC resync.
 * Returns 1 if a valid frame was emitted into *out, 0 otherwise, < 0 on error. */
int host_frame_decoder_drain(host_frame_decoder_t *dec, host_frame_t *out);

/* Control TLV helpers (stream 4). Returns 0 on success, < 0 on error. */
int host_ctrl_encode_req(uint8_t *out,
                         size_t out_cap,
                         uint8_t cmd,
                         uint8_t req_id,
                         const uint8_t *body,
                         uint16_t body_len,
                         uint16_t *out_len);

int host_ctrl_decode_req(const uint8_t *payload,
                         uint16_t payload_len,
                         host_ctrl_req_t *out);

int host_ctrl_encode_reply(uint8_t *out,
                           size_t out_cap,
                           uint8_t cmd,
                           uint8_t req_id,
                           uint8_t status,
                           const uint8_t *body,
                           uint16_t body_len,
                           uint16_t *out_len);

int host_ctrl_decode_reply(const uint8_t *payload,
                           uint16_t payload_len,
                           host_ctrl_reply_t *out);

#ifdef __cplusplus
}
#endif

#endif /* EFR32_HOST_FRAME_H */
