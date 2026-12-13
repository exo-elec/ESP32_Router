/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 00_common
 * File         : 00_common/fw_version.h
 * Version      : 0.1.0
 *
 * Brief description:
 * Single-source firmware version, branch identity, and V1.2 hardware metadata shared across
 * exo_stack, exo_zigbee_gateway, exo_thread_br, and release checks.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#ifndef EXO_S3H2_FW_VERSION_H
#define EXO_S3H2_FW_VERSION_H

#define ESP32_ROUTER_FW_VER_MAJOR    0u
#define ESP32_ROUTER_FW_VER_MINOR    1u
#define ESP32_ROUTER_FW_VER_PATCH    0u
#define ESP32_ROUTER_FW_VER_STR      "0.1.0"
#define ESP32_ROUTER_FW_VER_PACKED   (((ESP32_ROUTER_FW_VER_MAJOR) << 8u) | (ESP32_ROUTER_FW_VER_MINOR))

#define ESP32_ROUTER_BRANCH_NAME     "dev/S3H2"
#define ESP32_ROUTER_BOARD_NAME      "ESP-Thread-BR-Zigbee-GW-V1.2"
#define ESP32_ROUTER_HW_REV_STR      "V1.2"
#define ESP32_ROUTER_WS_PORT_DEFAULT 8765u

#endif /* EXO_S3H2_FW_VERSION_H */
