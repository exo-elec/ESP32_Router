/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 70_application/75_core
 * File         : 70_application/75_core/efr32_test_harness.c
 * Version      : 1.0
 *
 * Brief description:
 * Deterministic 7-gate EFR32 RF + HIL bench test grader and JSON report emitter.
 * Strict C89, zero heap.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#include "70_application/75_core/efr32_test_harness.h"

#include <string.h>

typedef struct {
    char   *buf;
    size_t  cap;
    size_t  pos;
    uint8_t overflow;
} rbuf_t;

static void rbuf_init(rbuf_t *rb, char *buf, size_t cap)
{
    rb->buf = buf;
    rb->cap = cap;
    rb->pos = 0u;
    rb->overflow = 0u;
    if ((buf != NULL) && (cap > 0u)) {
        buf[0] = '\0';
    } else {
        rb->overflow = 1u;
    }
}

static void rbuf_putc(rbuf_t *rb, char c)
{
    if ((rb->overflow != 0u) || (rb->pos + 1u >= rb->cap)) {
        rb->overflow = 1u;
        return;
    }
    rb->buf[rb->pos++] = c;
    rb->buf[rb->pos] = '\0';
}

static void rbuf_puts(rbuf_t *rb, const char *s)
{
    while ((s != NULL) && (*s != '\0')) {
        rbuf_putc(rb, *s);
        s++;
    }
}

static void rbuf_put_u32(rbuf_t *rb, uint32_t v)
{
    char tmp[12];
    size_t n;

    n = 0u;
    if (v == 0UL) {
        rbuf_putc(rb, '0');
        return;
    }
    while (v > 0UL) {
        tmp[n++] = (char)('0' + (v % 10UL));
        v /= 10UL;
    }
    while (n > 0u) {
        n--;
        rbuf_putc(rb, tmp[n]);
    }
}

static void rbuf_put_i32(rbuf_t *rb, int32_t v)
{
    uint32_t mag;

    if (v < 0) {
        rbuf_putc(rb, '-');
        mag = (uint32_t)(-(v + 1)) + 1UL;
        rbuf_put_u32(rb, mag);
    } else {
        rbuf_put_u32(rb, (uint32_t)v);
    }
}

static void rbuf_put_bool(rbuf_t *rb, uint8_t b)
{
    rbuf_puts(rb, (b != 0u) ? "true" : "false");
}

void efr32_test_harness_init(efr32_test_harness_t *th)
{
    if (th == NULL) {
        return;
    }
    memset(th, 0, sizeof(*th));
    th->lqi_min = 255u;
    th->rssi_min_dbm = 0;
}

void efr32_test_harness_start(efr32_test_harness_t *th,
                              uint8_t mode,
                              uint8_t require_ias_trigger,
                              uint32_t now_ms)
{
    if (th == NULL) {
        return;
    }
    efr32_test_harness_init(th);
    th->active = 1u;
    th->mode = (mode == EFR32_TEST_MODE_FULL_HIL)
        ? (uint8_t)EFR32_TEST_MODE_FULL_HIL : (uint8_t)EFR32_TEST_MODE_RF_ONLY;
    th->require_ias_trigger = (uint8_t)((require_ias_trigger != 0u) ? 1u : 0u);
    th->start_ms = now_ms;
    th->permit_open_ms = now_ms;
}

void efr32_test_harness_on_permit_join(efr32_test_harness_t *th, uint32_t now_ms)
{
    if (th == NULL) {
        return;
    }
    th->permit_open_ms = now_ms;
}

void efr32_test_harness_on_device_join(efr32_test_harness_t *th,
                                       uint16_t short_addr,
                                       uint32_t now_ms)
{
    if (th == NULL) {
        return;
    }
    th->joined = 1u;
    th->efr32_short_addr = short_addr;
    th->join_latency_ms = now_ms - th->permit_open_ms;
}

void efr32_test_harness_on_rf_sample(efr32_test_harness_t *th, uint8_t lqi, int8_t rssi_dbm)
{
    if (th == NULL) {
        return;
    }
    if (th->lqi_seen == 0u) {
        th->lqi_seen = 1u;
        th->lqi_min = lqi;
        th->rssi_min_dbm = rssi_dbm;
    } else {
        if (lqi < th->lqi_min) {
            th->lqi_min = lqi;
        }
        if (rssi_dbm < th->rssi_min_dbm) {
            th->rssi_min_dbm = rssi_dbm;
        }
    }
}

