/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 20_datalink
 * File         : 20_datalink/usb_host_link.c
 * Version      : 0.3.0
 *
 * Brief description:
 * Strict-C89 multiplexed USB2 host_frame v1 engine (Streams 1..5, auto-detect dual mode,
 * strict priority TX scheduler, zero heap).
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#include "20_datalink/usb_host_link.h"

#include <stddef.h>
#include <string.h>

static void copy_zstr(char *dst, size_t cap, const char *src)
{
    size_t i = 0u;

    if ((dst == NULL) || (cap == 0u)) {
        return;
    }
    if (src != NULL) {
        while ((i + 1u < cap) && (src[i] != '\0')) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

static void wr_u16_le(uint8_t *dst, uint16_t v)
{
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8u) & 0xFFu);
}

static uint16_t rd_u16_le(const uint8_t *src)
{
    return (uint16_t)((uint16_t)src[0] | ((uint16_t)src[1] << 8u));
}

static uint8_t queue_ctrl_reply(usb_host_link_t *ctx,
                                uint8_t          cmd,
                                uint8_t          req_id,
                                uint8_t          status,
                                const uint8_t   *body,
                                uint16_t         body_len,
                                uint8_t          post_action)
{
    usb_link_ctrl_slot_t *slot = NULL;
    uint16_t out_len = 0u;

    if (ctx->ctrl_count >= USB_LINK_CTRL_DEPTH) {
        ctx->tx_drops_ctrl++;
        return 0u;
    }
    slot = &ctx->ctrl_q[ctx->ctrl_tail];
    if (host_ctrl_encode_reply(slot->data, sizeof(slot->data), cmd, req_id, status,
                               body, body_len, &out_len) != 0) {
        ctx->tx_drops_ctrl++;
        return 0u;
    }
    slot->len = out_len;
    slot->post_action = post_action;
    ctx->ctrl_tail = (uint8_t)((ctx->ctrl_tail + 1u) % USB_LINK_CTRL_DEPTH);
    ctx->ctrl_count++;
    return 1u;
}

