/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 20_datalink
 * File         : 20_datalink/efr32_uart_mux.h
 * Version      : 1.0
 *
 * Brief description:
 * Dual-protocol streaming data-link demux for optional wired J4 UART0 (GPIO43/44 <-> EFR32 PB02/03).
 * Concurrently decodes EFR32_Zigbee canonical sync_proto v2 (0xCA 0x5E, 32 B CRC-16) and
 * host_frame v1 (0xA5 0x5A, IEEE CRC-32, Streams 1..5) without modifying EFR32_Zigbee firmware.
 *
 * Strict C89, zero heap, caller-owned buffers.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#ifndef EXO_EFR32_UART_MUX_H
#define EXO_EFR32_UART_MUX_H

#include <stddef.h>
#include <stdint.h>

#include "00_common/host_frame.h"
#include "00_common/sync_proto.h"
#include "10_phy/bsp_s3h2_v12.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Bitmask returned by efr32_uart_mux_feed_byte() */
#define EFR32_MUX_EVT_NONE          0x00u
#define EFR32_MUX_EVT_SYNC_FRAME    0x01u
#define EFR32_MUX_EVT_HOST_FRAME    0x02u

/* Fixed static payload buffer size for host_frame RX (matches v1 control/telemetry/CLI needs) */
#define EFR32_MUX_HF_PAYLOAD_CAP    512u

typedef struct {
    efr32_sync_parser_t  sync_parser;
    host_frame_decoder_t hf_decoder;
    uint8_t              hf_payload_buf[EFR32_MUX_HF_PAYLOAD_CAP];

    uint16_t             tx_ctrl_seq;
    uint8_t              tx_req_id;
    uint8_t              pad0;

    uint32_t             rx_bytes;
    uint32_t             sync_frames_ok;
    uint32_t             hf_frames_ok;
    uint32_t             ping_replies_ok;
    uint32_t             version_replies_ok;
    uint32_t             last_rx_ms;
    uint8_t              has_rx;
    uint8_t              pad1[3];
} efr32_uart_mux_t;

typedef struct {
    efr32_sync_frame_t sync_frame;
    host_frame_t       host_frame;
} efr32_uart_mux_rx_t;

void efr32_uart_mux_init(efr32_uart_mux_t *mux);
void efr32_uart_mux_reset(efr32_uart_mux_t *mux);

/* Feed one byte from J4 UART0 RX. Returns bitmask of EFR32_MUX_EVT_*. */
uint8_t efr32_uart_mux_feed_byte(efr32_uart_mux_t *mux,
                                 uint8_t byte,
                                 uint32_t now_ms,
                                 efr32_uart_mux_rx_t *out);

/* Enforce 500 ms partial host_frame idle timeout recovery. Returns 1 if reset occurred. */
uint8_t efr32_uart_mux_tick(efr32_uart_mux_t *mux, uint32_t now_ms);

/* Inspect a decoded host_frame Stream 4 reply and increment ping/version counters if OK.
 * Returns 1 if reply was status OK for PING or GET_VERSION, 0 otherwise. */
uint8_t efr32_uart_mux_note_ctrl_reply(efr32_uart_mux_t *mux, const host_frame_t *hf);

/* Build a host_frame v1 Stream 4 PING request ready for UART0 TX. Returns 0 on success. */
int efr32_uart_mux_build_ping(efr32_uart_mux_t *mux,
                              const uint8_t *echo_body,
                              uint16_t echo_len,
                              uint8_t *out,
                              size_t out_cap,
                              size_t *out_len);

/* Build a host_frame v1 Stream 4 GET_VERSION request ready for UART0 TX. Returns 0 on success. */
int efr32_uart_mux_build_get_version(efr32_uart_mux_t *mux,
                                     uint8_t *out,
                                     size_t out_cap,
                                     size_t *out_len);

#ifdef __cplusplus
}
#endif

#endif /* EXO_EFR32_UART_MUX_H */