void efr32_test_harness_on_ias_enrolled(efr32_test_harness_t *th)
{
    if (th == NULL) {
        return;
    }
    th->ias_enrolled = 1u;
}

void efr32_test_harness_arm_ias_trigger(efr32_test_harness_t *th, uint32_t now_ms)
{
    if (th == NULL) {
        return;
    }
    th->ias_armed = 1u;
    th->ias_trigger_ms = now_ms;
    th->ias_latency_valid = 0u;
}

void efr32_test_harness_on_ias_notif(efr32_test_harness_t *th, uint32_t now_ms)
{
    if (th == NULL) {
        return;
    }
    if (th->ias_armed != 0u) {
        th->ias_latency_ms = now_ms - th->ias_trigger_ms;
        th->ias_latency_valid = 1u;
        th->ias_armed = 0u;
    }
}

void efr32_test_harness_evaluate(const efr32_test_harness_t *th,
                                 const zcl_efr32_state_t *zcl,
                                 const efr32_uart_mux_t *mux,
                                 const ws_codec_state_t *ws,
                                 efr32_test_verdict_t *out)
{
    uint8_t req;
    uint8_t pass;

    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if ((th == NULL) || (zcl == NULL) || (ws == NULL)) {
        return;
    }

    req = (uint8_t)(EFR32_GATE_ZB_JOIN |
                    EFR32_GATE_ZCL_COVERAGE |
                    EFR32_GATE_ZCL_CADENCE |
                    EFR32_GATE_RF_MARGIN |
                    EFR32_GATE_WS_DELIVERY);
    if (th->require_ias_trigger != 0u) {
        req |= (uint8_t)EFR32_GATE_IAS_SAFETY;
    }
    if (th->mode == EFR32_TEST_MODE_FULL_HIL) {
        req |= (uint8_t)EFR32_GATE_UART_PARITY;
    }

    pass = 0u;

    /* G1: Zigbee join latency */
    if ((th->joined != 0u) && (th->join_latency_ms <= EFR32_TEST_MAX_JOIN_MS)) {
        pass |= (uint8_t)EFR32_GATE_ZB_JOIN;
    }

    /* G2: All 6 EFR32 ZCL endpoints (EP1..EP6) observed */
    if ((zcl->ep_seen_mask & ZCL_EFR32_EP_ALL_MASK) == ZCL_EFR32_EP_ALL_MASK) {
        pass |= (uint8_t)EFR32_GATE_ZCL_COVERAGE;
    }

    /* G3: Minimum valid ZCL reports with zero decode errors */
    if ((zcl->reports_ok >= EFR32_TEST_MIN_REPORTS) && (zcl->decode_errors == 0UL)) {
        pass |= (uint8_t)EFR32_GATE_ZCL_CADENCE;
    }

    /* G4: IAS Zone CIE enrollment and fast fall-alert latency */
    if ((th->ias_enrolled != 0u) && (zcl->ias_notif_count > 0UL) &&
        (th->ias_latency_valid != 0u) && (th->ias_latency_ms <= EFR32_TEST_MAX_IAS_LATENCY_MS)) {
        pass |= (uint8_t)EFR32_GATE_IAS_SAFETY;
    }

    /* G5: RF link quality margin */
    if ((th->lqi_seen != 0u) &&
        (th->lqi_min >= EFR32_TEST_MIN_LQI) &&
        ((int32_t)th->rssi_min_dbm >= (int32_t)EFR32_TEST_MIN_RSSI_DBM)) {
        pass |= (uint8_t)EFR32_GATE_RF_MARGIN;
    }

    /* G6: Wired UART0 host_frame + sync_proto HIL parity */
    if ((mux != NULL) &&
        (mux->ping_replies_ok > 0UL) &&
        (mux->version_replies_ok > 0UL) &&
        (mux->sync_parser.crc_errors == 0UL) &&
        (mux->hf_decoder.crc_errors == 0UL) &&
        (mux->hf_decoder.seq_gaps_total == 0UL)) {
        pass |= (uint8_t)EFR32_GATE_UART_PARITY;
    }

    /* G7: WebSocket telemetry delivery with zero format errors */
    if ((ws->tx_vitals_frames > 0UL) && (ws->format_errors == 0UL)) {
        pass |= (uint8_t)EFR32_GATE_WS_DELIVERY;
    }

    out->required_mask = req;
    out->passed_mask = pass;
    out->ep_seen_mask = zcl->ep_seen_mask;
    out->overall_pass = (uint8_t)(((pass & req) == req) ? 1u : 0u);
}

