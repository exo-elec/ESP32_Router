/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 20_datalink
 * File         : 20_datalink/usb_host_link.h
 * Version      : 0.3.0
 *
 * Brief description:
 * Single-port multiplexed USB2 protocol engine reusing canonical EFR32_Zigbee host_frame v1
 * (0xA5 0x5A, IEEE CRC-32, Streams 1..5) with zero-breakage ASCII console auto-detect and
 * strict-priority non-blocking TX scheduling (modeled on EFR32_Zigbee gateway_link.h and
 * C2000_RADAR scia_host.h):
 *
 *   Priority 1: Stream 4 (HOST_STREAM_CONTROL)   -- binary TLV RPC (PING, GET_VERSION,
 *                                                   SET_RELAY_MASK, Router 0x10..0x1F)
 *   Priority 2: Stream 2 (HOST_STREAM_CLI)       -- CRC-protected bidirectional exo-gw> CLI
 *   Priority 3: Stream 1 (HOST_STREAM_RELAY)     -- drop-oldest 32 B sync_proto v2 Zigbee vitals
 *                                                   (or J4 UART0 EFR32 passthrough)
 *   Priority 4: Stream 3 (HOST_STREAM_TELEMETRY) -- latest-wins 1 Hz Router + Zigbee JSON snapshot
 *   Priority 5: Stream 5 (HOST_STREAM_LOG)       -- drop-oldest ESP_LOG stream (zero RPC garbling)
 *
 * Strict C89, zero heap, SDK-free.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#ifndef EXO_S3H2_USB_HOST_LINK_H
#define EXO_S3H2_USB_HOST_LINK_H

#include <stddef.h>
#include <stdint.h>

#include "00_common/fw_version.h"
#include "00_common/host_frame.h"
#include "00_common/sync_proto.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Router Stream 4 Control TLV command IDs (0x01..0x03 shared verbatim with EFR32_Zigbee;
 * 0x10..0x1F reserved for ESP32_Router -- disjoint from EFR32 0x04..0x06, never renumbered). */
#define USB_CTRL_CMD_GET_INFO         0x10u /* reply: gw_persist_format_info_json UTF-8 */
#define USB_CTRL_CMD_GET_DIAG         0x11u /* reply: gw_persist_format_diag_json UTF-8 */
#define USB_CTRL_CMD_CLEAR_DTC        0x12u /* req: empty; clears latched DTCs & commits NVS */
#define USB_CTRL_CMD_GET_DEBUG        0x13u /* reply: gw_persist_format_debug_json UTF-8 */
#define USB_CTRL_CMD_SYNC_UTC         0x14u /* req: u32 LE unix_utc_s (Auto-FTIME) */
#define USB_CTRL_CMD_PERMIT_JOIN      0x15u /* req: optional u8 seconds (default 180) */
#define USB_CTRL_CMD_TEST_START       0x16u /* req: u8 mode (0=rf, 1=hil) */
#define USB_CTRL_CMD_TEST_REPORT      0x17u /* reply: efr32_test_harness_format_json UTF-8 */
#define USB_CTRL_CMD_WIFI_CONNECT     0x18u /* req: ssid\0password\0 (RAM only) */
#define USB_CTRL_CMD_CLEAN_REBOOT     0x19u /* marks clean_shutdown & reboots after reply TX */
#define USB_CTRL_CMD_GET_NET          0x1Au /* reply: JSON array of eth/sta IPv4 interfaces */
#define USB_CTRL_CMD_GET_ZCL          0x1Bu /* reply: EFR32_Flutter VitalsReading JSON snapshot */
#define USB_CTRL_CMD_PLUG_ONOFF       0x1Cu /* req: [short_lo, short_hi, ep, onoff(0|1|2)] */
#define USB_CTRL_CMD_GET_MESH         0x1Du /* reply: zb_mesh_format_json UTF-8 (roster + LQI + RTT) */
#define USB_CTRL_CMD_MESH_SCAN        0x1Eu /* req: empty or [short_lo, short_hi]; ZDO LQI + RF ping */
#define USB_CTRL_CMD_EXIT_FRAMED      0x1Fu /* sends OK then returns USB2 to plain ASCII CLI */
#define USB_CTRL_CMD_GET_RULES        0x20u /* reply: edge_rules_format_json UTF-8 */
#define USB_CTRL_CMD_SET_RULE         0x21u /* req: [op(0=del,1=add,2=en,3=dis), id, trig, sh_lo, sh_hi, ep, act, cd_s] */
#define USB_CTRL_CMD_GET_LAN_PLUGS    0x22u /* reply: lan_plug_format_json UTF-8 (configured + discovered Wi-Fi plugs) */
#define USB_CTRL_CMD_SET_LAN_PLUG     0x23u /* req: UTF-8 pipe cmd (add|..., del|id, cmd|id|act) */
#define USB_CTRL_CMD_LAN_PLUG_SCAN    0x24u /* req: empty; triggers UDP 6666/6667 + mDNS _ewelink/_shelly scan */
#define USB_CTRL_CMD_GET_AWS          0x25u /* reply: aws_iot_format_status_json UTF-8 (device_id, mdns, AWS status) */
#define USB_CTRL_CMD_SET_AWS          0x26u /* req: UTF-8 pipe cmd (cfg|endpoint|port|en, pem|ca/cert/key|<PEM>) */
#define USB_CTRL_CMD_BLE_SETUP        0x27u /* req: empty(get) or [0|1](adv off/on); reply: ble_setup_format_info_json */

