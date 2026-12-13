/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 40_transport
 * File         : 40_transport/lan_plug_proto.h
 * Version      : 0.6.0
 *
 * Brief description:
 * Cloud-free local LAN Wi-Fi Smart Plug registry & wire-protocol codecs (strict C89, zero heap,
 * SDK-free). Supports four proven local-only smart-plug protocols simultaneously alongside Zigbee:
 *
 *   1. OpenBeken / Tasmota HTTP  (:80, GET /cm?cmnd=Power...)    -- zero-cloud flashed Tuya/eWeLink
 *   2. Shelly Gen2/3/4 Local RPC (:80, GET /rpc/Switch.Set...)   -- commercial open-API Wi-Fi plugs
 *   3. eWeLink / Sonoff LAN API  (:8081, POST /zeroconf/switch)  -- stock eWeLink DIY & LAN v2
 *   4. Tuya Local LAN Protocol   (:6668, v3.3 55AA AES-ECB,
 *                                        v3.4 55AA + HMAC-SHA256,
 *                                        v3.5 6699 AES-GCM)      -- stock Tuya / Smart Life plugs
 *
 * Virtual short address mapping (0xFF01..0xFF08) allows 70_application/75_core/edge_rules.c to
 * trigger LAN Wi-Fi Smart Plugs seamlessly alongside Zigbee 3.0 Smart Plugs (0x0001..0xFEFF).
 * Secrets (local_key) are NEVER serialized in plaintext by lan_plug_format_json().
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#ifndef LAN_PLUG_PROTO_H
#define LAN_PLUG_PROTO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LAN_PLUG_MAX                  8u
#define LAN_PLUG_DISC_MAX             8u
#define LAN_PLUG_VIRT_SHORT_BASE      0xFF00u

#define LAN_PLUG_PROTO_NONE           0u
#define LAN_PLUG_PROTO_TASMOTA        1u /* OpenBeken & Tasmota HTTP /cm?cmnd=Power */
#define LAN_PLUG_PROTO_SHELLY         2u /* Shelly Gen2/3/4 /rpc/Switch.Set */
#define LAN_PLUG_PROTO_EWELINK        3u /* eWeLink / Sonoff :8081 /zeroconf/switch */
#define LAN_PLUG_PROTO_TUYA           4u /* Tuya local TCP :6668 v3.3 / v3.4 / v3.5 */

#define LAN_PLUG_ACT_OFF              0u
#define LAN_PLUG_ACT_ON               1u
#define LAN_PLUG_ACT_TOGGLE           2u

#define LAN_PLUG_PWR_OFF              0u
#define LAN_PLUG_PWR_ON               1u
#define LAN_PLUG_PWR_UNKNOWN          2u

/* Tuya protocol version tags (stored as u8: 33=3.3, 34=3.4, 35=3.5) */
#define TUYA_VER_33                   33u
#define TUYA_VER_34                   34u
#define TUYA_VER_35                   35u

/* Tuya local LAN framing constants */
#define TUYA_55AA_PREFIX              0x000055AAUL
#define TUYA_55AA_SUFFIX              0x0000AA55UL
#define TUYA_6699_PREFIX              0x00006699UL
#define TUYA_6699_SUFFIX              0x00009966UL

#define TUYA_CMD_SESS_KEY_NEG_START   0x03u
#define TUYA_CMD_SESS_KEY_NEG_RESP    0x04u
#define TUYA_CMD_SESS_KEY_NEG_FINISH  0x05u
#define TUYA_CMD_CONTROL              0x07u
#define TUYA_CMD_HEARTBEAT            0x09u
#define TUYA_CMD_DP_QUERY             0x0Au
#define TUYA_CMD_CONTROL_NEW          0x0Du

#define LAN_PLUG_IP_MAX               20u
#define LAN_PLUG_NAME_MAX             24u
#define LAN_PLUG_DEVID_MAX            32u
#define LAN_PLUG_KEY_MAX              36u