static void handle_control_frame(usb_host_link_t *ctx, const host_frame_t *f)
{
    host_ctrl_req_t req;
    uint8_t reply_body[USB_LINK_CTRL_SLOT_MAX - HOST_CTRL_REPLY_HDR_BYTES];
    uint16_t reply_len = 0u;
    uint8_t status = HOST_CTRL_STATUS_UNKNOWN_CMD;
    uint8_t post_action = USB_LINK_POST_NONE;

    if (host_ctrl_decode_req(f->payload, f->len, &req) != 0) {
        return;
    }

    if (req.cmd == HOST_CTRL_CMD_PING) {
        uint16_t echo_len = req.body_len;
        if (echo_len > sizeof(reply_body)) {
            echo_len = (uint16_t)sizeof(reply_body);
        }
        (void)queue_ctrl_reply(ctx, req.cmd, req.req_id, HOST_CTRL_STATUS_OK,
                               req.body, echo_len, USB_LINK_POST_NONE);
        return;
    }

    if (req.cmd == HOST_CTRL_CMD_GET_VERSION) {
        size_t fw_len = strlen(ESP32_ROUTER_FW_VER_STR) + 1u;
        size_t rcp_len = strlen(ctx->rcp_version) + 1u;
        size_t pos = 0u;

        if ((fw_len + rcp_len + 5u) <= sizeof(reply_body)) {
            (void)memcpy(&reply_body[pos], ESP32_ROUTER_FW_VER_STR, fw_len);
            pos += fw_len;
            (void)memcpy(&reply_body[pos], ctx->rcp_version, rcp_len);
            pos += rcp_len;
            reply_body[pos++] = (uint8_t)HOST_FRAME_VERSION;
            wr_u16_le(&reply_body[pos], (uint16_t)ESP32_ROUTER_BOARD_ID_DEFAULT);
            pos += 2u;
            wr_u16_le(&reply_body[pos], (uint16_t)ESP32_ROUTER_FW_VER_PACKED);
            pos += 2u;
            (void)queue_ctrl_reply(ctx, req.cmd, req.req_id, HOST_CTRL_STATUS_OK,
                                   reply_body, (uint16_t)pos, USB_LINK_POST_NONE);
        } else {
            (void)queue_ctrl_reply(ctx, req.cmd, req.req_id, HOST_CTRL_STATUS_BAD_ARGS,
                                   NULL, 0u, USB_LINK_POST_NONE);
        }
        return;
    }

    if (req.cmd == HOST_CTRL_CMD_SET_RELAY_MASK) {
        if (req.body_len != 2u) {
            (void)queue_ctrl_reply(ctx, req.cmd, req.req_id, HOST_CTRL_STATUS_BAD_ARGS,
                                   NULL, 0u, USB_LINK_POST_NONE);
            return;
        }
        ctx->relay_mask = rd_u16_le(req.body);
        (void)queue_ctrl_reply(ctx, req.cmd, req.req_id, HOST_CTRL_STATUS_OK,
                               req.body, 2u, USB_LINK_POST_NONE);
        return;
    }

    if (req.cmd == USB_CTRL_CMD_EXIT_FRAMED) {
        (void)queue_ctrl_reply(ctx, req.cmd, req.req_id, HOST_CTRL_STATUS_OK,
                               NULL, 0u, USB_LINK_POST_EXIT_FRAMED);
        return;
    }

    if (ctx->cb.on_ctrl_cmd != NULL) {
        status = ctx->cb.on_ctrl_cmd(req.cmd,
                                     req.body,
                                     req.body_len,
                                     reply_body,
                                     (uint16_t)sizeof(reply_body),
                                     &reply_len,
                                     &post_action,
                                     ctx->cb.user);
        if (reply_len > sizeof(reply_body)) {
            reply_len = (uint16_t)sizeof(reply_body);
        }
    }
    (void)queue_ctrl_reply(ctx, req.cmd, req.req_id, status,
                           (reply_len > 0u) ? reply_body : NULL,
                           reply_len,
                           post_action);
}

static void dispatch_rx_frame(usb_host_link_t *ctx, const host_frame_t *f)
{
    ctx->rx_frames_ok++;
    if (ctx->framed_active == 0u) {
        ctx->framed_active = 1u;
        if (ctx->cb.on_mode_change != NULL) {
            ctx->cb.on_mode_change(1u, ctx->cb.user);
        }
    }
    if (f->stream == HOST_STREAM_CONTROL) {
        handle_control_frame(ctx, f);
    } else if (f->stream == HOST_STREAM_CLI) {
        if (ctx->cb.on_cli_rx != NULL) {
            ctx->cb.on_cli_rx(f->payload, f->len, ctx->cb.user);
        }
    }
}

void usb_host_link_init(usb_host_link_t *ctx, const usb_host_link_cb_t *cb)
{
    if (ctx == NULL) {
        return;
    }
    (void)memset(ctx, 0, sizeof(*ctx));
    if (cb != NULL) {
        ctx->cb = *cb;
    }
    ctx->relay_mask = (uint16_t)USB_RELAY_MASK_DEFAULT;
    copy_zstr(ctx->rcp_version, sizeof(ctx->rcp_version), "unknown");
    host_frame_decoder_init(&ctx->rx_dec, ctx->rx_payload_buf, (uint16_t)sizeof(ctx->rx_payload_buf));
}

void usb_host_link_set_rcp_version(usb_host_link_t *ctx, const char *rcp_ver)
{
    if (ctx == NULL) {
        return;
    }
    copy_zstr(ctx->rcp_version, sizeof(ctx->rcp_version), (rcp_ver != NULL) ? rcp_ver : "unknown");
}

