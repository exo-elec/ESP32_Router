/*
 * SPDX-FileCopyrightText: 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 *
 * ESP32-S3 AWS IoT Core MQTT/TLS client + Device Shadow + unique silicon Device ID.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

esp_err_t   aws_iot_client_start(void);
const char *gw_device_id(void);
const char *gw_mdns_hostname(void);
const char *gw_current_lan_ip(void);
bool        gw_aws_is_connected(void);

void        aws_iot_client_on_ip_ready(const char *lan_ip);
void        aws_iot_client_publish_vitals(uint8_t occupied,
                                          uint16_t hr_bpm_x10,
                                          uint16_t rr_rpm_x10,
                                          uint8_t fall_alert,
                                          uint8_t bed_exit,
                                          uint8_t zb_devices);

esp_err_t   gw_aws_set_config(const char *endpoint, uint16_t port, bool enabled);
esp_err_t   gw_aws_store_pem(const char *which, const char *pem, size_t len);
size_t      gw_aws_format_status_json(char *out, size_t cap);
