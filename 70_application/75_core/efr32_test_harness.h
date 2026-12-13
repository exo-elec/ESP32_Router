/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 70_application/75_core
 * File         : 70_application/75_core/efr32_test_harness.h
 * Version      : 1.0
 *
 * Brief description:
 * Deterministic 7-gate Hardware-in-the-Loop (HIL) and wireless RF bench test grader for
 * validating EFR32_Zigbee nodes through the ESP32-S3 + ESP32-H2 + W5500 gateway.
 *
 * Strict C89, zero heap, fixed-point JSON report emitter.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#ifndef EXO_EFR32_TEST_HARNESS_H
#define EXO_EFR32_TEST_HARNESS_H

#include <stddef.h>
#include <stdint.h>

#include "00_common/fw_version.h"
#include "20_datalink/efr32_uart_mux.h"
#include "30_network/zcl_efr32.h"
#include "60_presentation/ws_json_codec.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Bench test modes */
#define EFR32_TEST_MODE_RF_ONLY         0u
#define EFR32_TEST_MODE_FULL_HIL        1u

/* Gate pass bitmask (matches docs/architecture/EFR32-TEST-PLATFORM.md) */
#define EFR32_GATE_ZB_JOIN              0x01u
#define EFR32_GATE_ZCL_COVERAGE         0x02u
#define EFR32_GATE_ZCL_CADENCE          0x04u
#define EFR32_GATE_IAS_SAFETY           0x08u
#define EFR32_GATE_RF_MARGIN            0x10u
#define EFR32_GATE_UART_PARITY          0x20u
#define EFR32_GATE_WS_DELIVERY          0x40u

/* Default acceptance thresholds */
#define EFR32_TEST_MAX_JOIN_MS          30000UL
#define EFR32_TEST_MIN_REPORTS          5UL
#define EFR32_TEST_MAX_IAS_LATENCY_MS   2500UL
#define EFR32_TEST_MIN_LQI              100u
#define EFR32_TEST_MIN_RSSI_DBM         (-80)

typedef struct {
    uint8_t  active;
    uint8_t  mode;                  /* EFR32_TEST_MODE_* */
    uint8_t  require_ias_trigger;   /* 1 to require G4 IAS notification within latency bound */
    uint8_t  joined;

    uint32_t start_ms;
    uint32_t permit_open_ms;
    uint32_t join_latency_ms;
    uint16_t efr32_short_addr;

    uint8_t  ias_enrolled;
    uint8_t  ias_armed;
    uint32_t ias_trigger_ms;
    uint32_t ias_latency_ms;
    uint8_t  ias_latency_valid;

    uint8_t  lqi_seen;
    uint8_t  lqi_min;
    int8_t   rssi_min_dbm;
    uint8_t  pad0;
} efr32_test_harness_t;

typedef struct {
    uint8_t  required_mask;
    uint8_t  passed_mask;
    uint8_t  overall_pass;
    uint8_t  ep_seen_mask;
} efr32_test_verdict_t;

void efr32_test_harness_init(efr32_test_harness_t *th);

void efr32_test_harness_start(efr32_test_harness_t *th,
                              uint8_t mode,
                              uint8_t require_ias_trigger,
                              uint32_t now_ms);

void efr32_test_harness_on_permit_join(efr32_test_harness_t *th, uint32_t now_ms);
void efr32_test_harness_on_device_join(efr32_test_harness_t *th,
                                       uint16_t short_addr,
                                       uint32_t now_ms);
void efr32_test_harness_on_rf_sample(efr32_test_harness_t *th, uint8_t lqi, int8_t rssi_dbm);
void efr32_test_harness_on_ias_enrolled(efr32_test_harness_t *th);
void efr32_test_harness_arm_ias_trigger(efr32_test_harness_t *th, uint32_t now_ms);
void efr32_test_harness_on_ias_notif(efr32_test_harness_t *th, uint32_t now_ms);

void efr32_test_harness_evaluate(const efr32_test_harness_t *th,
                                 const zcl_efr32_state_t *zcl,
                                 const efr32_uart_mux_t *mux,
                                 const ws_codec_state_t *ws,
                                 efr32_test_verdict_t *out);

size_t efr32_test_harness_format_json(const efr32_test_harness_t *th,
                                      const zcl_efr32_state_t *zcl,
                                      const efr32_uart_mux_t *mux,
                                      const ws_codec_state_t *ws,
                                      char *out,
                                      size_t out_cap);

#ifdef __cplusplus
}
#endif

#endif /* EXO_EFR32_TEST_HARNESS_H */
