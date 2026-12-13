/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 30_network
 * File         : 30_network/zb_mesh_registry.h
 * Version      : 0.5.0
 *
 * Brief description:
 * Multi-device Zigbee 3.0 mesh roster, repeater/neighbor LQI topology table, continuous RF RTT
 * latency tracker, and WebSocket/end-to-end delivery latency monitor.
 * Strict C89, zero heap, SDK-free.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#ifndef ZB_MESH_REGISTRY_H
#define ZB_MESH_REGISTRY_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZB_MESH_MAX_DEVICES       16u
#define ZB_MESH_MAX_NEIGHBORS     24u
#define ZB_MESH_NAME_MAX          24u
#define ZB_MESH_STALE_MS          120000UL

/* IEEE 802.15.4 / Zigbee logical role */
#define ZB_ROLE_UNKNOWN           0u
#define ZB_ROLE_COORDINATOR       1u
#define ZB_ROLE_ROUTER            2u
#define ZB_ROLE_END_DEVICE        3u

/* Application device class */
#define ZB_DEV_GENERIC            0u
#define ZB_DEV_RADAR              1u
#define ZB_DEV_SMART_PLUG         2u
#define ZB_DEV_REPEATER           3u

/* ZDO neighbor relationship */
#define ZB_REL_PARENT             0u
#define ZB_REL_CHILD              1u
#define ZB_REL_SIBLING            2u
#define ZB_REL_NONE               3u

typedef struct {
    uint16_t short_addr;
    uint16_t parent_short;
    uint8_t  ieee_addr[8];
    uint8_t  role;
    uint8_t  dev_type;
    uint8_t  lqi;
    int8_t   rssi_dbm;
    uint8_t  hop_count;
    uint8_t  online;
    uint8_t  ping_pending;
    uint8_t  used;
    uint32_t last_seen_ms;
    uint32_t ping_sent_ms;
    uint32_t rx_packets;
    uint32_t tx_packets;
    uint32_t tx_failures;
    uint16_t last_rtt_ms;
    uint16_t avg_rtt_ms;
    uint16_t max_rtt_ms;
    uint16_t rtt_samples;
    char     name[ZB_MESH_NAME_MAX];
} zb_mesh_device_t;

typedef struct {
    uint16_t src_short;
    uint16_t dst_short;
    uint8_t  lqi;
    uint8_t  depth;
    uint8_t  relationship;
    uint8_t  rx_on_idle;
    uint8_t  permit_join;
    uint8_t  used;
} zb_mesh_neighbor_t;

typedef struct {
    zb_mesh_device_t   devices[ZB_MESH_MAX_DEVICES];
    zb_mesh_neighbor_t neighbors[ZB_MESH_MAX_NEIGHBORS];
    uint16_t           ws_rtt_last_ms;
    uint16_t           ws_rtt_avg_ms;
    uint16_t           ws_rtt_max_ms;
    uint32_t           ws_rtt_samples;
    uint32_t           e2e_zcl_to_ws_us;
    uint32_t           last_scan_ms;
    uint32_t           scan_count;
} zb_mesh_registry_t;

void zb_mesh_init(zb_mesh_registry_t *reg);

/* Add or update a joined Zigbee device. Returns slot index (0..15) or -1 if full. */
int zb_mesh_upsert_device(zb_mesh_registry_t *reg,
                          uint16_t            short_addr,
                          const uint8_t       ieee_addr[8],
                          uint8_t             role,
                          uint8_t             dev_type,
                          const char         *name,
                          uint32_t            now_ms);

/* Record inbound RF frame quality & refresh online liveness. */
void zb_mesh_on_rx(zb_mesh_registry_t *reg,
                   uint16_t            short_addr,
                   uint8_t             lqi,
                   int8_t              rssi_dbm,
                   uint32_t            now_ms);

/* Record outbound RF transmit attempt (ok=1 succeeded, ok=0 failed). */
void zb_mesh_on_tx(zb_mesh_registry_t *reg, uint16_t short_addr, uint8_t ok);

/* Mark device left / removed from mesh. */
void zb_mesh_on_leave(zb_mesh_registry_t *reg, uint16_t short_addr);

/* Continuous RF RTT ping measurement per device. */
void zb_mesh_mark_ping_sent(zb_mesh_registry_t *reg, uint16_t short_addr, uint32_t now_ms);
int  zb_mesh_on_ping_reply(zb_mesh_registry_t *reg,
                           uint16_t            short_addr,
                           uint32_t            now_ms,
                           uint16_t           *out_rtt_ms);

/* Gateway LAN WebSocket Ping/Pong RTT & ZCL->WS pipeline delivery latency. */
void zb_mesh_record_ws_rtt(zb_mesh_registry_t *reg, uint16_t rtt_ms);
void zb_mesh_record_e2e_us(zb_mesh_registry_t *reg, uint32_t elapsed_us);

/* Repeater / neighbor LQI topology table (populated from ZDO Mgmt_Lqi_req). */
void zb_mesh_begin_scan(zb_mesh_registry_t *reg, uint32_t now_ms);
int  zb_mesh_upsert_neighbor(zb_mesh_registry_t *reg,
                             uint16_t            src_short,
                             uint16_t            dst_short,
                             uint8_t             lqi,
                             uint8_t             depth,
                             uint8_t             relationship,
                             uint8_t             rx_on_idle,
                             uint8_t             permit_join);

/* Periodic liveness sweep: marks silent devices offline after ZB_MESH_STALE_MS. */
uint8_t zb_mesh_tick_stale(zb_mesh_registry_t *reg, uint32_t now_ms);

/* Counts & lookups. */
uint8_t zb_mesh_device_count(const zb_mesh_registry_t *reg, uint8_t online_only);
uint8_t zb_mesh_router_count(const zb_mesh_registry_t *reg);
const zb_mesh_device_t *zb_mesh_find(const zb_mesh_registry_t *reg, uint16_t short_addr);

/* Zero-heap JSON serializer for GET /api/v1/mesh and USB2 TLV 0x1D. */
size_t zb_mesh_format_json(const zb_mesh_registry_t *reg,
                           uint16_t                  pan_id,
                           uint8_t                   channel,
                           uint32_t                  now_ms,
                           char                     *out_buf,
                           size_t                    out_cap);

#ifdef __cplusplus
}
#endif

#endif /* ZB_MESH_REGISTRY_H */