void usb_host_link_feed_byte(usb_host_link_t *ctx, uint8_t byte, uint32_t now_ms)
{
    host_frame_t f;
    int rc = 0;

    if (ctx == NULL) {
        return;
    }
    host_frame_decoder_note_activity(&ctx->rx_dec, now_ms);
    rc = host_frame_decoder_feed(&ctx->rx_dec, byte, &f);
    if (rc == 1) {
        dispatch_rx_frame(ctx, &f);
        while (host_frame_decoder_drain(&ctx->rx_dec, &f) == 1) {
            dispatch_rx_frame(ctx, &f);
        }
        return;
    }
    if ((ctx->framed_active == 0u) && (ctx->cb.on_ascii_byte != NULL)) {
        /* Suppress raw echo of sync header prefix while checking for a framed packet. */
        if ((byte != HOST_FRAME_SYNC0) && (ctx->rx_dec.state == 0u)) {
            ctx->cb.on_ascii_byte(byte, ctx->cb.user);
        }
    }
}

uint8_t usb_host_link_tick(usb_host_link_t *ctx, uint32_t now_ms)
{
    if (ctx == NULL) {
        return 0u;
    }
    return host_frame_decoder_check_timeout(&ctx->rx_dec, now_ms, HOST_FRAME_PARTIAL_TIMEOUT_MS);
}

uint8_t usb_host_link_push_cli(usb_host_link_t *ctx, const uint8_t *data, size_t len)
{
    size_t i = 0u;

    if ((ctx == NULL) || (data == NULL) || (len == 0u) || (ctx->framed_active == 0u)) {
        return 0u;
    }
    if ((size_t)(USB_LINK_CLI_TX_BUF - ctx->cli_count) < len) {
        ctx->tx_drops_cli++;
        return 0u;
    }
    for (i = 0u; i < len; i++) {
        ctx->cli_tx[ctx->cli_tail] = data[i];
        ctx->cli_tail = (uint16_t)((ctx->cli_tail + 1u) % USB_LINK_CLI_TX_BUF);
        ctx->cli_count++;
    }
    return 1u;
}

uint8_t usb_host_link_push_relay(usb_host_link_t *ctx, const uint8_t *data, uint16_t len)
{
    usb_link_relay_slot_t *slot = NULL;

    if ((ctx == NULL) || (data == NULL) || (len == 0u) ||
        (len > USB_LINK_RELAY_SLOT_MAX) || (ctx->framed_active == 0u)) {
        return 0u;
    }
    if ((ctx->relay_mask & (USB_RELAY_BIT_ZIGBEE_SYNC | USB_RELAY_BIT_J4_UART)) == 0u) {
        return 0u;
    }
    /* Drop-oldest policy so slow PC host never stalls Zigbee sensing. */
    if (ctx->relay_count >= USB_LINK_RELAY_DEPTH) {
        ctx->relay_head = (uint8_t)((ctx->relay_head + 1u) % USB_LINK_RELAY_DEPTH);
        ctx->relay_count--;
        ctx->tx_drops_relay++;
    }
    slot = &ctx->relay_q[ctx->relay_tail];
    slot->len = len;
    (void)memcpy(slot->data, data, len);
    ctx->relay_tail = (uint8_t)((ctx->relay_tail + 1u) % USB_LINK_RELAY_DEPTH);
    ctx->relay_count++;
    return 1u;
}

uint8_t usb_host_link_push_telemetry(usb_host_link_t *ctx, const char *json, uint16_t len)
{
    if ((ctx == NULL) || (json == NULL) || (len == 0u) ||
        (len > USB_LINK_TELEM_MAX) || (ctx->framed_active == 0u)) {
        return 0u;
    }
    if ((ctx->relay_mask & USB_RELAY_BIT_TELEMETRY) == 0u) {
        return 0u;
    }
    (void)memcpy(ctx->telem_buf, json, len);
    ctx->telem_len = len;
    ctx->telem_pending = 1u;
    return 1u;
}