/* SET_RELAY_MASK (0x03) subscription bitmask (u16 LE). */
#define USB_RELAY_BIT_ZIGBEE_SYNC     0x0001u /* Stream 1: 32 B sync_proto v2 from Zigbee ZCL */
#define USB_RELAY_BIT_TELEMETRY       0x0002u /* Stream 3: 1 Hz Router+Zigbee JSON status */
#define USB_RELAY_BIT_LOGS            0x0004u /* Stream 5: ESP_LOG lines */
#define USB_RELAY_BIT_J4_UART         0x0008u /* Stream 1: raw J4 UART0 EFR32 frames */
#define USB_RELAY_MASK_DEFAULT        (USB_RELAY_BIT_ZIGBEE_SYNC | USB_RELAY_BIT_TELEMETRY | USB_RELAY_BIT_LOGS)

/* Queue & buffer sizes (static zero-heap). */
#define USB_LINK_RX_PAYLOAD_MAX       1024u
#define USB_LINK_CTRL_DEPTH           4u
#define USB_LINK_CTRL_SLOT_MAX        2048u
#define USB_LINK_CLI_TX_BUF           512u
#define USB_LINK_CLI_CHUNK_MAX        256u
#define USB_LINK_RELAY_DEPTH          8u
#define USB_LINK_RELAY_SLOT_MAX       64u
#define USB_LINK_TELEM_MAX            640u
#define USB_LINK_LOG_DEPTH            8u
#define USB_LINK_LOG_SLOT_MAX         192u
#define USB_LINK_TX_FRAME_MAX         (USB_LINK_CTRL_SLOT_MAX + HOST_FRAME_OVERHEAD_BYTES)

/* Post-TX action flags attached to queued Control replies (mirrors EFR32 is_bridge_reply). */
#define USB_LINK_POST_NONE            0u
#define USB_LINK_POST_EXIT_FRAMED     1u
#define USB_LINK_POST_CLEAN_REBOOT    2u

/* Callbacks supplied by the platform adapter (USB-Serial-JTAG or unit test harness). */
typedef size_t (*usb_link_write_fn)(const uint8_t *data, size_t len, void *user);
typedef void   (*usb_link_mode_cb)(uint8_t framed_active, void *user);
typedef void   (*usb_link_ascii_cb)(uint8_t byte, void *user);
typedef void   (*usb_link_cli_cb)(const uint8_t *data, uint16_t len, void *user);
typedef void   (*usb_link_post_tx_cb)(uint8_t action, void *user);

/* Router-specific Stream 4 RPC callback (handles 0x10..0x1E).
 * Returns HOST_CTRL_STATUS_* and writes optional reply body into reply_body[0..reply_cap-1]. */
typedef uint8_t (*usb_link_ctrl_cb)(uint8_t        cmd,
                                    const uint8_t *body,
                                    uint16_t       body_len,
                                    uint8_t       *reply_body,
                                    uint16_t       reply_cap,
                                    uint16_t      *out_reply_len,
                                    uint8_t       *out_post_action,
                                    void          *user);