size_t efr32_test_harness_format_json(const efr32_test_harness_t *th,
                                      const zcl_efr32_state_t *zcl,
                                      const efr32_uart_mux_t *mux,
                                      const ws_codec_state_t *ws,
                                      char *out,
                                      size_t out_cap)
{
    efr32_test_verdict_t v;
    rbuf_t rb;
    uint32_t uart_crc;
    uint32_t uart_gaps;

    if ((th == NULL) || (zcl == NULL) || (ws == NULL) || (out == NULL) || (out_cap < 64u)) {
        return 0u;
    }

    efr32_test_harness_evaluate(th, zcl, mux, ws, &v);
    uart_crc = (mux != NULL) ? (mux->sync_parser.crc_errors + mux->hf_decoder.crc_errors) : 0UL;
    uart_gaps = (mux != NULL) ? mux->hf_decoder.seq_gaps_total : 0UL;

    rbuf_init(&rb, out, out_cap);
    rbuf_puts(&rb, "{\"fw\":\"");
    rbuf_puts(&rb, ESP32_ROUTER_FW_VER_STR);
    rbuf_puts(&rb, "\",\"hw\":\"");
    rbuf_puts(&rb, ESP32_ROUTER_HW_REV_STR);
    rbuf_puts(&rb, "\",\"mode\":\"");
    rbuf_puts(&rb, (th->mode == EFR32_TEST_MODE_FULL_HIL) ? "hil" : "rf");
    rbuf_puts(&rb, "\",\"overall_pass\":");
    rbuf_put_bool(&rb, v.overall_pass);
    rbuf_puts(&rb, ",\"required_mask\":");
    rbuf_put_u32(&rb, (uint32_t)v.required_mask);
    rbuf_puts(&rb, ",\"passed_mask\":");
    rbuf_put_u32(&rb, (uint32_t)v.passed_mask);
    rbuf_puts(&rb, ",\"join_latency_ms\":");
    rbuf_put_u32(&rb, th->join_latency_ms);
    rbuf_puts(&rb, ",\"ep_seen_mask\":");
    rbuf_put_u32(&rb, (uint32_t)v.ep_seen_mask);
    rbuf_puts(&rb, ",\"zcl_reports_ok\":");
    rbuf_put_u32(&rb, zcl->reports_ok);
    rbuf_puts(&rb, ",\"zcl_decode_errors\":");
    rbuf_put_u32(&rb, zcl->decode_errors);
    rbuf_puts(&rb, ",\"ias_enrolled\":");
    rbuf_put_bool(&rb, th->ias_enrolled);
    rbuf_puts(&rb, ",\"ias_latency_ms\":");
    rbuf_put_u32(&rb, th->ias_latency_ms);
    rbuf_puts(&rb, ",\"lqi_min\":");
    rbuf_put_u32(&rb, (uint32_t)(th->lqi_seen != 0u ? th->lqi_min : 0u));
    rbuf_puts(&rb, ",\"rssi_min_dbm\":");
    rbuf_put_i32(&rb, (int32_t)(th->lqi_seen != 0u ? th->rssi_min_dbm : -127));
    rbuf_puts(&rb, ",\"uart_crc_errors\":");
    rbuf_put_u32(&rb, uart_crc);
    rbuf_puts(&rb, ",\"uart_seq_gaps\":");
    rbuf_put_u32(&rb, uart_gaps);
    rbuf_puts(&rb, ",\"ws_tx_frames\":");
    rbuf_put_u32(&rb, ws->tx_vitals_frames);
    rbuf_puts(&rb, ",\"ws_format_errors\":");
    rbuf_put_u32(&rb, ws->format_errors);
    rbuf_putc(&rb, '}');

    return (rb.overflow == 0u) ? rb.pos : 0u;
}