uint8_t usb_host_link_push_log(usb_host_link_t *ctx, const char *line, uint16_t len)
{
    usb_link_log_slot_t *slot = NULL;
    uint16_t copy_len = len;

    if ((ctx == NULL) || (line == NULL) || (len == 0u) || (ctx->framed_active == 0u)) {
        return 0u;
    }
    if ((ctx->relay_mask & USB_RELAY_BIT_LOGS) == 0u) {
        return 0u;
    }
    if (copy_len > USB_LINK_LOG_SLOT_MAX) {
        copy_len = USB_LINK_LOG_SLOT_MAX;
    }
    if (ctx->log_count >= USB_LINK_LOG_DEPTH) {
        ctx->log_head = (uint8_t)((ctx->log_head + 1u) % USB_LINK_LOG_DEPTH);
        ctx->log_count--;
        ctx->tx_drops_log++;
    }
    slot = &ctx->log_q[ctx->log_tail];
    slot->len = copy_len;
    (void)memcpy(slot->data, line, copy_len);
    ctx->log_tail = (uint8_t)((ctx->log_tail + 1u) % USB_LINK_LOG_DEPTH);
    ctx->log_count++;
    return 1u;
}

static uint8_t stage_next_tx_frame(usb_host_link_t *ctx)
{
    size_t out_len = 0u;

    /* Priority 1: Control reply (Stream 4) */
    if (ctx->ctrl_count > 0u) {
        usb_link_ctrl_slot_t *s = &ctx->ctrl_q[ctx->ctrl_head];
        uint16_t seq = ctx->tx_seq[HOST_STREAM_CONTROL]++;

        if (host_frame_encode(ctx->tx_buf, sizeof(ctx->tx_buf),
                              HOST_STREAM_CONTROL, seq, s->data, s->len, &out_len) == 0) {
            ctx->tx_len = out_len;
            ctx->tx_off = 0u;
            ctx->tx_post_action = s->post_action;
        }
        ctx->ctrl_head = (uint8_t)((ctx->ctrl_head + 1u) % USB_LINK_CTRL_DEPTH);
        ctx->ctrl_count--;
        return (ctx->tx_len > 0u) ? 1u : 0u;
    }

    /* Priority 2: CLI output (Stream 2) */
    if (ctx->cli_count > 0u) {
        uint8_t chunk[USB_LINK_CLI_CHUNK_MAX];
        uint16_t n = (ctx->cli_count > USB_LINK_CLI_CHUNK_MAX) ? USB_LINK_CLI_CHUNK_MAX : ctx->cli_count;
        uint16_t i = 0u;
        uint16_t seq = ctx->tx_seq[HOST_STREAM_CLI]++;

        for (i = 0u; i < n; i++) {
            chunk[i] = ctx->cli_tx[ctx->cli_head];
            ctx->cli_head = (uint16_t)((ctx->cli_head + 1u) % USB_LINK_CLI_TX_BUF);
            ctx->cli_count--;
        }
        if (host_frame_encode(ctx->tx_buf, sizeof(ctx->tx_buf),
                              HOST_STREAM_CLI, seq, chunk, n, &out_len) == 0) {
            ctx->tx_len = out_len;
            ctx->tx_off = 0u;
            ctx->tx_post_action = USB_LINK_POST_NONE;
            return 1u;
        }
        return 0u;
    }

    /* Priority 3: Relay (Stream 1) */
    if (ctx->relay_count > 0u) {
        usb_link_relay_slot_t *s = &ctx->relay_q[ctx->relay_head];
        uint16_t seq = ctx->tx_seq[HOST_STREAM_RELAY]++;

        if (host_frame_encode(ctx->tx_buf, sizeof(ctx->tx_buf),
                              HOST_STREAM_RELAY, seq, s->data, s->len, &out_len) == 0) {
            ctx->tx_len = out_len;
            ctx->tx_off = 0u;
            ctx->tx_post_action = USB_LINK_POST_NONE;
        }
        ctx->relay_head = (uint8_t)((ctx->relay_head + 1u) % USB_LINK_RELAY_DEPTH);
        ctx->relay_count--;
        return (ctx->tx_len > 0u) ? 1u : 0u;
    }

    /* Priority 4: Telemetry latest-wins (Stream 3) */
    if (ctx->telem_pending != 0u) {
        uint16_t seq = ctx->tx_seq[HOST_STREAM_TELEMETRY]++;

        ctx->telem_pending = 0u;
        if (host_frame_encode(ctx->tx_buf, sizeof(ctx->tx_buf),
                              HOST_STREAM_TELEMETRY, seq, ctx->telem_buf, ctx->telem_len, &out_len) == 0) {
            ctx->tx_len = out_len;
            ctx->tx_off = 0u;
            ctx->tx_post_action = USB_LINK_POST_NONE;
            return 1u;
        }
        return 0u;
    }

    /* Priority 5: Log (Stream 5) */
    if (ctx->log_count > 0u) {
        usb_link_log_slot_t *s = &ctx->log_q[ctx->log_head];
        uint16_t seq = ctx->tx_seq[HOST_STREAM_LOG]++;

        if (host_frame_encode(ctx->tx_buf, sizeof(ctx->tx_buf),
                              HOST_STREAM_LOG, seq, s->data, s->len, &out_len) == 0) {
            ctx->tx_len = out_len;
            ctx->tx_off = 0u;
            ctx->tx_post_action = USB_LINK_POST_NONE;
        }
        ctx->log_head = (uint8_t)((ctx->log_head + 1u) % USB_LINK_LOG_DEPTH);
        ctx->log_count--;
        return (ctx->tx_len > 0u) ? 1u : 0u;
    }

    return 0u;
}

