/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 40_transport
 * File         : 40_transport/aws_iot_proto.h
 * Version      : 0.6.0
 *
 * Brief description:
 * Strict-C89, zero-heap, SDK-free AWS IoT Core protocol helper & configuration state:
 *   - Unique silicon hardware Device ID / AWS Thing Name derived from ESP32-S3 factory eFuse MAC
 *     (e.g. "S3-7C4FAD82F490"), also published via LAN mDNS TXT ("id=S3-7C4FAD82F490") so the
 *     ExoLife mobile app seamlessly auto-switches between inside-room LAN WS (zero external DNS
 *     needed!) and outside-home AWS IoT Core MQTT/TLS.
 *   - Canonical AWS IoT Device Shadow & Pub/Sub topics:
 *       Shadow reported : $aws/things/<device_id>/shadow/update
 *       Shadow delta    : $aws/things/<device_id>/shadow/update/delta
 *       Live telemetry  : gw/<device_id>/telemetry
 *       Remote commands : gw/<device_id>/cmd
 *       Command ACKs    : gw/<device_id>/ack
 *   - Deterministic JSON builders (shadow reported state, telemetry, ACK) & command parser
 *     supporting Zigbee plugs (0x0006), LAN Wi-Fi switches/plugs (Tuya/eWeLink/Tasmota/Shelly),
 *     permit-join, local rules, and status ping.
 *   - Security hygiene: PEM private key & cert contents are NEVER formatted into JSON or logs.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#ifndef AWS_IOT_PROTO_H
#define AWS_IOT_PROTO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AWS_IOT_ENDPOINT_MAX        96u
#define AWS_IOT_THING_MAX           32u
#define AWS_IOT_TOPIC_MAX           128u
#define AWS_IOT_PORT_MQTT_TLS       8883u
#define AWS_IOT_PORT_ALPN_443       443u

#define AWS_CMD_NONE                0u
#define AWS_CMD_ZIGBEE_PLUG         1u /* {"cmd":"zb_plug","short":22136,"ep":1,"act":1} */
#define AWS_CMD_LAN_PLUG            2u /* {"cmd":"lan_plug","id":1,"act":1} */
#define AWS_CMD_PERMIT_JOIN         3u /* {"cmd":"permit_join","sec":180} */
#define AWS_CMD_LAN_SCAN            4u /* {"cmd":"lan_scan"} */
#define AWS_CMD_STATUS_REQ          5u /* {"cmd":"status"} */
#define AWS_CMD_SHADOW_DELTA_LAN    6u /* Shadow delta desired.lan_plug_<id>: true|false */

typedef struct {
    char     thing_name[AWS_IOT_THING_MAX]; /* Unique silicon ID, e.g. "S3-7C4FAD82F490" */
    char     endpoint[AWS_IOT_ENDPOINT_MAX];/* e.g. "xxxx-ats.iot.ap-southeast-1.amazonaws.com" */
    uint16_t port;                          /* 8883 (default) or 443 (ALPN x-amzn-mqtt-ca) */
    uint8_t  enabled;                       /* 1 = connect when LAN/Wi-Fi IP is up */
    uint8_t  has_root_ca;                   /* 1 = PEM Root CA loaded in NVS */
    uint8_t  has_client_cert;               /* 1 = Device X.509 cert loaded in NVS */
    uint8_t  has_private_key;               /* 1 = Private key loaded in NVS (never printed) */
    uint8_t  connected;                     /* Live MQTT TLS session active */
    uint8_t  pad0;
    uint32_t pub_ok;
    uint32_t pub_fail;
    uint32_t cmd_rx;
    uint32_t reconnects;
    int32_t  last_err;
    uint32_t last_pub_ms;
    char     lan_ip[20];                    /* Reported in shadow so ExoLife switches to LAN inside room */
    uint16_t ws_port;                       /* Default 8765 */
    uint16_t pad1;
} aws_iot_state_t;

typedef struct {
    uint8_t  type;       /* AWS_CMD_* */
    uint8_t  slot_id;    /* LAN plug slot 1..8 */
    uint8_t  ep;         /* Zigbee endpoint 1..240 */
    uint8_t  action;     /* 0=off, 1=on, 2=toggle (or seconds for permit_join) */
    uint16_t short_addr; /* Zigbee short address */
    char     req_id[24]; /* Optional correlation id echoed in ACK */
} aws_iot_cmd_t;

void aws_iot_state_init(aws_iot_state_t *st, const char *thing_name);

/* Derive canonical unique hardware Device ID ("S3-AABBCCDDEEFF") from 6-byte factory eFuse MAC. */
size_t aws_iot_format_device_id(const uint8_t mac6[6], char *out_buf, size_t out_cap);

/* Derive lowercase mDNS hostname ("gw-aabbccddeeff") from 6-byte MAC (inside-room zero-DNS). */
size_t aws_iot_format_mdns_host(const uint8_t mac6[6], char *out_buf, size_t out_cap);

/* Validate AWS IoT hostname (alphanumeric, '-', '.', no CR/LF/spaces/quotes). */
int aws_iot_validate_endpoint(const char *endpoint);

int aws_iot_set_config(aws_iot_state_t *st,
                       const char      *endpoint,
                       uint16_t         port,
                       uint8_t          enabled);

int aws_iot_is_provisioned(const aws_iot_state_t *st);

/* Build AWS IoT MQTT topics for this unique hardware thing_name. */
size_t aws_iot_topic_shadow_update(const aws_iot_state_t *st, char *out, size_t cap);
size_t aws_iot_topic_shadow_delta(const aws_iot_state_t *st, char *out, size_t cap);
size_t aws_iot_topic_telemetry(const aws_iot_state_t *st, char *out, size_t cap);
size_t aws_iot_topic_cmd(const aws_iot_state_t *st, char *out, size_t cap);
size_t aws_iot_topic_ack(const aws_iot_state_t *st, char *out, size_t cap);

/* Parse incoming JSON command from gw/<id>/cmd or $aws/things/<id>/shadow/update/delta. */
int aws_iot_parse_command(const char *topic,
                          const char *payload,
                          size_t      payload_len,
                          aws_iot_cmd_t *out_cmd);

/* Build AWS Device Shadow reported JSON (includes unique device_id, local_ip, ws_port, vitals, plugs). */
size_t aws_iot_format_shadow_reported(const aws_iot_state_t *st,
                                      const char            *fw_ver,
                                      uint8_t                occupied,
                                      uint16_t               hr_bpm_x10,
                                      uint16_t               rr_rpm_x10,
                                      uint8_t                fall_alert,
                                      uint8_t                bed_exit,
                                      uint8_t                zb_devices,
                                      uint8_t                lan_plug_mask,
                                      uint8_t                lan_power_mask,
                                      char                  *out,
                                      size_t                 cap);

/* Build ACK JSON for gw/<id>/ack. */
size_t aws_iot_format_ack(const aws_iot_state_t *st,
                          const char            *req_id,
                          uint8_t                ok,
                          const char            *detail,
                          char                  *out,
                          size_t                 cap);

/* Build secret-free status JSON for REST /api/v1/aws, CLI aws-status, and USB2 TLV 0x25. */
size_t aws_iot_format_status_json(const aws_iot_state_t *st,
                                  const char            *mdns_host,
                                  char                  *out,
                                  size_t                 cap);

#ifdef __cplusplus
}
#endif

#endif /* AWS_IOT_PROTO_H */