typedef struct {
    uint8_t  id;                          /* 1..LAN_PLUG_MAX */
    uint8_t  used;                        /* 1 = active slot */
    uint8_t  proto;                       /* LAN_PLUG_PROTO_* */
    uint8_t  proto_ver;                   /* Tuya: 33/34/35; others: 0 */
    uint16_t port;                        /* 80, 8081, 6668, etc. */
    uint8_t  endpoint;                    /* Relay index / Tuya DP ID (default 1) */
    uint8_t  power_state;                 /* LAN_PLUG_PWR_* */
    char     ip[LAN_PLUG_IP_MAX];
    char     name[LAN_PLUG_NAME_MAX];
    char     dev_id[LAN_PLUG_DEVID_MAX];
    char     local_key[LAN_PLUG_KEY_MAX]; /* Never printed in JSON */
    uint32_t cmd_ok;
    uint32_t cmd_fail;
    uint16_t last_rtt_ms;
    int16_t  last_err;
    uint32_t last_cmd_ms;
} lan_plug_entry_t;

typedef struct {
    uint8_t  used;
    uint8_t  proto;
    uint8_t  proto_ver;
    uint16_t port;
    char     ip[LAN_PLUG_IP_MAX];
    char     dev_id[LAN_PLUG_DEVID_MAX];
    char     label[LAN_PLUG_NAME_MAX];
    uint32_t seen_ms;
} lan_plug_disc_t;

/* Persistence-safe fixed-size record for NVS storage (CRC-32 protected). */
#define LAN_PLUG_PERSIST_MAGIC        0x4C504C47UL /* "LPLG" */
#define LAN_PLUG_PERSIST_VERSION      1u

typedef struct {
    uint32_t         magic;
    uint16_t         version;
    uint16_t         count;
    lan_plug_entry_t slots[LAN_PLUG_MAX];
    uint32_t         crc32;
} lan_plug_persist_blob_t;

typedef struct {
    lan_plug_entry_t plugs[LAN_PLUG_MAX];
    lan_plug_disc_t  discovered[LAN_PLUG_DISC_MAX];
    uint32_t         scan_count;
    uint32_t         last_scan_ms;
} lan_plug_registry_t;

void lan_plug_registry_init(lan_plug_registry_t *reg);

/* Virtual short address helper for edge_rules (slot 1..8 <-> 0xFF01..0xFF08). */
uint16_t lan_plug_slot_to_virt_short(uint8_t slot_id);
uint8_t  lan_plug_virt_short_to_slot(uint16_t short_addr);

/* Protocol name / default port helpers. */
const char *lan_plug_proto_name(uint8_t proto);
uint8_t     lan_plug_proto_from_name(const char *name);
uint16_t    lan_plug_default_port(uint8_t proto);

/* Strict IPv4 dotted-quad validator (rejects CR/LF/whitespace/injection). */
int lan_plug_validate_ipv4(const char *ip);

/* CRUD operations. Returns slot id (1..8) on add, or 0 on error/full. */
uint8_t lan_plug_add(lan_plug_registry_t *reg,
                     uint8_t              proto,
                     const char          *ip,
                     uint16_t             port,
                     uint8_t              endpoint,
                     uint8_t              proto_ver,
                     const char          *name,
                     const char          *dev_id,
                     const char          *local_key);

int lan_plug_delete(lan_plug_registry_t *reg, uint8_t slot_id);
const lan_plug_entry_t *lan_plug_get(const lan_plug_registry_t *reg, uint8_t slot_id);

void lan_plug_record_result(lan_plug_registry_t *reg,
                            uint8_t              slot_id,
                            uint8_t              ok,
                            uint8_t              new_power_state,
                            uint16_t             rtt_ms,
                            int16_t              err_code,
                            uint32_t             now_ms);

void lan_plug_begin_scan(lan_plug_registry_t *reg, uint32_t now_ms);
int  lan_plug_upsert_discovered(lan_plug_registry_t *reg,
                                uint8_t              proto,
                                const char          *ip,
                                uint16_t             port,
                                uint8_t              proto_ver,
                                const char          *dev_id,
                                const char          *label,
                                uint32_t             now_ms);

/* Persistence seal/verify helpers (uses IEEE 802.3 CRC-32). */
void lan_plug_export_persist(const lan_plug_registry_t *reg, lan_plug_persist_blob_t *out_blob);
int  lan_plug_import_persist(lan_plug_registry_t *reg, const lan_plug_persist_blob_t *blob);

