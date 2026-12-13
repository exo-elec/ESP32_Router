/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * File         : tests/test_gateway_core.c
 *
 * Brief description:
 * Strict-C89 host test suite covering all OSI layers (00_common..70_application/75_core),
 * cross-repo golden verification against EFR32_Zigbee (sync_proto_golden.json &
 * host_frame_golden.json), EFR32_Flutter WebSocket JSON contract, and 7-gate HIL test harness.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "00_common/board_pins.h"
#include "00_common/debug_monitor.h"
#include "00_common/dtc.h"
#include "00_common/fw_version.h"
#include "00_common/host_frame.h"
#include "00_common/persist_store.h"
#include "00_common/sync_proto.h"
#include "00_common/zcl_exo_mfg.h"
#include "10_phy/bsp_s3h2_v12.h"
#include "20_datalink/efr32_uart_mux.h"
#include "20_datalink/usb_host_link.h"
#include "30_network/zb_mesh_registry.h"
#include "30_network/zcl_efr32.h"
#include "40_transport/aws_iot_proto.h"
#include "40_transport/ble_setup_proto.h"
#include "40_transport/lan_plug_proto.h"
#include "60_presentation/ws_json_codec.h"
#include "70_application/75_core/edge_rules.h"
#include "70_application/75_core/efr32_test_harness.h"

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

static void wr_f32_le(uint8_t out[4], float f)
{
    uint32_t bits;
    memcpy(&bits, &f, sizeof(bits));
    out[0] = (uint8_t)(bits & 0xFFu);
    out[1] = (uint8_t)((bits >> 8u) & 0xFFu);
    out[2] = (uint8_t)((bits >> 16u) & 0xFFu);
    out[3] = (uint8_t)((bits >> 24u) & 0xFFu);
}

static void wr_u16_le(uint8_t out[2], uint16_t v)
{
    out[0] = (uint8_t)(v & 0xFFu);
    out[1] = (uint8_t)((v >> 8u) & 0xFFu);
}

static int hex_nibble(char c)
{
    if ((c >= '0') && (c <= '9')) {
        return (int)(c - '0');
    }
    if ((c >= 'a') && (c <= 'f')) {
        return (int)(10 + (c - 'a'));
    }
    if ((c >= 'A') && (c <= 'F')) {
        return (int)(10 + (c - 'A'));
    }
    return -1;
}