typedef struct {
    usb_link_write_fn   write_fn;
    usb_link_mode_cb    on_mode_change;
    usb_link_ascii_cb   on_ascii_byte;
    usb_link_cli_cb     on_cli_rx;
    usb_link_ctrl_cb    on_ctrl_cmd;
    usb_link_post_tx_cb on_post_tx;
    void               *user;
} usb_host_link_cb_t;

typedef struct {
    uint16_t len;
    uint8_t  post_action;
    uint8_t  pad;
    uint8_t  data[USB_LINK_CTRL_SLOT_MAX];
} usb_link_ctrl_slot_t;

typedef struct {
    uint16_t len;
    uint8_t  data[USB_LINK_RELAY_SLOT_MAX];
} usb_link_relay_slot_t;

typedef struct {
    uint16_t len;
    uint8_t  data[USB_LINK_LOG_SLOT_MAX];
} usb_link_log_slot_t;

typedef struct {
    usb_host_link_cb_t     cb;
    host_frame_decoder_t   rx_dec;
    uint8_t                rx_payload_buf[USB_LINK_RX_PAYLOAD_MAX];
    char                   rcp_version[80];

    uint8_t                framed_active;
    uint8_t                pad0;
    uint16_t               relay_mask;
    uint16_t               tx_seq[HOST_STREAM_MAX + 1u];

    /* Priority 1: Control reply FIFO */
    usb_link_ctrl_slot_t   ctrl_q[USB_LINK_CTRL_DEPTH];
    uint8_t                ctrl_head;
    uint8_t                ctrl_tail;
    uint8_t                ctrl_count;

    /* Priority 2: CLI TX ring */
    uint8_t                cli_tx[USB_LINK_CLI_TX_BUF];
    uint16_t               cli_head;
    uint16_t               cli_tail;
    uint16_t               cli_count;

    /* Priority 3: Relay drop-oldest ring */
    usb_link_relay_slot_t  relay_q[USB_LINK_RELAY_DEPTH];
    uint8_t                relay_head;
    uint8_t                relay_tail;
    uint8_t                relay_count;

    /* Priority 4: Telemetry latest-wins slot */
    uint8_t                telem_buf[USB_LINK_TELEM_MAX];
    uint16_t               telem_len;
    uint8_t                telem_pending;

    /* Priority 5: Log drop-oldest ring */
    usb_link_log_slot_t    log_q[USB_LINK_LOG_DEPTH];
    uint8_t                log_head;
    uint8_t                log_tail;
    uint8_t                log_count;

    /* Single-owner TX frame staging buffer */
    uint8_t                tx_buf[USB_LINK_TX_FRAME_MAX];
    size_t                 tx_len;
    size_t                 tx_off;
    uint8_t                tx_post_action;

    /* Observability counters */
    uint32_t               rx_frames_ok;
    uint32_t               tx_frames_ok;
    uint32_t               tx_drops_ctrl;
    uint32_t               tx_drops_cli;
    uint32_t               tx_drops_relay;
    uint32_t               tx_drops_log;
} usb_host_link_t;

void usb_host_link_init(usb_host_link_t *ctx, const usb_host_link_cb_t *cb);
void usb_host_link_set_rcp_version(usb_host_link_t *ctx, const char *rcp_ver);

/* Feed one RX byte from USB2. Automatically engages framed mode upon first valid 0xA55A frame. */
void usb_host_link_feed_byte(usb_host_link_t *ctx, uint8_t byte, uint32_t now_ms);

/* Partial-frame idle timeout check (500 ms). Returns 1 if a torn frame was dropped. */
uint8_t usb_host_link_tick(usb_host_link_t *ctx, uint32_t now_ms);

/* Queue outbound payloads (non-blocking; silently ignored when framed_active == 0). */
uint8_t usb_host_link_push_cli(usb_host_link_t *ctx, const uint8_t *data, size_t len);
uint8_t usb_host_link_push_relay(usb_host_link_t *ctx, const uint8_t *data, uint16_t len);
uint8_t usb_host_link_push_telemetry(usb_host_link_t *ctx, const char *json, uint16_t len);
uint8_t usb_host_link_push_log(usb_host_link_t *ctx, const char *line, uint16_t len);

/* Drain queued frames through cb.write_fn up to max_bytes per poll call. */
size_t usb_host_link_poll_tx(usb_host_link_t *ctx, size_t max_bytes);

#ifdef __cplusplus
}
#endif

#endif /* EXO_S3H2_USB_HOST_LINK_H */