size_t usb_host_link_poll_tx(usb_host_link_t *ctx, size_t max_bytes)
{
    size_t sent_total = 0u;

    if ((ctx == NULL) || (ctx->cb.write_fn == NULL) || (max_bytes == 0u)) {
        return 0u;
    }

    while (sent_total < max_bytes) {
        size_t avail = 0u;
        size_t chunk = 0u;
        size_t wrote = 0u;

        if (ctx->tx_off >= ctx->tx_len) {
            ctx->tx_len = 0u;
            ctx->tx_off = 0u;
            if (stage_next_tx_frame(ctx) == 0u) {
                break;
            }
        }
        avail = ctx->tx_len - ctx->tx_off;
        chunk = ((max_bytes - sent_total) < avail) ? (max_bytes - sent_total) : avail;
        wrote = ctx->cb.write_fn(&ctx->tx_buf[ctx->tx_off], chunk, ctx->cb.user);
        if (wrote == 0u) {
            break;
        }
        ctx->tx_off += wrote;
        sent_total += wrote;

        if (ctx->tx_off >= ctx->tx_len) {
            uint8_t post = ctx->tx_post_action;

            ctx->tx_frames_ok++;
            ctx->tx_len = 0u;
            ctx->tx_off = 0u;
            ctx->tx_post_action = USB_LINK_POST_NONE;

            if (post == USB_LINK_POST_EXIT_FRAMED) {
                ctx->framed_active = 0u;
                ctx->ctrl_count = 0u;
                ctx->ctrl_head = 0u;
                ctx->ctrl_tail = 0u;
                ctx->cli_count = 0u;
                ctx->cli_head = 0u;
                ctx->cli_tail = 0u;
                ctx->relay_count = 0u;
                ctx->relay_head = 0u;
                ctx->relay_tail = 0u;
                ctx->telem_pending = 0u;
                ctx->log_count = 0u;
                ctx->log_head = 0u;
                ctx->log_tail = 0u;
                if (ctx->cb.on_mode_change != NULL) {
                    ctx->cb.on_mode_change(0u, ctx->cb.user);
                }
                break;
            } else if ((post != USB_LINK_POST_NONE) && (ctx->cb.on_post_tx != NULL)) {
                ctx->cb.on_post_tx(post, ctx->cb.user);
                break;
            }
        }
    }
    return sent_total;
}
