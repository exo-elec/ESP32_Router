/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 20_datalink
 * File         : 20_datalink/efr32_uart_mux.c
 * Version      : 1.0
 *
 * Brief description:
 * Dual-protocol streaming data-link demux and bench control probe builder for EFR32_Zigbee UART0.
 * Strict C89, zero heap.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#include "20_datalink/efr32_uart_mux.h"

#include <string.h>

void efr32_uart_mux_init(efr32_uart_mux_t *mux)
{
    if (mux == NULL) {
        return;
    }
    memset(mux, 0, sizeof(*mux));
    efr32_sync_parser_init(&mux->sync_parser);
    host_frame_decoder_init(&mux->hf_decoder,
                            mux->hf_payload_buf,
                            (uint16_t)EFR32_MUX_HF_PAYLOAD_CAP);
}

void efr32_uart_mux_reset(efr32_uart_mux_t *mux)
{
    if (mux == NULL) {
        return;
    }
    efr32_sync_parser_init(&mux->sync_parser);
    host_frame_decoder_reset(&mux->hf_decoder);
}

uint8_t efr32_uart_mux_feed_byte(efr32_uart_mux_t *mux,
                                 uint8_t byte,
                                 uint32_t now_ms,
                                 efr32_uart_mux_rx_t *out)
{
    uint8_t evt;
    int s_res;
    int h_res;

    if ((mux == NULL) || (out == NULL)) {
        return EFR32_MUX_EVT_NONE;
    }

    evt = EFR32_MUX_EVT_NONE;
    mux->rx_bytes++;
    mux->last_rx_ms = now_ms;
    mux->has_rx = 1u;

    host_frame_decoder_note_activity(&mux->hf_decoder, now_ms);

    s_res = efr32_sync_parser_feed(&mux->sync_parser, byte, &out->sync_frame);
    if (s_res > 0) {
        mux->sync_frames_ok++;
        evt |= EFR32_MUX_EVT_SYNC_FRAME;
    }

    h_res = host_frame_decoder_feed(&mux->hf_decoder, byte, &out->host_frame);
    if (h_res > 0) {
        mux->hf_frames_ok++;
        (void)efr32_uart_mux_note_ctrl_reply(mux, &out->host_frame);
        evt |= EFR32_MUX_EVT_HOST_FRAME;
    }

    return evt;
}

uint8_t efr32_uart_mux_tick(efr32_uart_mux_t *mux, uint32_t now_ms)
{
    if (mux == NULL) {
        return 0u;
    }
    return host_frame_decoder_check_timeout(&mux->hf_decoder,
                                            now_ms,
                                            HOST_FRAME_PARTIAL_TIMEOUT_MS);
}

uint8_t efr32_uart_mux_note_ctrl_reply(efr32_uart_mux_t *mux, const host_frame_t *hf)
{
    host_ctrl_reply_t rep;
    uint8_t cmd_base;

    if ((mux == NULL) || (hf == NULL)) {
        return 0u;
    }
    if (hf->stream != HOST_STREAM_CONTROL) {
        return 0u;
    }
    if (host_ctrl_decode_reply(hf->payload, hf->len, &rep) != 0) {
        return 0u;
    }
    if (rep.status != HOST_CTRL_STATUS_OK) {
        return 0u;
    }
    cmd_base = (uint8_t)(rep.cmd & (uint8_t)(~HOST_CTRL_REPLY_FLAG));
    if (cmd_base == HOST_CTRL_CMD_PING) {
        mux->ping_replies_ok++;
        return 1u;
    }
    if (cmd_base == HOST_CTRL_CMD_GET_VERSION) {
        mux->version_replies_ok++;
        return 1u;
    }
    return 0u;
}

int efr32_uart_mux_build_ping(efr32_uart_mux_t *mux,
                              const uint8_t *echo_body,
                              uint16_t echo_len,
                              uint8_t *out,
                              size_t out_cap,
                              size_t *out_len)
{
    uint8_t payload[64];
    uint16_t payload_len;
    int rc;

    if ((mux == NULL) || (out == NULL) || (out_len == NULL)) {
        return -1;
    }
    if (echo_len > 60u) {
        return -1;
    }

    mux->tx_req_id++;
    mux->tx_ctrl_seq++;
    rc = host_ctrl_encode_req(payload,
                              sizeof(payload),
                              HOST_CTRL_CMD_PING,
                              mux->tx_req_id,
                              echo_body,
                              echo_len,
                              &payload_len);
    if (rc != 0) {
        return rc;
    }

    return host_frame_encode(out,
                             out_cap,
                             HOST_STREAM_CONTROL,
                             mux->tx_ctrl_seq,
                             payload,
                             payload_len,
                             out_len);
}

int efr32_uart_mux_build_get_version(efr32_uart_mux_t *mux,
                                     uint8_t *out,
                                     size_t out_cap,
                                     size_t *out_len)
{
    uint8_t payload[8];
    uint16_t payload_len;
    int rc;

    if ((mux == NULL) || (out == NULL) || (out_len == NULL)) {
        return -1;
    }

    mux->tx_req_id++;
    mux->tx_ctrl_seq++;
    rc = host_ctrl_encode_req(payload,
                              sizeof(payload),
                              HOST_CTRL_CMD_GET_VERSION,
                              mux->tx_req_id,
                              NULL,
                              0u,
                              &payload_len);
    if (rc != 0) {
        return rc;
    }

    return host_frame_encode(out,
                             out_cap,
                             HOST_STREAM_CONTROL,
                             mux->tx_ctrl_seq,
                             payload,
                             payload_len,
                             out_len);
}