/* Pure C89 HTTP request formatters (OpenBeken/Tasmota, Shelly Gen2+, eWeLink DIY/LAN). */
size_t lan_plug_build_tasmota_http(const lan_plug_entry_t *plug,
                                   uint8_t                 action,
                                   char                   *out_buf,
                                   size_t                  out_cap);

size_t lan_plug_build_shelly_http(const lan_plug_entry_t *plug,
                                  uint8_t                 action,
                                  char                   *out_buf,
                                  size_t                  out_cap);

/* For eWeLink DIY mode pass encrypted_b64=NULL; for eWeLink LAN v2 pass iv_b64 + encrypted_b64. */
size_t lan_plug_build_ewelink_http(const lan_plug_entry_t *plug,
                                   uint8_t                 action,
                                   const char             *iv_b64,
                                   const char             *encrypted_b64,
                                   char                   *out_buf,
                                   size_t                  out_cap);

/* Pure C89 Tuya local LAN helpers (v3.3 55AA CRC-32, v3.4 55AA HMAC-SHA256, v3.5 6699 AES-GCM). */
uint32_t lan_plug_crc32_ieee(const uint8_t *data, size_t len);
size_t   lan_plug_pkcs7_pad(const uint8_t *in, size_t in_len, uint8_t *out, size_t out_cap);
size_t   lan_plug_pkcs7_unpad(const uint8_t *in, size_t in_len);

size_t lan_plug_tuya_build_dp_json(const lan_plug_entry_t *plug,
                                   uint8_t                 target_on,
                                   uint32_t                unix_s,
                                   char                   *out_buf,
                                   size_t                  out_cap);

/* Build Tuya 0x000055AA frame. If hmac32==NULL writes 4-byte CRC-32 (v3.3); else writes 32-byte HMAC (v3.4). */
size_t lan_plug_tuya_build_55aa_frame(uint32_t       seq,
                                      uint32_t       cmd,
                                      const uint8_t *payload,
                                      size_t         payload_len,
                                      const uint8_t *hmac32,
                                      uint8_t       *out_buf,
                                      size_t         out_cap);

typedef struct {
    uint32_t       seq;
    uint32_t       cmd;
    uint32_t       retcode;
    const uint8_t *payload;
    size_t         payload_len;
    size_t         frame_len;
} tuya_55aa_parsed_t;

int lan_plug_tuya_parse_55aa_frame(const uint8_t      *buf,
                                   size_t              buf_len,
                                   uint8_t             is_hmac32,
                                   tuya_55aa_parsed_t *out);

/* Build Tuya v3.5 0x00006699 header (18 bytes) and full wire frame (header + 12B iv + ct + 16B tag + suffix). */
size_t lan_plug_tuya_build_6699_header(uint32_t seq,
                                       uint32_t cmd,
                                       size_t   ct_len,
                                       uint8_t  out_hdr[18]);

size_t lan_plug_tuya_build_6699_frame(uint32_t       seq,
                                      uint32_t       cmd,
                                      const uint8_t  iv12[12],
                                      const uint8_t *ct,
                                      size_t         ct_len,
                                      const uint8_t  tag16[16],
                                      uint8_t       *out_buf,
                                      size_t         out_cap);

typedef struct {
    uint32_t       seq;
    uint32_t       cmd;
    const uint8_t *aad;
    size_t         aad_len;
    const uint8_t *iv12;
    const uint8_t *ct;
    size_t         ct_len;
    const uint8_t *tag16;
    size_t         frame_len;
} tuya_6699_parsed_t;

int lan_plug_tuya_parse_6699_frame(const uint8_t      *buf,
                                   size_t              buf_len,
                                   tuya_6699_parsed_t *out);

/* Secret-safe JSON serializer (NEVER emits local_key; emits has_key boolean). */
size_t lan_plug_format_json(const lan_plug_registry_t *reg,
                            uint32_t                   now_ms,
                            char                      *out_buf,
                            size_t                     out_cap);

#ifdef __cplusplus
}
#endif

#endif /* LAN_PLUG_PROTO_H */