static int hex_to_bytes(const char *hex, uint8_t *out, size_t cap, size_t *out_len)
{
    size_t slen;
    size_t i;

    slen = strlen(hex);
    if (((slen & 1u) != 0u) || ((slen / 2u) > cap)) {
        return -1;
    }
    for (i = 0u; i < (slen / 2u); i++) {
        int hi;
        int lo;
        hi = hex_nibble(hex[i * 2u]);
        lo = hex_nibble(hex[(i * 2u) + 1u]);
        if ((hi < 0) || (lo < 0)) {
            return -1;
        }
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    *out_len = slen / 2u;
    return 0;
}

static char *read_file_text(const char *path, size_t *out_len)
{
    FILE *fp;
    long sz;
    char *buf;

    fp = fopen(path, "rb");
    if (fp == NULL) {
        return NULL;
    }
    if (fseek(fp, 0L, SEEK_END) != 0) {
        fclose(fp);
        return NULL;
    }
    sz = ftell(fp);
    if ((sz <= 0L) || (fseek(fp, 0L, SEEK_SET) != 0)) {
        fclose(fp);
        return NULL;
    }
    buf = (char *)malloc((size_t)sz + 1u);
    if (buf == NULL) {
        fclose(fp);
        return NULL;
    }
    if (fread(buf, 1u, (size_t)sz, fp) != (size_t)sz) {
        free(buf);
        fclose(fp);
        return NULL;
    }
    buf[sz] = '\0';
    fclose(fp);
    if (out_len != NULL) {
        *out_len = (size_t)sz;
    }
    return buf;
}

static int find_json_hex_field(const char *json, const char *key, char *out, size_t cap)
{
    char pat[64];
    const char *p;
    size_t n;

    if (strlen(key) + 4u >= sizeof(pat)) {
        return 0;
    }
    pat[0] = '"';
    strcpy(&pat[1], key);
    strcat(pat, "\"");
    p = strstr(json, pat);
    if (p == NULL) {
        return 0;
    }
    p += strlen(pat);
    while ((*p == ' ') || (*p == '\t') || (*p == ':') || (*p == '\r') || (*p == '\n')) {
        p++;
    }
    if (*p != '"') {
        return 0;
    }
    p++;
    n = 0u;
    while ((*p != '\0') && (*p != '"')) {
        if (n + 1u >= cap) {
            return 0;
        }
        out[n++] = *p++;
    }
    out[n] = '\0';
    return (*p == '"') ? 1 : 0;
}

static int test_bsp_v12(void)
{
    bsp_s3h2_board_desc_t bsp;
    bsp_s3h2_board_desc_t bad;

    bsp_s3h2_v12_get_desc(&bsp);
    CHECK(bsp.hw_rev_major == 1u);
    CHECK(bsp.hw_rev_minor == 2u);
    CHECK(bsp.flash_mib == 4u);
    CHECK(bsp.psram_mib == 2u);
    CHECK(bsp.eth_sclk_pin == 21u);
    CHECK(bsp.eth_mosi_pin == 45u);
    CHECK(bsp.eth_miso_pin == 38u);
    CHECK(bsp.eth_cs_pin == 41u);
    CHECK(bsp.eth_int_pin == 39u);
    CHECK(bsp.eth_rst_pin == 40u);
    CHECK(bsp.rcp_uart_rx_pin == 17u);
    CHECK(bsp.rcp_uart_tx_pin == 18u);
    CHECK(bsp.rcp_reset_pin == 7u);
    CHECK(bsp.rcp_boot_pin == 8u);
    CHECK(bsp_s3h2_v12_validate(&bsp) == BSP_VALID_OK);

    /* Collision check (duplicate pin + out-of-range GPIO > 48) */
    bad = bsp;
    bad.efr32_uart_tx_pin = bsp.eth_cs_pin;
    CHECK((bsp_s3h2_v12_validate(&bad) & BSP_ERR_GPIO_COLLISION) != 0u);
    bad = bsp;
    bad.efr32_nrst_pin = 49u;
    CHECK((bsp_s3h2_v12_validate(&bad) & BSP_ERR_GPIO_COLLISION) != 0u);

    /* Strapping conflict check */
    bad = bsp;
    bad.efr32_nrst_pin = 46u;
    CHECK((bsp_s3h2_v12_validate(&bad) & BSP_ERR_STRAPPING_CONFLICT) != 0u);

    /* Octal PSRAM avoidance check */
    bad = bsp;
    bad.efr32_nrst_pin = 35u;
    CHECK((bsp_s3h2_v12_validate(&bad) & BSP_ERR_OCTAL_PSRAM_PIN) != 0u);

    /* Invalid flash size check */
    bad = bsp;
    bad.flash_mib = 2u;
    CHECK((bsp_s3h2_v12_validate(&bad) & BSP_ERR_INVALID_FLASH_SIZE) != 0u);

    /* Same UART port conflict check */
    bad = bsp;
    bad.efr32_uart_port = bsp.rcp_uart_port;
    CHECK((bsp_s3h2_v12_validate(&bad) & BSP_ERR_INVALID_BAUD) != 0u);

    return 0;
}

static int test_uart_mux(void)
{
    efr32_uart_mux_t mux;
    efr32_uart_mux_rx_t rx;
    uint8_t wire[128];
    size_t wire_len;
    size_t i;
    uint8_t got_sync;
    uint8_t got_hf;
    efr32_vitals_payload_t v;
    efr32_vitals_payload_t v_out;
    uint8_t sync_wire[EFR32_SYNC_FRAME_BYTES];
    uint8_t rep_payload[16];
    uint16_t rep_len;
    uint8_t hf_wire[64];
    size_t hf_len;
    static const uint8_t k_echo[2] = {'O', 'K'};

    efr32_uart_mux_init(&mux);

    /* Build PING & GET_VERSION requests */
    CHECK(efr32_uart_mux_build_ping(&mux, k_echo, 2u, wire, sizeof(wire), &wire_len) == 0);
    CHECK(wire_len == (HOST_FRAME_OVERHEAD_BYTES + 4u));
    CHECK(efr32_uart_mux_build_get_version(&mux, wire, sizeof(wire), &wire_len) == 0);
    CHECK(wire_len == (HOST_FRAME_OVERHEAD_BYTES + 2u));

    /* Feed sync_proto v2 VITALS frame */
    memset(&v, 0, sizeof(v));
    v.hr_bpm_x10 = 645u;
    v.rr_rpm_x10 = 140u;
    v.signal_quality = 90u;
    v.flags = (uint8_t)(EFR32_VITALS_FLAG_OCCUPIED | EFR32_VITALS_FLAG_HR_VALID | EFR32_VITALS_FLAG_RR_VALID);
    v.vital_state = VITAL_STATE_LIGHT;
    v.state_confidence = 86u;
    v.branch_id = 2u;
    v.timestamp_ms = 5000UL;
    CHECK(efr32_sync_pack_vitals(sync_wire, 3u, &v) == 0);

    got_sync = 0u;
    for (i = 0u; i < EFR32_SYNC_FRAME_BYTES; i++) {
        uint8_t evt;
        evt = efr32_uart_mux_feed_byte(&mux, sync_wire[i], 5000UL, &rx);
        if ((evt & EFR32_MUX_EVT_SYNC_FRAME) != 0u) {
            got_sync = 1u;
            CHECK(efr32_sync_unpack_vitals(&rx.sync_frame, &v_out) == 0);
            CHECK(v_out.hr_bpm_x10 == 645u);
            CHECK(v_out.vital_state == VITAL_STATE_LIGHT);
        }
    }
    CHECK(got_sync == 1u);
    CHECK(mux.sync_frames_ok == 1UL);

    /* Feed host_frame v1 Stream 4 PING reply + GET_VERSION reply */
    CHECK(host_ctrl_encode_reply(rep_payload, sizeof(rep_payload), HOST_CTRL_CMD_PING, 1u,
                                 HOST_CTRL_STATUS_OK, k_echo, 2u, &rep_len) == 0);
    CHECK(host_frame_encode(hf_wire, sizeof(hf_wire), HOST_STREAM_CONTROL, 1u,
                            rep_payload, rep_len, &hf_len) == 0);
    got_hf = 0u;
    for (i = 0u; i < hf_len; i++) {
        uint8_t evt;
        evt = efr32_uart_mux_feed_byte(&mux, hf_wire[i], 5010UL, &rx);
        if ((evt & EFR32_MUX_EVT_HOST_FRAME) != 0u) {
            got_hf = 1u;
        }
    }
    CHECK(got_hf == 1u);
    CHECK(mux.ping_replies_ok == 1UL);

    CHECK(host_ctrl_encode_reply(rep_payload, sizeof(rep_payload), HOST_CTRL_CMD_GET_VERSION, 2u,
                                 HOST_CTRL_STATUS_OK, NULL, 0u, &rep_len) == 0);
    CHECK(host_frame_encode(hf_wire, sizeof(hf_wire), HOST_STREAM_CONTROL, 2u,
                            rep_payload, rep_len, &hf_len) == 0);
    for (i = 0u; i < hf_len; i++) {
        (void)efr32_uart_mux_feed_byte(&mux, hf_wire[i], 5020UL, &rx);
    }
    CHECK(mux.version_replies_ok == 1UL);
    CHECK(mux.hf_decoder.crc_errors == 0UL);
    CHECK(mux.hf_decoder.seq_gaps_total == 0UL);

    /* Non-OK control reply MUST NOT increment ping_replies_ok */
    CHECK(host_ctrl_encode_reply(rep_payload, sizeof(rep_payload), HOST_CTRL_CMD_PING, 3u,
                                 HOST_CTRL_STATUS_DENIED, NULL, 0u, &rep_len) == 0);
    CHECK(host_frame_encode(hf_wire, sizeof(hf_wire), HOST_STREAM_CONTROL, 3u,
                            rep_payload, rep_len, &hf_len) == 0);
    for (i = 0u; i < hf_len; i++) {
        (void)efr32_uart_mux_feed_byte(&mux, hf_wire[i], 5030UL, &rx);
    }
    CHECK(mux.ping_replies_ok == 1UL);

    /* Partial host_frame idle timeout recovery */
    (void)efr32_uart_mux_feed_byte(&mux, HOST_FRAME_SYNC0, 6000UL, &rx);
    (void)efr32_uart_mux_feed_byte(&mux, HOST_FRAME_SYNC1, 6001UL, &rx);
    CHECK(efr32_uart_mux_tick(&mux, 6200UL) == 0u);
    CHECK(efr32_uart_mux_tick(&mux, 6600UL) == 1u);

    return 0;
}

static int test_zcl_and_fail_closed(void)
{
    zcl_efr32_state_t st;
    zcl_efr32_snapshot_t snap;
    uint8_t b1[1];
    uint8_t b2[2];
    uint8_t b4[4];
    uint8_t sync_out[EFR32_SYNC_FRAME_BYTES];
    efr32_sync_frame_t f;
    efr32_vitals_payload_t v;

    zcl_efr32_init(&st);

    /* Initial state must be fail-closed stale/unknown */
    zcl_efr32_snapshot(&st, &snap);
    CHECK(snap.occupied == 0u);
    CHECK(snap.vital_state == VITAL_STATE_UNKNOWN);
    CHECK(snap.link_stale == 1u);

    /* Populate all 6 EFR32 ZCL endpoints (EP1..EP6) */
    b1[0] = 1u;
    CHECK(zcl_efr32_on_report_attr(&st, 0x1234u, ZCL_EFR32_EP_OCCUPANCY_HR,
                                   ZCL_EFR32_CLUSTER_OCCUPANCY, ZCL_EFR32_ATTR_OCCUPANCY,
                                   b1, 1u, 240u, -45, 10000UL) == 1);
    wr_f32_le(b4, 64.5f);
    CHECK(zcl_efr32_on_report_attr(&st, 0x1234u, ZCL_EFR32_EP_OCCUPANCY_HR,
                                   ZCL_EFR32_CLUSTER_ANALOG_IN, ZCL_EFR32_ATTR_PRESENT_VALUE,
                                   b4, 4u, 240u, -45, 10010UL) == 1);
    wr_f32_le(b4, 14.0f);
    CHECK(zcl_efr32_on_report_attr(&st, 0x1234u, ZCL_EFR32_EP_RESPIRATION,
                                   ZCL_EFR32_CLUSTER_ANALOG_IN, ZCL_EFR32_ATTR_PRESENT_VALUE,
                                   b4, 4u, 240u, -45, 10020UL) == 1);
    wr_f32_le(b4, 90.0f);
    CHECK(zcl_efr32_on_report_attr(&st, 0x1234u, ZCL_EFR32_EP_SIGNAL_QUALITY,
                                   ZCL_EFR32_CLUSTER_ANALOG_IN, ZCL_EFR32_ATTR_PRESENT_VALUE,
                                   b4, 4u, 240u, -45, 10030UL) == 1);
    wr_u16_le(b2, (uint16_t)VITAL_STATE_LIGHT);
    CHECK(zcl_efr32_on_report_attr(&st, 0x1234u, ZCL_EFR32_EP_SLEEP_STATE,
                                   ZCL_EFR32_CLUSTER_MULTISTATE, ZCL_EFR32_ATTR_PRESENT_VALUE,
                                   b2, 2u, 240u, -45, 10040UL) == 1);
    CHECK(zcl_efr32_on_ias_zone_notif(&st, 0x1234u, ZCL_EFR32_EP_SAFETY_IAS,
                                      ZCL_EFR32_IAS_ALARM1_FALL, 240u, -45, 10050UL) == 1);
    wr_u16_le(b2, (uint16_t)ZCL_EFR32_AWAKE_RESTING);
    CHECK(zcl_efr32_on_report_attr(&st, 0x1234u, ZCL_EFR32_EP_AWAKE_STAGE,
                                   ZCL_EFR32_CLUSTER_MULTISTATE, ZCL_EFR32_ATTR_PRESENT_VALUE,
                                   b2, 2u, 240u, -45, 10060UL) == 1);

    CHECK(st.ep_seen_mask == ZCL_EFR32_EP_ALL_MASK);
    CHECK(st.decode_errors == 0UL);

    zcl_efr32_snapshot(&st, &snap);
    CHECK(snap.occupied == 1u);
    CHECK(snap.hr_bpm_x10 == 645u);
    CHECK(snap.rr_rpm_x10 == 140u);
    CHECK(snap.signal_quality == 90u);
    CHECK(snap.vital_state == VITAL_STATE_LIGHT);
    CHECK(snap.fall_alert == 1u);
    CHECK(snap.awake_member == ZCL_EFR32_AWAKE_NONE); /* asleep => awake_member None */
    CHECK(snap.link_stale == 0u);

    /* Pack snapshot back into 32 B sync_proto v2 frame and round-trip decode */
    CHECK(zcl_efr32_pack_sync_frame(&snap, 5u, sync_out) == 0);
    CHECK(efr32_sync_decode_raw(sync_out, &f) == 0);
    CHECK(efr32_sync_unpack_vitals(&f, &v) == 0);
    CHECK(v.hr_bpm_x10 == 645u);
    CHECK((v.flags & EFR32_VITALS_FLAG_FALL_ALERT) != 0u);

    /* Safety rule 1: signal_quality < 25% MUST coerce vital_state to UNKNOWN and confidence to 0 */
    wr_f32_le(b4, 24.0f);
    CHECK(zcl_efr32_on_report_attr(&st, 0x1234u, ZCL_EFR32_EP_SIGNAL_QUALITY,
                                   ZCL_EFR32_CLUSTER_ANALOG_IN, ZCL_EFR32_ATTR_PRESENT_VALUE,
                                   b4, 4u, 240u, -45, 10100UL) == 1);
    zcl_efr32_snapshot(&st, &snap);
    CHECK(snap.vital_state == VITAL_STATE_UNKNOWN);
    CHECK(snap.state_confidence == 0u);

    /* Safety rule 2: NaN float rejected and increments decode_errors */
    b4[0] = 0x00u; b4[1] = 0x00u; b4[2] = 0xC0u; b4[3] = 0x7Fu;
    CHECK(zcl_efr32_on_report_attr(&st, 0x1234u, ZCL_EFR32_EP_OCCUPANCY_HR,
                                   ZCL_EFR32_CLUSTER_ANALOG_IN, ZCL_EFR32_ATTR_PRESENT_VALUE,
                                   b4, 4u, 240u, -45, 10110UL) == 0);
    CHECK(st.decode_errors == 1UL);

    /* Safety rule 3: unoccupied zeroes HR/RR/fall_alert and sets awake_member = Away */
    wr_f32_le(b4, 90.0f);
    (void)zcl_efr32_on_report_attr(&st, 0x1234u, ZCL_EFR32_EP_SIGNAL_QUALITY,
                                   ZCL_EFR32_CLUSTER_ANALOG_IN, ZCL_EFR32_ATTR_PRESENT_VALUE,
                                   b4, 4u, 240u, -45, 10120UL);
    b1[0] = 0u;
    (void)zcl_efr32_on_report_attr(&st, 0x1234u, ZCL_EFR32_EP_OCCUPANCY_HR,
                                   ZCL_EFR32_CLUSTER_OCCUPANCY, ZCL_EFR32_ATTR_OCCUPANCY,
                                   b1, 1u, 240u, -45, 10130UL);
    zcl_efr32_snapshot(&st, &snap);
    CHECK(snap.occupied == 0u);
    CHECK(snap.hr_bpm_x10 == 0u);
    CHECK(snap.rr_rpm_x10 == 0u);
    CHECK(snap.fall_alert == 0u);
    CHECK(snap.vital_state == VITAL_STATE_UNKNOWN);
    CHECK(snap.awake_member == ZCL_EFR32_AWAKE_AWAY);

    /* Safety rule 4: 65 s stale timeout clears occupancy & raises radar_trouble */
    b1[0] = 1u;
    (void)zcl_efr32_on_report_attr(&st, 0x1234u, ZCL_EFR32_EP_OCCUPANCY_HR,
                                   ZCL_EFR32_CLUSTER_OCCUPANCY, ZCL_EFR32_ATTR_OCCUPANCY,
                                   b1, 1u, 240u, -45, 20000UL);
    CHECK(zcl_efr32_tick(&st, 84999UL) == 0u);
    CHECK(zcl_efr32_tick(&st, 85000UL) == 1u);
    zcl_efr32_snapshot(&st, &snap);
    CHECK(snap.link_stale == 1u);
    CHECK(snap.occupied == 0u);
    CHECK(snap.fall_alert == 0u);
    CHECK(snap.radar_trouble == 1u);

    return 0;
}

static int test_ws_json_and_hil_harness(void)
{
    zcl_efr32_state_t zcl;
    zcl_efr32_snapshot_t snap;
    efr32_uart_mux_t mux;
    efr32_uart_mux_rx_t rx;
    ws_codec_state_t ws;
    efr32_test_harness_t th;
    efr32_test_verdict_t verdict;
    char buf[1280];
    size_t n;
    uint8_t b1[1];
    uint8_t b2[2];
    uint8_t b4[4];
    uint8_t rep[16];
    uint16_t rep_len;
    uint8_t hf[64];
    size_t hf_len;
    size_t i;

    const char *push_ok = "{\"cmd\":\"flash_zone.push\",\"room_id\":\"master_bed\",\"seq\":7,"
                          "\"preset_id\":1,\"width_cm\":420,\"depth_cm\":510,"
                          "\"zones\":[{\"zone_id\":1,\"zone_type\":1},{\"zone_id\":2,\"zone_type\":3}]}";
    const char *push_bad = "{\"cmd\":\"flash_zone.push\",\"room_id\":\"\",\"seq\":8,\"zones\":[]}";
    const char *push_13 = "{\"cmd\":\"flash_zone.push\",\"room_id\":\"r1\",\"seq\":9,\"zones\":"
                          "[{},{},{},{},{},{},{},{},{},{},{},{},{}]}";
    const char *pull_ok = "{\"cmd\":\"flash_zone.pull\",\"room_id\":\"master_bed\"}";
    const char *ir_cmd = "{\"cmd\":\"ir.ac_temp\",\"device_id\":\"ac_1\"}";
    const char *plug_cmd = "{\"cmd\":\"plug.toggle\",\"device_id\":\"plug_1\"}";

    zcl_efr32_init(&zcl);
    efr32_uart_mux_init(&mux);
    ws_codec_init(&ws);
    efr32_test_harness_start(&th, EFR32_TEST_MODE_FULL_HIL, 1u, 1000UL);

    /* Control command tests */
    n = ws_codec_handle_client_json(&ws, push_ok, strlen(push_ok), buf, sizeof(buf));
    CHECK(n > 0u);
    CHECK(strstr(buf, "\"type\":\"flash_zone.ack\"") != NULL);
    CHECK(strstr(buf, "\"ok\":true") != NULL);
    CHECK(strstr(buf, "\"zone_count\":2") != NULL);

    n = ws_codec_handle_client_json(&ws, push_bad, strlen(push_bad), buf, sizeof(buf));
    CHECK(n > 0u);
    CHECK(strstr(buf, "\"ok\":false") != NULL);

    n = ws_codec_handle_client_json(&ws, push_13, strlen(push_13), buf, sizeof(buf));
    CHECK(n > 0u);
    CHECK(strstr(buf, "\"ok\":false") != NULL);

    n = ws_codec_handle_client_json(&ws, pull_ok, strlen(pull_ok), buf, sizeof(buf));
    CHECK(n > 0u);
    CHECK(strstr(buf, "\"type\":\"flash_zone.state\"") != NULL);
    CHECK(strstr(buf, "\"width_cm\":420") != NULL);
    CHECK(strstr(buf, "\"zone_count\":2") != NULL);

    n = ws_codec_handle_client_json(&ws, ir_cmd, strlen(ir_cmd), buf, sizeof(buf));
    CHECK(n > 0u);
    CHECK(strstr(buf, "\"type\":\"hub_cmd.ack\"") != NULL);
    CHECK(strstr(buf, "\"device_id\":\"ac_1\"") != NULL);

    n = ws_codec_handle_client_json(&ws, plug_cmd, strlen(plug_cmd), buf, sizeof(buf));
    CHECK(n > 0u);
    CHECK(strstr(buf, "\"cmd\":\"plug.toggle\"") != NULL);

    /* Simulate full 7-gate HIL pass */
    efr32_test_harness_on_permit_join(&th, 1000UL);
    efr32_test_harness_on_device_join(&th, 0x3344u, 4200UL);
    efr32_test_harness_on_ias_enrolled(&th);
    efr32_test_harness_arm_ias_trigger(&th, 5000UL);

    b1[0] = 1u;
    (void)zcl_efr32_on_report_attr(&zcl, 0x3344u, 1u, ZCL_EFR32_CLUSTER_OCCUPANCY, 0x0000u, b1, 1u, 220u, -48, 5100UL);
    wr_f32_le(b4, 62.3f);
    (void)zcl_efr32_on_report_attr(&zcl, 0x3344u, 1u, ZCL_EFR32_CLUSTER_ANALOG_IN, 0x0055u, b4, 4u, 220u, -48, 5110UL);
    wr_f32_le(b4, 13.5f);
    (void)zcl_efr32_on_report_attr(&zcl, 0x3344u, 2u, ZCL_EFR32_CLUSTER_ANALOG_IN, 0x0055u, b4, 4u, 215u, -50, 5120UL);
    wr_f32_le(b4, 92.0f);
    (void)zcl_efr32_on_report_attr(&zcl, 0x3344u, 3u, ZCL_EFR32_CLUSTER_ANALOG_IN, 0x0055u, b4, 4u, 215u, -50, 5130UL);
    wr_u16_le(b2, VITAL_STATE_DEEP);
    (void)zcl_efr32_on_report_attr(&zcl, 0x3344u, 4u, ZCL_EFR32_CLUSTER_MULTISTATE, 0x0055u, b2, 2u, 210u, -52, 5140UL);
    (void)zcl_efr32_on_ias_zone_notif(&zcl, 0x3344u, 5u, ZCL_EFR32_IAS_ALARM1_FALL, 210u, -52, 5400UL);
    efr32_test_harness_on_ias_notif(&th, 5400UL);
    wr_u16_le(b2, ZCL_EFR32_AWAKE_NONE);
    (void)zcl_efr32_on_report_attr(&zcl, 0x3344u, 6u, ZCL_EFR32_CLUSTER_MULTISTATE, 0x0055u, b2, 2u, 210u, -52, 5410UL);
    efr32_test_harness_on_rf_sample(&th, 210u, -52);

    CHECK(host_ctrl_encode_reply(rep, sizeof(rep), HOST_CTRL_CMD_PING, 1u, HOST_CTRL_STATUS_OK, NULL, 0u, &rep_len) == 0);
    CHECK(host_frame_encode(hf, sizeof(hf), HOST_STREAM_CONTROL, 1u, rep, rep_len, &hf_len) == 0);
    for (i = 0u; i < hf_len; i++) {
        (void)efr32_uart_mux_feed_byte(&mux, hf[i], 5500UL, &rx);
    }
    CHECK(host_ctrl_encode_reply(rep, sizeof(rep), HOST_CTRL_CMD_GET_VERSION, 2u, HOST_CTRL_STATUS_OK, NULL, 0u, &rep_len) == 0);
    CHECK(host_frame_encode(hf, sizeof(hf), HOST_STREAM_CONTROL, 2u, rep, rep_len, &hf_len) == 0);
    for (i = 0u; i < hf_len; i++) {
        (void)efr32_uart_mux_feed_byte(&mux, hf[i], 5510UL, &rx);
    }

    zcl_efr32_snapshot(&zcl, &snap);
    n = ws_codec_format_vitals_json(&ws, &snap, buf, sizeof(buf));
    CHECK(n > 0u);
    CHECK(strstr(buf, "\"vital_state\":\"DEEP\"") != NULL);
    CHECK(strstr(buf, "\"heart_rate_bpm\":62.3") != NULL);
    CHECK(strstr(buf, "\"fall_alert\":true") != NULL);

    efr32_test_harness_evaluate(&th, &zcl, &mux, &ws, &verdict);
    CHECK(verdict.overall_pass == 1u);
    CHECK((verdict.passed_mask & EFR32_GATE_ZB_JOIN) != 0u);
    CHECK((verdict.passed_mask & EFR32_GATE_ZCL_COVERAGE) != 0u);
    CHECK((verdict.passed_mask & EFR32_GATE_IAS_SAFETY) != 0u);
    CHECK((verdict.passed_mask & EFR32_GATE_RF_MARGIN) != 0u);
    CHECK((verdict.passed_mask & EFR32_GATE_UART_PARITY) != 0u);
    CHECK((verdict.passed_mask & EFR32_GATE_WS_DELIVERY) != 0u);

    /* Slow IAS alert (> 2500 ms) must fail G4 */
    efr32_test_harness_arm_ias_trigger(&th, 10000UL);
    efr32_test_harness_on_ias_notif(&th, 13000UL);
    efr32_test_harness_evaluate(&th, &zcl, &mux, &ws, &verdict);
    CHECK((verdict.passed_mask & EFR32_GATE_IAS_SAFETY) == 0u);
    CHECK(verdict.overall_pass == 0u);

    /* Poor RF RSSI (< -80 dBm) must fail G5 */
    efr32_test_harness_on_rf_sample(&th, 210u, -88);
    efr32_test_harness_evaluate(&th, &zcl, &mux, &ws, &verdict);
    CHECK((verdict.passed_mask & EFR32_GATE_RF_MARGIN) == 0u);

    return 0;
}

static int verify_sync_golden(const char *path)
{
    char *txt;
    char hex[128];
    uint8_t raw[EFR32_SYNC_FRAME_BYTES];
    size_t len;
    efr32_sync_frame_t f;
    efr32_vitals_payload_t v;
    efr32_zigbee_status_t st;

    txt = read_file_text(path, NULL);
    CHECK(txt != NULL);

    CHECK(find_json_hex_field(txt, "vitals_frame_hex", hex, sizeof(hex)) == 1);
    CHECK(hex_to_bytes(hex, raw, sizeof(raw), &len) == 0);
    CHECK(len == EFR32_SYNC_FRAME_BYTES);
    CHECK(efr32_sync_decode_raw(raw, &f) == 0);
    CHECK(efr32_sync_unpack_vitals(&f, &v) == 0);
    CHECK(v.vital_state == VITAL_STATE_DEEP);

    CHECK(find_json_hex_field(txt, "zigbee_status_frame_hex", hex, sizeof(hex)) == 1);
    CHECK(hex_to_bytes(hex, raw, sizeof(raw), &len) == 0);
    CHECK(efr32_sync_decode_raw(raw, &f) == 0);
    CHECK(efr32_sync_unpack_zigbee_status(&f, &st) == 0);
    CHECK((st.flags & EFR32_ZB_FLAG_JOINED) != 0u);

    free(txt);
    printf("PASS: sync_proto_golden.json verified (EFR32_Zigbee wire parity)\n");
    return 0;
}

static int verify_host_frame_golden(const char *path)
{
    char *txt;
    const char *p;
    uint8_t buf[HOST_FRAME_MAX_WIRE];
    uint8_t payload_buf[HOST_FRAME_MAX_PAYLOAD];
    host_frame_decoder_t dec;
    host_frame_t hf;
    char hex[HOST_FRAME_MAX_WIRE * 2u + 8u];
    size_t len;
    size_t i;
    int valid_checked;

    txt = read_file_text(path, NULL);
    CHECK(txt != NULL);

    host_frame_decoder_init(&dec, payload_buf, HOST_FRAME_MAX_PAYLOAD);
    p = strstr(txt, "\"valid\"");
    CHECK(p != NULL);
    valid_checked = 0;

    while ((p = strstr(p, "\"frame_hex\"")) != NULL) {
        const char *inv;
        inv = strstr(txt, "\"invalid\"");
        if ((inv != NULL) && (p > inv)) {
            break;
        }
        CHECK(find_json_hex_field(p, "frame_hex", hex, sizeof(hex)) == 1);
        CHECK(hex_to_bytes(hex, buf, sizeof(buf), &len) == 0);
        host_frame_decoder_reset(&dec);
        {
            int got;
            got = 0;
            for (i = 0u; i < len; i++) {
                if (host_frame_decoder_feed(&dec, buf[i], &hf) == 1) {
                    got = 1;
                }
            }
            CHECK(got == 1);
        }
        valid_checked++;
        p += 11;
    }
    CHECK(valid_checked >= 7);

    /* Verify garbage_and_resync stream emits 2 valid frames */
    p = strstr(txt, "\"bytes_hex\"");
    CHECK(p != NULL);
    CHECK(find_json_hex_field(p, "bytes_hex", hex, sizeof(hex)) == 1);
    CHECK(hex_to_bytes(hex, buf, sizeof(buf), &len) == 0);
    host_frame_decoder_reset(&dec);
    {
        int found;
        found = 0;
        for (i = 0u; i < len; i++) {
            if (host_frame_decoder_feed(&dec, buf[i], &hf) == 1) {
                found++;
            }
            while (host_frame_decoder_drain(&dec, &hf) == 1) {
                found++;
            }
        }
        CHECK(found == 2);
    }

    free(txt);
    printf("PASS: host_frame_golden.json verified (%d valid + resync stream)\n", valid_checked);
    return 0;
}

static int dump_samples(int mode)
{
    zcl_efr32_state_t zcl;
    zcl_efr32_snapshot_t snap;
    efr32_uart_mux_t mux;
    efr32_uart_mux_rx_t rx;
    ws_codec_state_t ws;
    efr32_test_harness_t th;
    char out[1280];
    uint8_t b1[1];
    uint8_t b2[2];
    uint8_t b4[4];
    uint8_t rep[16];
    uint16_t rep_len;
    uint8_t hf[64];
    size_t hf_len;
    size_t i;

    zcl_efr32_init(&zcl);
    efr32_uart_mux_init(&mux);
    ws_codec_init(&ws);
    efr32_test_harness_start(&th, EFR32_TEST_MODE_FULL_HIL, 1u, 1000UL);
    efr32_test_harness_on_permit_join(&th, 1000UL);
    efr32_test_harness_on_device_join(&th, 0x2201u, 2500UL);
    efr32_test_harness_on_ias_enrolled(&th);
    efr32_test_harness_arm_ias_trigger(&th, 3000UL);

    b1[0] = 1u;
    (void)zcl_efr32_on_report_attr(&zcl, 0x2201u, 1u, ZCL_EFR32_CLUSTER_OCCUPANCY, 0x0000u, b1, 1u, 230u, -44, 3100UL);
    wr_f32_le(b4, 65.4f);
    (void)zcl_efr32_on_report_attr(&zcl, 0x2201u, 1u, ZCL_EFR32_CLUSTER_ANALOG_IN, 0x0055u, b4, 4u, 230u, -44, 3110UL);
    wr_f32_le(b4, 14.2f);
    (void)zcl_efr32_on_report_attr(&zcl, 0x2201u, 2u, ZCL_EFR32_CLUSTER_ANALOG_IN, 0x0055u, b4, 4u, 230u, -44, 3120UL);
    wr_f32_le(b4, 91.0f);
    (void)zcl_efr32_on_report_attr(&zcl, 0x2201u, 3u, ZCL_EFR32_CLUSTER_ANALOG_IN, 0x0055u, b4, 4u, 230u, -44, 3130UL);
    wr_u16_le(b2, VITAL_STATE_LIGHT);
    (void)zcl_efr32_on_report_attr(&zcl, 0x2201u, 4u, ZCL_EFR32_CLUSTER_MULTISTATE, 0x0055u, b2, 2u, 230u, -44, 3140UL);
    (void)zcl_efr32_on_ias_zone_notif(&zcl, 0x2201u, 5u, 0u, 230u, -44, 3200UL);
    efr32_test_harness_on_ias_notif(&th, 3200UL);
    wr_u16_le(b2, ZCL_EFR32_AWAKE_NONE);
    (void)zcl_efr32_on_report_attr(&zcl, 0x2201u, 6u, ZCL_EFR32_CLUSTER_MULTISTATE, 0x0055u, b2, 2u, 230u, -44, 3210UL);
    efr32_test_harness_on_rf_sample(&th, 230u, -44);

    (void)host_ctrl_encode_reply(rep, sizeof(rep), HOST_CTRL_CMD_PING, 1u, HOST_CTRL_STATUS_OK, NULL, 0u, &rep_len);
    (void)host_frame_encode(hf, sizeof(hf), HOST_STREAM_CONTROL, 1u, rep, rep_len, &hf_len);
    for (i = 0u; i < hf_len; i++) {
        (void)efr32_uart_mux_feed_byte(&mux, hf[i], 3300UL, &rx);
    }
    (void)host_ctrl_encode_reply(rep, sizeof(rep), HOST_CTRL_CMD_GET_VERSION, 2u, HOST_CTRL_STATUS_OK, NULL, 0u, &rep_len);
    (void)host_frame_encode(hf, sizeof(hf), HOST_STREAM_CONTROL, 2u, rep, rep_len, &hf_len);
    for (i = 0u; i < hf_len; i++) {
        (void)efr32_uart_mux_feed_byte(&mux, hf[i], 3310UL, &rx);
    }

    zcl_efr32_snapshot(&zcl, &snap);
    CHECK(ws_codec_format_vitals_json(&ws, &snap, out, sizeof(out)) > 0u);
    if (mode == 1) {
        puts(out);
        return 0;
    }
    CHECK(efr32_test_harness_format_json(&th, &zcl, &mux, &ws, out, sizeof(out)) > 0u);
    puts(out);
    return 0;
}

static int test_dtc_debug_and_persist(void)
{
    uint16_t d[GW_DTC_WORDS];
    gw_dtc_status_t dstat;
    gw_dtc_slot_t slot;
    gw_debug_monitor_t snap;
    gw_persist_state_t st;
    uint32_t prof_l[GW_PROF_SLOTS];
    uint32_t prof_m[GW_PROF_SLOTS];
    uint8_t recovered = 0u;
    uint8_t pick = 0u;
    char json_buf[1536];
    uint16_t k = 0u;

    /* 1. DTC fixed slots, repeat idempotency, saturation, MIL latch across reboot */
    gw_dtc_clear_all(d);
    CHECK(gw_dtc_code_bit(GW_DTC_NONE) == 0u);
    CHECK(gw_dtc_code_bit(GW_DTC_WDT_OR_PANIC_RESET) != 0u);
    CHECK(strcmp(gw_dtc_code_name(GW_DTC_WDT_OR_PANIC_RESET), "WDT_OR_PANIC_RESET") == 0);

    CHECK(gw_dtc_raise(d, GW_DTC_WIFI_STA_DISCONNECT, 201u, 3u, 0u) == 1u);
    CHECK(gw_dtc_raise(d, GW_DTC_WIFI_STA_DISCONNECT, 202u, 3u, 0u) == 0u); /* already active */
    gw_dtc_get_status(d, &dstat);
    CHECK(dstat.mil_on == 1u);
    CHECK(dstat.active_count == 1u);
    CHECK(dstat.stored_count == 1u);
    CHECK(dstat.critical_count == 0u);

    /* Deactivate on reboot: non-critical fault turns MIL off, history stays latched */
    CHECK(gw_dtc_deactivate_all(d) == 1u);
    gw_dtc_get_status(d, &dstat);
    CHECK(dstat.mil_on == 0u);
    CHECK(dstat.active_count == 0u);
    CHECK(dstat.stored_count == 1u);

    /* Critical fault keeps MIL ON even after reboot deactivation until explicit clear */
    CHECK(gw_dtc_raise(d, GW_DTC_WDT_OR_PANIC_RESET, 6u, 4u, 1u) == 1u);
    CHECK(gw_dtc_deactivate_all(d) == 1u);
    gw_dtc_get_status(d, &dstat);
    CHECK(dstat.mil_on == 1u);
    CHECK(dstat.active_count == 0u);
    CHECK(dstat.critical_count == 1u);

    /* Occurrence counter saturates cleanly at GW_DTC_COUNT_MAX (126) */
    for (k = 0u; k < 140u; k++) {
        (void)gw_dtc_raise(d, GW_DTC_EFR32_LINK_STALE, 65u, 5u, 0u);
        (void)gw_dtc_clear_active(d, GW_DTC_EFR32_LINK_STALE);
    }
    CHECK(gw_dtc_get_slot(d, 3u, &slot) == 1u);
    CHECK(slot.code == GW_DTC_EFR32_LINK_STALE);
    CHECK(slot.count == GW_DTC_COUNT_MAX);
    CHECK(slot.detail == 65u);

    gw_dtc_clear_all(d);
    gw_dtc_get_status(d, &dstat);
    CHECK(dstat.mil_on == 0u);
    CHECK(dstat.stored_count == 0u);

    /* 2. Sequence-locked debug monitor & profiler */
    g_gw_debug_monitor.seq = 0UL;
    gw_debug_monitor_count_loop();
    gw_debug_monitor_begin();
    CHECK(gw_debug_monitor_read_coherent(&snap, 2u) == 0u); /* odd seq MUST fail coherent read */
    g_gw_debug_monitor.zb_formed = 1u;
    g_gw_debug_monitor.zb_pan_id = 0x8302u;
    g_gw_debug_monitor.zb_channel = 13u;
    g_gw_debug_monitor.free_heap_bytes = 123456UL;
    gw_debug_monitor_end();
    CHECK(gw_debug_monitor_read_coherent(&snap, 4u) == 1u);
    CHECK(snap.zb_formed == 1u);
    CHECK(snap.zb_pan_id == 0x8302u);
    CHECK(snap.free_heap_bytes == 123456UL);

    gw_prof_reset();
    gw_prof_record_us(GW_PROF_SLOT_ZCL_REPORT, 250UL);
    gw_prof_record_us(GW_PROF_SLOT_ZCL_REPORT, 110UL);
    CHECK(g_gw_prof_last_us[GW_PROF_SLOT_ZCL_REPORT] == 110UL);
    CHECK(g_gw_prof_max_us[GW_PROF_SLOT_ZCL_REPORT] == 250UL);

    /* 3. Versioned CRC-32 persistent store, A/B selection, dirty power loss & clean reboot */
    gw_persist_state_init(&st);
    CHECK(gw_persist_verify_identity(&st.id) == 1u);
    CHECK(gw_persist_verify_life(&st.life) == 1u);
    CHECK(gw_persist_verify_diag(&st.diag) == 1u);
    CHECK(gw_persist_verify_cfg(&st.cfg) == 1u);

    /* Tampering payload or commit sentinel MUST fail verification */
    st.id.flash_mb = 99u;
    CHECK(gw_persist_verify_identity(&st.id) == 0u);
    gw_persist_identity_defaults(&st.id);
    st.life.boot_count = 999UL;
    CHECK(gw_persist_verify_life(&st.life) == 0u);
    gw_persist_life_defaults(&st.life);
    st.life.commit_magic = 0x1234u;
    CHECK(gw_persist_verify_life(&st.life) == 0u);
    gw_persist_life_defaults(&st.life);

    /* A/B ping-pong selects highest valid seq and flags recovery when one slot is corrupt */
    pick = gw_persist_select_ab(1u, 1u, 5UL, 1u, 1u, 8UL, &recovered);
    CHECK((pick == GW_PERSIST_SLOT_B) && (recovered == 0u));
    pick = gw_persist_select_ab(1u, 0u, 9UL, 1u, 1u, 8UL, &recovered);
    CHECK((pick == GW_PERSIST_SLOT_B) && (recovered == 1u));

    /* Boot 1 (power-on): clean boot_count=1, no dirty power loss */
    (void)gw_persist_on_boot(&st, GW_RESET_REASON_POWERON, 0u);
    CHECK(st.life.boot_count == 1UL);
    gw_dtc_get_status(st.diag.dtc_words, &dstat);
    CHECK(dstat.stored_count == 0u);

    /* Boot 2 without clean shutdown + POWERON -> MUST raise GW_DTC_DIRTY_POWER_LOSS */
    CHECK(gw_persist_on_boot(&st, GW_RESET_REASON_POWERON, 0u) == 1u);
    CHECK(st.life.boot_count == 2UL);
    gw_dtc_get_status(st.diag.dtc_words, &dstat);
    CHECK((dstat.active_mask & gw_dtc_code_bit(GW_DTC_DIRTY_POWER_LOSS)) != 0u);

    /* Clean shutdown + Boot 3 -> clears dirty flag, does NOT raise dirty power loss again */
    gw_dtc_clear_all(st.diag.dtc_words);
    gw_persist_mark_clean_shutdown(&st, 120UL);
    CHECK(gw_persist_on_boot(&st, GW_RESET_REASON_SW, 0u) == 0u);
    CHECK(st.life.boot_count == 3UL);
    CHECK(st.life.total_uptime_s == 120UL);

    /* Abnormal WDT reset -> MUST raise critical GW_DTC_WDT_OR_PANIC_RESET */
    CHECK(gw_persist_on_boot(&st, GW_RESET_REASON_TASK_WDT, 0u) == 1u);
    gw_dtc_get_status(st.diag.dtc_words, &dstat);
    CHECK((dstat.active_mask & gw_dtc_code_bit(GW_DTC_WDT_OR_PANIC_RESET)) != 0u);
    CHECK(dstat.critical_count == 1u);

    /* Auto-FTIME UTC sync rejects pre-2020 and accepts valid epoch */
    CHECK(gw_persist_sync_utc(&st, 1000UL) == 0u);
    CHECK(gw_persist_sync_utc(&st, 1797150000UL) == 1u);
    CHECK(st.life.utc_synced == 1u);

    /* JSON formatters succeed cleanly */
    CHECK(gw_persist_format_info_json(&st, 15UL, json_buf, sizeof(json_buf)) > 0u);
    CHECK(strstr(json_buf, "\"fw\":\"" ESP32_ROUTER_FW_VER_STR "\"") != NULL);
    CHECK(gw_persist_format_diag_json(&st, json_buf, sizeof(json_buf)) > 0u);
    CHECK(strstr(json_buf, "WDT_OR_PANIC_RESET") != NULL);
    for (k = 0u; k < GW_PROF_SLOTS; k++) {
        prof_l[k] = g_gw_prof_last_us[k];
        prof_m[k] = g_gw_prof_max_us[k];
    }
    CHECK(gw_persist_format_debug_json(&snap, prof_l, prof_m, json_buf, sizeof(json_buf)) > 0u);
    CHECK(strstr(json_buf, "\"ZCL_REPORT\"") != NULL);

    return 0;
}

typedef struct {
    uint8_t  tx_buf[4096];
    size_t   tx_len;
    uint32_t ascii_count;
    uint32_t mode_on_count;
    uint32_t mode_off_count;
    uint32_t cli_rx_count;
    uint8_t  last_post_action;
} usb_test_sink_t;

static size_t usb_test_write(const uint8_t *data, size_t len, void *user)
{
    usb_test_sink_t *s = (usb_test_sink_t *)user;
    size_t space = sizeof(s->tx_buf) - s->tx_len;
    size_t take = (len < space) ? len : space;

    if (take > 0u) {
        memcpy(&s->tx_buf[s->tx_len], data, take);
        s->tx_len += take;
    }
    return take;
}

static void usb_test_mode(uint8_t framed, void *user)
{
    usb_test_sink_t *s = (usb_test_sink_t *)user;
    if (framed != 0u) {
        s->mode_on_count++;
    } else {
        s->mode_off_count++;
    }
}

static void usb_test_ascii(uint8_t byte, void *user)
{
    usb_test_sink_t *s = (usb_test_sink_t *)user;
    (void)byte;
    s->ascii_count++;
}

static void usb_test_cli(const uint8_t *data, uint16_t len, void *user)
{
    usb_test_sink_t *s = (usb_test_sink_t *)user;
    (void)data;
    (void)len;
    s->cli_rx_count++;
}

static void usb_test_post(uint8_t action, void *user)
{
    usb_test_sink_t *s = (usb_test_sink_t *)user;
    s->last_post_action = action;
}

static int test_usb_host_link_and_flutter_cmds(void)
{
    usb_host_link_t link;
    usb_host_link_cb_t cb;
    usb_test_sink_t sink;
    uint8_t req_pay[32];
    uint16_t req_len = 0u;
    uint8_t wire[128];
    size_t wire_len = 0u;
    host_frame_decoder_t rx_dec;
    uint8_t rx_pay[1024];
    host_frame_t rf;
    host_ctrl_reply_t rep;
    uint8_t streams_seen[8];
    size_t streams_n = 0u;
    size_t i = 0u;
    uint8_t sync32[EFR32_SYNC_FRAME_BYTES];
    ws_codec_state_t ws;
    char ws_out[256];
    static const uint8_t k_ping[3] = { 'E', 'X', 'O' };

    memset(&sink, 0, sizeof(sink));
    memset(&cb, 0, sizeof(cb));
    cb.write_fn = usb_test_write;
    cb.on_mode_change = usb_test_mode;
    cb.on_ascii_byte = usb_test_ascii;
    cb.on_cli_rx = usb_test_cli;
    cb.on_post_tx = usb_test_post;
    cb.user = &sink;

    usb_host_link_init(&link, &cb);
    usb_host_link_set_rcp_version(&link, "ot_rcp-h2-test");
    CHECK(link.framed_active == 0u);

    /* Plain ASCII passes cleanly before framed activation */
    usb_host_link_feed_byte(&link, (uint8_t)'h', 10UL);
    usb_host_link_feed_byte(&link, (uint8_t)'i', 11UL);
    CHECK(sink.ascii_count == 2UL);
    CHECK(link.framed_active == 0u);

    /* First valid 0xA55A PING engages framed mode and echoes body */
    CHECK(host_ctrl_encode_req(req_pay, sizeof(req_pay), HOST_CTRL_CMD_PING, 7u, k_ping, 3u, &req_len) == 0);
    CHECK(host_frame_encode(wire, sizeof(wire), HOST_STREAM_CONTROL, 0u, req_pay, req_len, &wire_len) == 0);
    for (i = 0u; i < wire_len; i++) {
        usb_host_link_feed_byte(&link, wire[i], 20UL);
    }
    CHECK(link.framed_active == 1u);
    CHECK(sink.mode_on_count == 1UL);
    CHECK(usb_host_link_poll_tx(&link, 512u) > 0u);

    host_frame_decoder_init(&rx_dec, rx_pay, (uint16_t)sizeof(rx_pay));
    for (i = 0u; i < sink.tx_len; i++) {
        if (host_frame_decoder_feed(&rx_dec, sink.tx_buf[i], &rf) == 1) {
            CHECK(rf.stream == HOST_STREAM_CONTROL);
            CHECK(host_ctrl_decode_reply(rf.payload, rf.len, &rep) == 0);
            CHECK((rep.cmd & ~HOST_CTRL_REPLY_FLAG) == HOST_CTRL_CMD_PING);
            CHECK(rep.req_id == 7u);
            CHECK(rep.status == HOST_CTRL_STATUS_OK);
            CHECK((rep.body_len == 3u) && (memcmp(rep.body, k_ping, 3u) == 0));
        }
    }

    /* Strict TX priority: push Log, Telemetry, Relay, then GET_VERSION Control -> Control must drain first */
    sink.tx_len = 0u;
    memset(sync32, 0x55, sizeof(sync32));
    CHECK(usb_host_link_push_log(&link, "boot log", 8u) == 1u);
    CHECK(usb_host_link_push_telemetry(&link, "{\"k\":\"gw_status\"}", 17u) == 1u);
    for (i = 0u; i < (USB_LINK_RELAY_DEPTH + 2u); i++) {
        CHECK(usb_host_link_push_relay(&link, sync32, (uint16_t)sizeof(sync32)) == 1u);
    }
    CHECK(link.tx_drops_relay == 2UL);

    CHECK(host_ctrl_encode_req(req_pay, sizeof(req_pay), HOST_CTRL_CMD_GET_VERSION, 8u, NULL, 0u, &req_len) == 0);
    CHECK(host_frame_encode(wire, sizeof(wire), HOST_STREAM_CONTROL, 1u, req_pay, req_len, &wire_len) == 0);
    for (i = 0u; i < wire_len; i++) {
        usb_host_link_feed_byte(&link, wire[i], 30UL);
    }
    while (usb_host_link_poll_tx(&link, 256u) > 0u) {
    }
    host_frame_decoder_reset(&rx_dec);
    for (i = 0u; i < sink.tx_len; i++) {
        if (host_frame_decoder_feed(&rx_dec, sink.tx_buf[i], &rf) == 1) {
            if (streams_n < sizeof(streams_seen)) {
                streams_seen[streams_n++] = rf.stream;
            }
        }
    }
    CHECK(streams_n >= 4u);
    CHECK(streams_seen[0] == HOST_STREAM_CONTROL);
    CHECK(streams_seen[1] == HOST_STREAM_RELAY);

    /* EXIT_FRAMED transmits OK reply first, then restores ASCII mode */
    sink.tx_len = 0u;
    CHECK(host_ctrl_encode_req(req_pay, sizeof(req_pay), USB_CTRL_CMD_EXIT_FRAMED, 9u, NULL, 0u, &req_len) == 0);
    CHECK(host_frame_encode(wire, sizeof(wire), HOST_STREAM_CONTROL, 2u, req_pay, req_len, &wire_len) == 0);
    for (i = 0u; i < wire_len; i++) {
        usb_host_link_feed_byte(&link, wire[i], 40UL);
    }
    CHECK(link.framed_active == 1u); /* still framed until reply finishes TX */
    CHECK(usb_host_link_poll_tx(&link, 512u) > 0u);
    CHECK(link.framed_active == 0u);
    CHECK(sink.mode_off_count == 1UL);

    /* EFR32_Flutter extended HomeControllerService command parity */
    ws_codec_init(&ws);
    CHECK(ws_codec_handle_client_json(&ws, "{\"cmd\":\"room.add\",\"device_id\":\"r1\"}", 35u, ws_out, sizeof(ws_out)) > 0u);
    CHECK(strstr(ws_out, "\"hub_cmd.ack\"") != NULL);
    CHECK(ws_codec_handle_client_json(&ws, "{\"cmd\":\"ir.tx\",\"target\":\"ac_bed\"}", 33u, ws_out, sizeof(ws_out)) > 0u);
    CHECK(strstr(ws_out, "\"ac_bed\"") != NULL);

    return 0;
}

static int verify_zcl_exo_mfg_golden(const char *path)
{
    FILE *fp;
    char text[4096];
    size_t nread;
    const char *sec;
    const char *p;
    const char *q1;
    const char *q2;
    char hex_buf[128];
    uint8_t raw[64];
    size_t raw_len = 0u;
    uint8_t repack[64];
    zcl_exo_ext_telemetry_t ext;
    zcl_exo_ir_tx_t ir;

    fp = fopen(path, "rb");
    CHECK(fp != NULL);
    nread = fread(text, 1u, sizeof(text) - 1u, fp);
    fclose(fp);
    text[nread] = '\0';

    sec = strstr(text, "\"ext_telemetry\"");
    CHECK(sec != NULL);
    p = strstr(sec, "\"wire_hex\"");
    CHECK(p != NULL);
    q1 = strchr(p + 10, '"');
    CHECK(q1 != NULL);
    q1++;
    q2 = strchr(q1, '"');
    CHECK((q2 != NULL) && ((size_t)(q2 - q1) < sizeof(hex_buf)));
    memcpy(hex_buf, q1, (size_t)(q2 - q1));
    hex_buf[q2 - q1] = '\0';
    CHECK(hex_to_bytes(hex_buf, raw, sizeof(raw), &raw_len) == 0);
    CHECK(raw_len == ZCL_EXO_EXT_TELEM_BYTES);
    CHECK(zcl_exo_unpack_ext_telemetry(raw, raw_len, &ext) == 0);
    CHECK((ext.posture == ZCL_EXO_POSTURE_LYING) && (ext.target_x_cm == -45) && (ext.target_y_cm == 185));
    CHECK((ext.hrv_rmssd_ms_x10 == 425u) && (ext.hrv_sdnn_ms_x10 == 610u) && (ext.hvac_pmv_band == -1));
    CHECK(zcl_exo_pack_ext_telemetry(&ext, repack) == 0);
    CHECK(memcmp(raw, repack, ZCL_EXO_EXT_TELEM_BYTES) == 0);

    sec = strstr(text, "\"ir_tx\"");
    CHECK(sec != NULL);
    p = strstr(sec, "\"wire_hex\"");
    CHECK(p != NULL);
    q1 = strchr(p + 10, '"');
    CHECK(q1 != NULL);
    q1++;
    q2 = strchr(q1, '"');
    CHECK((q2 != NULL) && ((size_t)(q2 - q1) < sizeof(hex_buf)));
    memcpy(hex_buf, q1, (size_t)(q2 - q1));
    hex_buf[q2 - q1] = '\0';
    CHECK(hex_to_bytes(hex_buf, raw, sizeof(raw), &raw_len) == 0);
    CHECK(raw_len == ZCL_EXO_IR_TX_BYTES);
    CHECK(zcl_exo_unpack_ir_tx(raw, raw_len, &ir) == 0);
    CHECK((ir.seq == 7u) && (ir.protocol == 2u) && (ir.temp_c == 24u) && (ir.code == 299509504UL));
    CHECK(zcl_exo_pack_ir_tx(&ir, repack) == 0);
    CHECK(memcmp(raw, repack, ZCL_EXO_IR_TX_BYTES) == 0);

    printf("PASS: zcl_exo_mfg_golden.json verified (0xFC00 ext_telemetry + ir_tx)\n");
    return 0;
}

static int test_zcl_exo_mfg_and_ext_fail_closed(void)
{
    zcl_exo_ext_telemetry_t in;
    zcl_exo_ext_telemetry_t out;
    uint8_t wire[ZCL_EXO_EXT_TELEM_BYTES];
    uint8_t cli_wire[ZCL_EXO_ZONE_CLI_MAX_BYTES];
    zcl_efr32_state_t zcl;
    zcl_efr32_snapshot_t snap;
    ws_codec_state_t ws;
    char jbuf[1280];
    uint8_t b1[1];
    uint8_t b4[4];

    memset(&in, 0, sizeof(in));
    in.flags = (uint8_t)(ZCL_EXO_FLAG_TARGET_XY_VALID | ZCL_EXO_FLAG_PMV_VALID |
                         ZCL_EXO_FLAG_CO_SLEEP_GUARDED | ZCL_EXO_FLAG_CO_SLEEP_SEPARATED |
                         ZCL_EXO_FLAG_RESP_PAUSE);
    in.posture = ZCL_EXO_POSTURE_LYING;
    in.active_zone_type = 1u;
    in.state_confidence = 90u;
    in.hvac_pmv_band = -1;
    in.target_x_cm = -45;
    in.target_y_cm = 185;
    in.hrv_rmssd_ms_x10 = 425u;
    in.hrv_sdnn_ms_x10 = 610u;
    in.ddisp_um_x10 = 1850;
    in.co_sleep_count = 2u;
    in.branch_id = 2u;
    in.co_sleepers[0].occupied = 1u;
    in.co_sleepers[0].hr_bpm = 62u;
    in.co_sleepers[0].rr_rpm = 14u;
    in.co_sleepers[0].vital_state = VITAL_STATE_DEEP;
    in.co_sleepers[0].posture = ZCL_EXO_POSTURE_LYING;
    in.co_sleepers[0].spatially_separated = 1u;
    in.co_sleepers[1].occupied = 1u;
    in.co_sleepers[1].hr_bpm = 68u;
    in.co_sleepers[1].rr_rpm = 15u;
    in.co_sleepers[1].vital_state = VITAL_STATE_LIGHT;
    in.co_sleepers[1].posture = ZCL_EXO_POSTURE_LYING;
    in.co_sleepers[1].spatially_separated = 1u;

    CHECK(zcl_exo_pack_ext_telemetry(&in, wire) == 0);
    CHECK(zcl_exo_unpack_ext_telemetry(wire, sizeof(wire), &out) == 0);
    wire[ZCL_EXO_EXT_TELEM_BYTES - 1u] ^= 0x80u;
    CHECK(zcl_exo_unpack_ext_telemetry(wire, sizeof(wire), &out) < 0);
    CHECK(zcl_exo_pack_zone_cli("\001bad", cli_wire, sizeof(cli_wire)) == 0u);
    CHECK(zcl_exo_pack_zone_cli("FLASH ZONES\n", cli_wire, sizeof(cli_wire)) == 11u);

    /* Occupied + high quality -> full 2nd-gen telemetry serialized to Flutter JSON */
    zcl_efr32_init(&zcl);
    ws_codec_init(&ws);
    b1[0] = 1u;
    CHECK(zcl_efr32_on_report_attr(&zcl, 0x2201u, 1u, ZCL_EFR32_CLUSTER_OCCUPANCY, 0x0000u, b1, 1u, 220u, -45, 1000UL) == 1);
    wr_f32_le(b4, 92.0f);
    CHECK(zcl_efr32_on_report_attr(&zcl, 0x2201u, 3u, ZCL_EFR32_CLUSTER_ANALOG_IN, 0x0055u, b4, 4u, 220u, -45, 1010UL) == 1);
    CHECK(zcl_efr32_on_exo_ext_telemetry(&zcl, 0x2201u, &out, 220u, -45, 1020UL) == 1);
    zcl_efr32_snapshot(&zcl, &snap);
    CHECK((snap.posture == ZCL_EXO_POSTURE_LYING) && (snap.has_target_xy == 1u));
    CHECK((snap.hrv_rmssd_ms_x10 == 425u) && (snap.hrv_sdnn_ms_x10 == 610u) && (snap.resp_pause_flag == 1u));
    CHECK((snap.has_pmv == 1u) && (snap.hvac_pmv_band == -1) && (snap.co_sleep_count == 2u));
    CHECK(ws_codec_format_vitals_json(&ws, &snap, jbuf, sizeof(jbuf)) > 0u);
    CHECK(strstr(jbuf, "\"posture\":\"Lying\"") != NULL);
    CHECK(strstr(jbuf, "\"target_x_cm\":-45") != NULL);
    CHECK(strstr(jbuf, "\"hrv_rmssd_ms\":42.5") != NULL);
    CHECK(strstr(jbuf, "\"hvac_pmv_band\":-1") != NULL);
    CHECK(strstr(jbuf, "\"co_sleepers\":[{") != NULL);

    /* Low quality (< 25%) -> MUST withhold HRV and resp_pause_flag */
    wr_f32_le(b4, 15.0f);
    CHECK(zcl_efr32_on_report_attr(&zcl, 0x2201u, 3u, ZCL_EFR32_CLUSTER_ANALOG_IN, 0x0055u, b4, 4u, 220u, -45, 1030UL) == 1);
    zcl_efr32_snapshot(&zcl, &snap);
    CHECK((snap.hrv_rmssd_ms_x10 == 0u) && (snap.hrv_sdnn_ms_x10 == 0u) && (snap.resp_pause_flag == 0u));

    /* Unoccupied -> MUST fail closed: posture UNKNOWN, no target_xy, no co_sleepers, HRV=0 */
    b1[0] = 0u;
    CHECK(zcl_efr32_on_report_attr(&zcl, 0x2201u, 1u, ZCL_EFR32_CLUSTER_OCCUPANCY, 0x0000u, b1, 1u, 220u, -45, 1040UL) == 1);
    zcl_efr32_snapshot(&zcl, &snap);
    CHECK((snap.posture == ZCL_EXO_POSTURE_UNKNOWN) && (snap.has_target_xy == 0u));
    CHECK((snap.target_x_cm == ZCL_EXO_COORD_INVALID) && (snap.co_sleep_count == 0u));
    CHECK((snap.has_pmv == 1u) && (snap.hvac_pmv_band == -1)); /* room PMV persists when empty */

    return 0;
}

static int test_zb_mesh_and_edge_rules(void)
{
    zb_mesh_registry_t reg;
    edge_rules_engine_t eng;
    zcl_efr32_snapshot_t snap;
    edge_rule_fire_t fires[EDGE_RULES_MAX];
    static const uint8_t ieee_coord[8] = { 0x10u, 0x20u, 0x30u, 0x40u, 0x50u, 0x60u, 0x70u, 0x80u };
    static const uint8_t ieee_radar[8] = { 0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u, 0x77u, 0x88u };
    static const uint8_t ieee_plug[8]  = { 0xA1u, 0xB2u, 0xC3u, 0xD4u, 0xE5u, 0xF6u, 0x07u, 0x08u };
    uint16_t rtt_ms = 0u;
    uint8_t r_fall = 0u;
    uint8_t r_bed = 0u;
    char jbuf[2048];
    size_t n;

    zb_mesh_init(&reg);
    CHECK(zb_mesh_upsert_device(&reg, 0x0000u, ieee_coord, ZB_ROLE_COORDINATOR, ZB_DEV_GENERIC, "Coordinator-S3H2", 1000UL) == 0);
    CHECK(zb_mesh_upsert_device(&reg, 0x1234u, ieee_radar, ZB_ROLE_ROUTER, ZB_DEV_RADAR, "Bedroom-Radar", 1100UL) == 1);
    CHECK(zb_mesh_upsert_device(&reg, 0x5678u, ieee_plug,  ZB_ROLE_ROUTER, ZB_DEV_SMART_PLUG, "Hallway-Plug", 1200UL) == 2);
    CHECK(zb_mesh_device_count(&reg, 1u) == 3u);
    CHECK(zb_mesh_router_count(&reg) == 2u);

    /* RF RX + RTT ping EMA + WS RTT + ZDO neighbor LQI topology */
    zb_mesh_on_rx(&reg, 0x1234u, 240u, -42, 1300UL);
    zb_mesh_mark_ping_sent(&reg, 0x1234u, 2000UL);
    CHECK(zb_mesh_on_ping_reply(&reg, 0x1234u, 2024UL, &rtt_ms) == 0);
    CHECK(rtt_ms == 24u);
    zb_mesh_mark_ping_sent(&reg, 0x1234u, 3000UL);
    CHECK(zb_mesh_on_ping_reply(&reg, 0x1234u, 3040UL, &rtt_ms) == 0);
    CHECK(rtt_ms == 40u);
    CHECK(zb_mesh_find(&reg, 0x1234u)->max_rtt_ms == 40u);

    zb_mesh_record_ws_rtt(&reg, 6u);
    zb_mesh_record_e2e_us(&reg, 310UL);
    zb_mesh_begin_scan(&reg, 3100UL);
    CHECK(zb_mesh_upsert_neighbor(&reg, 0x0000u, 0x1234u, 240u, 1u, ZB_REL_CHILD, 1u, 1u) == 0);
    CHECK(zb_mesh_upsert_neighbor(&reg, 0x1234u, 0x5678u, 195u, 2u, ZB_REL_SIBLING, 1u, 0u) == 1);
    CHECK(zb_mesh_find(&reg, 0x5678u)->hop_count == 2u);

    n = zb_mesh_format_json(&reg, 0x6C4Du, 13u, 3200UL, jbuf, sizeof(jbuf));
    CHECK(n > 0u);
    CHECK(strstr(jbuf, "\"routers\":2") != NULL);
    CHECK(strstr(jbuf, "\"ws_rtt_last_ms\":6") != NULL);
    CHECK(strstr(jbuf, "\"e2e_zcl_to_ws_us\":310") != NULL);
    CHECK(strstr(jbuf, "\"dst\":\"0x5678\"") != NULL);

    /* Stale sweep (> 120 s) must mark silent devices offline but never Coordinator */
    CHECK(zb_mesh_tick_stale(&reg, 200000UL) == 2u);
    CHECK(zb_mesh_find(&reg, 0x0000u)->online == 1u);
    CHECK(zb_mesh_find(&reg, 0x1234u)->online == 0u);

    /* Deterministic local edge automation rules (transition-triggered + cooldown + fail-closed stale) */
    edge_rules_init(&eng);
    r_fall = edge_rules_add(&eng, EDGE_TRIG_FALL_ALERT, 0x5678u, 1u, EDGE_ACT_PLUG_ON, 15u);
    r_bed  = edge_rules_add(&eng, EDGE_TRIG_BED_EXIT,   0x5678u, 1u, EDGE_ACT_PLUG_TOGGLE, 10u);
    CHECK((r_fall == 1u) && (r_bed == 2u));

    memset(&snap, 0, sizeof(snap));
    snap.occupied = 1u;
    snap.link_stale = 1u;
    snap.fall_alert = 1u;
    /* Stale link MUST never fire local rules */
    CHECK(edge_rules_evaluate(&eng, &snap, 5000UL, fires, EDGE_RULES_MAX) == 0u);

    /* Fresh FALL_ALERT fires immediately */
    snap.link_stale = 0u;
    CHECK(edge_rules_evaluate(&eng, &snap, 6000UL, fires, EDGE_RULES_MAX) == 1u);
    CHECK((fires[0].rule_id == r_fall) && (fires[0].target_short == 0x5678u) && (fires[0].action == EDGE_ACT_PLUG_ON));

    /* Sustained fall (no rising edge) does NOT re-fire */
    CHECK(edge_rules_evaluate(&eng, &snap, 7000UL, fires, EDGE_RULES_MAX) == 0u);

    /* Clear then re-trigger inside 15 s cooldown MUST be blocked */
    snap.fall_alert = 0u;
    CHECK(edge_rules_evaluate(&eng, &snap, 8000UL, fires, EDGE_RULES_MAX) == 0u);
    snap.fall_alert = 1u;
    CHECK(edge_rules_evaluate(&eng, &snap, 10000UL, fires, EDGE_RULES_MAX) == 0u);

    /* After 15 s cooldown elapses -> fires again! */
    snap.fall_alert = 0u;
    (void)edge_rules_evaluate(&eng, &snap, 22000UL, fires, EDGE_RULES_MAX);
    snap.fall_alert = 1u;
    CHECK(edge_rules_evaluate(&eng, &snap, 23000UL, fires, EDGE_RULES_MAX) == 1u);

    /* Disable / delete rules & verify JSON */
    CHECK(edge_rules_set_enabled(&eng, r_bed, 0u) == 0);
    n = edge_rules_format_json(&eng, jbuf, sizeof(jbuf));
    CHECK(n > 0u);
    CHECK(strstr(jbuf, "\"trigger\":\"FALL_ALERT\"") != NULL);
    CHECK(strstr(jbuf, "\"fire_count\":2") != NULL);
    CHECK(edge_rules_delete(&eng, r_bed) == 0);

    return 0;
}

static int test_lan_plug_aws_and_ble_setup(void)
{
    lan_plug_registry_t reg;
    lan_plug_persist_blob_t blob;
    const lan_plug_entry_t *e;
    uint8_t id_tuya, id_ew, id_tasm, id_sh;
    char buf[2048];
    uint8_t pad[64];
    uint8_t frame[256];
    uint8_t fake_hmac[32];
    uint8_t fake_iv[12];
    uint8_t fake_tag[16];
    uint8_t payload[16];
    tuya_55aa_parsed_t p55;
    tuya_6699_parsed_t p66;
    aws_iot_state_t aws;
    aws_iot_cmd_t acmd;
    ble_setup_cmd_t bcmd;
    static const uint8_t mac6[6] = { 0x7Cu, 0x4Fu, 0xADu, 0x82u, 0xF4u, 0x90u };
    size_t n;

    /* 1. LAN Wi-Fi smart plug registry, IPv4 validation, virtual short addresses, secret redaction */
    lan_plug_registry_init(&reg);
    CHECK(lan_plug_validate_ipv4("192.168.1.45") == 1);
    CHECK(lan_plug_validate_ipv4("192.168.1.999") == 0);
    CHECK(lan_plug_validate_ipv4("192.168.1.1\r\nX") == 0);
    CHECK(lan_plug_add(&reg, LAN_PLUG_PROTO_TUYA, "bad.ip", 6668u, 1u, TUYA_VER_34, "Bad", "d1", "0123456789abcdef") == 0u);

    id_tuya = lan_plug_add(&reg, LAN_PLUG_PROTO_TUYA, "192.168.1.60", 0u, 1u, TUYA_VER_35, "Bed-Tuya", "eb123456", "SUPERSECRETKEY16");
    id_ew   = lan_plug_add(&reg, LAN_PLUG_PROTO_EWELINK, "192.168.1.61", 0u, 1u, 0u, "Lamp-eWe", "1000abcdef", "");
    id_tasm = lan_plug_add(&reg, LAN_PLUG_PROTO_TASMOTA, "192.168.1.62", 0u, 2u, 0u, "Fan-OBK", "", "");
    id_sh   = lan_plug_add(&reg, LAN_PLUG_PROTO_SHELLY, "192.168.1.63", 0u, 1u, 0u, "AC-Shelly", "", "");
    CHECK((id_tuya == 1u) && (id_ew == 2u) && (id_tasm == 3u) && (id_sh == 4u));
    CHECK(lan_plug_slot_to_virt_short(1u) == 0xFF01u);
    CHECK(lan_plug_virt_short_to_slot(0xFF01u) == 1u);
    CHECK(lan_plug_virt_short_to_slot(0x5678u) == 0u);

    /* JSON serializer MUST NEVER leak local_key in plaintext */
    lan_plug_record_result(&reg, id_tuya, 1u, LAN_PLUG_PWR_ON, 12u, 0, 5000UL);
    lan_plug_begin_scan(&reg, 5100UL);
    CHECK(lan_plug_upsert_discovered(&reg, LAN_PLUG_PROTO_TUYA, "192.168.1.77", 6668u, TUYA_VER_34, "bf9988", "Tuya-UDP", 5200UL) == 0);
    n = lan_plug_format_json(&reg, 6200UL, buf, sizeof(buf));
    CHECK(n > 0u);
    CHECK(strstr(buf, "\"has_key\":true") != NULL);
    CHECK(strstr(buf, "SUPERSECRETKEY16") == NULL);
    CHECK(strstr(buf, "\"virt_short\":\"0xFF01\"") != NULL);
    CHECK(strstr(buf, "\"dev_id\":\"bf9988\"") != NULL);

    /* Persist CRC-32 export/import and tamper detection */
    lan_plug_export_persist(&reg, &blob);
    lan_plug_registry_init(&reg);
    CHECK(lan_plug_import_persist(&reg, &blob) == 0);
    CHECK(strcmp(lan_plug_get(&reg, 1u)->ip, "192.168.1.60") == 0);
    blob.slots[0].port = 9999u; /* tamper */
    CHECK(lan_plug_import_persist(&reg, &blob) != 0);

    /* HTTP request codecs (OpenBeken/Tasmota, Shelly Gen2+, eWeLink DIY & LAN v2) */
    e = lan_plug_get(&reg, id_tasm);
    CHECK(lan_plug_build_tasmota_http(e, LAN_PLUG_ACT_ON, buf, sizeof(buf)) > 0u);
    CHECK(strstr(buf, "GET /cm?cmnd=Power2%20ON HTTP/1.1") != NULL);
    e = lan_plug_get(&reg, id_sh);
    CHECK(lan_plug_build_shelly_http(e, LAN_PLUG_ACT_OFF, buf, sizeof(buf)) > 0u);
    CHECK(strstr(buf, "GET /rpc/Switch.Set?id=0&on=false") != NULL);
    e = lan_plug_get(&reg, id_ew);
    CHECK(lan_plug_build_ewelink_http(e, LAN_PLUG_ACT_ON, NULL, NULL, buf, sizeof(buf)) > 0u);
    CHECK(strstr(buf, "POST /zeroconf/switch") != NULL && strstr(buf, "\"switch\":\"on\"") != NULL);
    CHECK(lan_plug_build_ewelink_http(e, LAN_PLUG_ACT_ON, "aXYxMjM=", "Y3QxMjM=", buf, sizeof(buf)) > 0u);
    CHECK(strstr(buf, "\"encrypt\":true") != NULL);

    /* Tuya PKCS#7, DP JSON, 55AA CRC-32 & HMAC-32, and 6699 AES-GCM framing */
    memset(payload, 0x41, 10u);
    n = lan_plug_pkcs7_pad(payload, 10u, pad, sizeof(pad));
    CHECK((n == 16u) && (lan_plug_pkcs7_unpad(pad, n) == 10u));
    pad[14] = 0x00u; /* inner padding byte mismatch (valid pad value 0x06 at tail) */
    CHECK(lan_plug_pkcs7_unpad(pad, n) == 0u);
    pad[15] = 0x99u;
    CHECK(lan_plug_pkcs7_unpad(pad, n) == 0u);

    e = lan_plug_get(&reg, id_tuya);
    CHECK(lan_plug_tuya_build_dp_json(e, 1u, 1797160000UL, buf, sizeof(buf)) > 0u);
    CHECK(strstr(buf, "\"protocol\":5") != NULL && strstr(buf, "\"1\":true") != NULL);

    memset(payload, 0, sizeof(payload));
    payload[4] = 0x77u;
    n = lan_plug_tuya_build_55aa_frame(42UL, TUYA_CMD_CONTROL, payload, 8u, NULL, frame, sizeof(frame));
    CHECK((n == 32u) && (lan_plug_tuya_parse_55aa_frame(frame, n, 0u, &p55) == 0));
    CHECK((p55.seq == 42UL) && (p55.cmd == TUYA_CMD_CONTROL) && (p55.retcode == 0u) && (p55.payload_len == 4u));
    frame[20] ^= 0xFFu; /* corrupt CRC-32 */
    CHECK(lan_plug_tuya_parse_55aa_frame(frame, n, 0u, &p55) != 0);

    memset(fake_hmac, 0xAB, sizeof(fake_hmac));
    n = lan_plug_tuya_build_55aa_frame(7UL, TUYA_CMD_CONTROL_NEW, payload, 8u, fake_hmac, frame, sizeof(frame));
    CHECK((n == 60u) && (lan_plug_tuya_parse_55aa_frame(frame, n, 1u, &p55) == 0));

    memset(fake_iv, 0x11, sizeof(fake_iv));
    memset(fake_tag, 0x22, sizeof(fake_tag));
    n = lan_plug_tuya_build_6699_frame(9UL, TUYA_CMD_CONTROL_NEW, fake_iv, payload, 12u, fake_tag, frame, sizeof(frame));
    CHECK((n == 62u) && (lan_plug_tuya_parse_6699_frame(frame, n, &p66) == 0));
    CHECK((p66.seq == 9UL) && (p66.aad_len == 14u) && (p66.ct_len == 12u));
    frame[n - 1u] ^= 0x01u; /* bad suffix */
    CHECK(lan_plug_tuya_parse_6699_frame(frame, n, &p66) != 0);

    CHECK(lan_plug_delete(&reg, id_sh) == 0);

    /* 2. Unique silicon Device ID, mDNS hostname & AWS IoT Core protocol */
    CHECK(aws_iot_format_device_id(mac6, buf, sizeof(buf)) == 15u);
    CHECK(strcmp(buf, "S3-7C4FAD82F490") == 0);
    aws_iot_state_init(&aws, buf);
    CHECK(aws_iot_format_mdns_host(mac6, buf, sizeof(buf)) == 15u);
    CHECK(strcmp(buf, "gw-7c4fad82f490") == 0);

    CHECK(aws_iot_validate_endpoint("abc123-ats.iot.ap-southeast-1.amazonaws.com") == 1);
    CHECK(aws_iot_validate_endpoint("bad host\n") == 0);
    CHECK(aws_iot_set_config(&aws, "bad host\n", 8883u, 1u) != 0);
    CHECK(aws_iot_set_config(&aws, "abc123-ats.iot.ap-southeast-1.amazonaws.com", 8883u, 1u) == 0);
    CHECK(aws_iot_is_provisioned(&aws) == 0); /* certs not yet loaded */
    aws.has_root_ca = 1u;
    aws.has_client_cert = 1u;
    aws.has_private_key = 1u;
    CHECK(aws_iot_is_provisioned(&aws) == 1);

    CHECK(aws_iot_topic_shadow_update(&aws, buf, sizeof(buf)) > 0u);
    CHECK(strcmp(buf, "$aws/things/S3-7C4FAD82F490/shadow/update") == 0);
    CHECK(aws_iot_topic_cmd(&aws, buf, sizeof(buf)) > 0u);
    CHECK(strcmp(buf, "gw/S3-7C4FAD82F490/cmd") == 0);

    CHECK(aws_iot_parse_command("gw/S3-7C4FAD82F490/cmd",
                                "{\"cmd\":\"lan_plug\",\"id\":2,\"act\":1,\"req_id\":\"r9\"}", 51u, &acmd) == 0);
    CHECK((acmd.type == AWS_CMD_LAN_PLUG) && (acmd.slot_id == 2u) && (acmd.action == 1u) && (strcmp(acmd.req_id, "r9") == 0));
    CHECK(aws_iot_parse_command("$aws/things/S3-7C4FAD82F490/shadow/update/delta",
                                "{\"state\":{\"lan_plug_3\":false}}", 31u, &acmd) == 0);
    CHECK((acmd.type == AWS_CMD_SHADOW_DELTA_LAN) && (acmd.slot_id == 3u) && (acmd.action == 0u));

    CHECK(aws_iot_format_shadow_reported(&aws, "0.6.0", 1u, 645u, 140u, 0u, 0u, 2u, 0x03u, 0x01u, buf, sizeof(buf)) > 0u);
    CHECK(strstr(buf, "\"device_id\":\"S3-7C4FAD82F490\"") != NULL && strstr(buf, "\"lan_plug_1\":true") != NULL);
    CHECK(aws_iot_format_status_json(&aws, "gw-7c4fad82f490", buf, sizeof(buf)) > 0u);
    CHECK(strstr(buf, "\"mdns_host\":\"gw-7c4fad82f490.local\"") != NULL);

    /* 3. Direct BLE Setup GATT parser & adv name */
    CHECK(ble_setup_format_adv_name(mac6, buf, sizeof(buf)) == 11u);
    CHECK(strcmp(buf, "Hub-GW-F490") == 0);
    CHECK(ble_setup_parse_cmd("wifi|MyHomeWiFi|SecretPass", 26u, &bcmd) == 0);
    CHECK((bcmd.op == BLE_SETUP_OP_WIFI) && (strcmp(bcmd.arg1, "MyHomeWiFi") == 0) && (strcmp(bcmd.arg2, "SecretPass") == 0));
    CHECK(ble_setup_parse_cmd("lan-plug-add|tuya|192.168.1.55|6668|1|34|Lamp|dev1|key16", 57u, &bcmd) == 0);
    CHECK((bcmd.op == BLE_SETUP_OP_LAN_PLUG_ADD) && (bcmd.proto == LAN_PLUG_PROTO_TUYA) && (bcmd.ver == 34u));
    CHECK(ble_setup_parse_cmd("lan-plug-add|bogus|192.168.1.55", 31u, &bcmd) != 0);
    CHECK(ble_setup_parse_cmd("invalid_op", 10u, &bcmd) != 0);
    CHECK(ble_setup_format_info_json("S3-7C4FAD82F490", "Hub-GW-F490", "gw-7c4fad82f490",
                                     "0.6.0", "192.168.1.20", 8765u, 1u, 0u, 0u, 1u, 0u, 0x6C4Du, 13u, buf, sizeof(buf)) > 0u);
    CHECK(strstr(buf, "\"adv_name\":\"Hub-GW-F490\"") != NULL);

    return 0;
}

int main(int argc, char **argv)
{
    if ((argc == 3) && (strcmp(argv[1], "--verify-sync-golden") == 0)) {
        return verify_sync_golden(argv[2]);
    }
    if ((argc == 3) && (strcmp(argv[1], "--verify-host-frame-golden") == 0)) {
        return verify_host_frame_golden(argv[2]);
    }
    if ((argc == 3) && (strcmp(argv[1], "--verify-zcl-exo-mfg-golden") == 0)) {
        return verify_zcl_exo_mfg_golden(argv[2]);
    }
    if ((argc == 2) && (strcmp(argv[1], "--dump-vitals-json") == 0)) {
        return dump_samples(1);
    }
    if ((argc == 2) && (strcmp(argv[1], "--dump-test-report") == 0)) {
        return dump_samples(2);
    }

    CHECK(test_bsp_v12() == 0);
    CHECK(test_uart_mux() == 0);
    CHECK(test_zcl_and_fail_closed() == 0);
    CHECK(test_ws_json_and_hil_harness() == 0);
    CHECK(test_dtc_debug_and_persist() == 0);
    CHECK(test_usb_host_link_and_flutter_cmds() == 0);
    CHECK(test_zcl_exo_mfg_and_ext_fail_closed() == 0);
    CHECK(test_zb_mesh_and_edge_rules() == 0);
    CHECK(test_lan_plug_aws_and_ble_setup() == 0);

    printf("PASS: test_gateway_core (BSP V1.2, UART mux, ZCL EP1-6 + 0xFC00, Mesh/RTT, Edge Rules, LAN Plugs, AWS IoT, BLE Setup, WS JSON, HIL, DTC/Persist, USB host_frame)\n");
    return 0;
}
