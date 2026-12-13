/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 60_presentation
 * File         : 60_presentation/ws_json_codec.h
 * Version      : 1.0
 *
 * Brief description:
 * Strict-C89, zero-heap presentation codec bridging zcl_efr32_snapshot_t to EFR32_Flutter's
 * VitalsReading.fromJson() WebSocket JSON contract and handling bidirectional control messages
 * (flash_zone.push / flash_zone.pull / ir.* / plug.*) matching EFR32_HOST/tools/vitals_ws_bridge.py.
 *
 * Uses fixed-point decimal formatting (compatible with ESP-IDF CONFIG_NEWLIB_NANO_FORMAT=y).
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#ifndef EXO_WS_JSON_CODEC_H
#define EXO_WS_JSON_CODEC_H

#include <stddef.h>
#include <stdint.h>

#include "30_network/zcl_efr32.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WS_CODEC_MAX_ROOM_ID       32u
#define WS_CODEC_MAX_DEVICE_ID     32u
#define WS_CODEC_MAX_CMD_NAME      32u
#define WS_CODEC_MAX_ZONES         12u
#define WS_CODEC_MAX_ROOMS         4u

typedef struct {
    char     room_id[WS_CODEC_MAX_ROOM_ID];
    uint8_t  valid;
    uint8_t  preset_id;
    uint8_t  zone_count;
    uint8_t  room_flags;
    uint16_t width_cm;
    uint16_t depth_cm;
    int16_t  mount_x_cm;
    uint16_t pad0;
} ws_room_layout_meta_t;

typedef struct {
    ws_room_layout_meta_t rooms[WS_CODEC_MAX_ROOMS];
    uint32_t              tx_vitals_frames;
    uint32_t              rx_ctrl_cmds;
    uint32_t              hub_cmds_ok;
    uint32_t              zone_pushes_ok;
    uint32_t              format_errors;
} ws_codec_state_t;

void ws_codec_init(ws_codec_state_t *ctx);

/* Format one fail-closed zcl_efr32_snapshot_t into a NUL-terminated JSON object matching
 * EFR32_Flutter VitalsReading.fromJson(). Returns bytes written (excluding NUL), or 0 on error. */
size_t ws_codec_format_vitals_json(ws_codec_state_t *ctx,
                                   const zcl_efr32_snapshot_t *snap,
                                   char *out,
                                   size_t out_cap);

/* Process one incoming EFR32_Flutter JSON command (flash_zone.push, flash_zone.pull, ir.*, plug.*).
 * Writes a NUL-terminated JSON reply into reply_out and returns reply length (> 0) if a reply
 * should be transmitted, or 0 if the message was unrecognized/ignored. */
size_t ws_codec_handle_client_json(ws_codec_state_t *ctx,
                                   const char *in_json,
                                   size_t in_len,
                                   char *reply_out,
                                   size_t reply_cap);

#ifdef __cplusplus
}
#endif

#endif /* EXO_WS_JSON_CODEC_H */
