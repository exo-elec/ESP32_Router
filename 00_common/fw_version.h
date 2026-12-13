/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 00_common
 * File         : 00_common/fw_version.h
 * Version      : 0.6.0
 *
 * Brief description:
 * Single source of truth for firmware semantic version, packed 16-bit version code (matching
 * C2000_RADAR bit layout: [15:12]=major, [11:6]=minor, [5:0]=patch), monotonic hex-BCD build
 * stamp, board identity defaults, and persistent record schema versions.
 *
 * Cross-repo version contract:
 *   ESP32_Router firmware and ESP32_HOST MUST share the same MAJOR.MINOR (x.y, currently 0.6)
 *   for wire/protocol compatibility, while PATCH (z) advances independently on either side.
 *
 * Pure compile-time constants -- zero RAM, zero build-flag drift.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#ifndef EXO_S3H2_FW_VERSION_H
#define EXO_S3H2_FW_VERSION_H

#define ESP32_ROUTER_FW_VER_MAJOR      0u
#define ESP32_ROUTER_FW_VER_MINOR      6u
#define ESP32_ROUTER_FW_VER_PATCH      0u
#define ESP32_ROUTER_FW_VER_STR        "0.6.0"

/* Packed 16-bit semantic version (exact C2000_RADAR layout: [15:12]=maj, [11:6]=min, [5:0]=patch). */
#define ESP32_ROUTER_FW_VER_PACKED \
    ((uint16_t)((((ESP32_ROUTER_FW_VER_MAJOR) & 0x0Fu) << 12u) | \
                (((ESP32_ROUTER_FW_VER_MINOR) & 0x3Fu) << 6u)  | \
                ((ESP32_ROUTER_FW_VER_PATCH) & 0x3Fu)))

/* Monotonic build stamp (YYYYMMDD in hex BCD) stored in persistent lifecycle records. */
#define ESP32_ROUTER_BUILD_STAMP_U32   0x20261213UL

/* Hardware & branch identity defaults (updated with real flash/PSRAM probe at runtime). */
#define ESP32_ROUTER_BRANCH_NAME       "dev/S3H2"
#define ESP32_ROUTER_BOARD_NAME        "ESP-Thread-BR-Zigbee-GW-V1.2"
#define ESP32_ROUTER_HW_REV_STR        "V1.2"
#define ESP32_ROUTER_HW_REV_MAJOR      1u
#define ESP32_ROUTER_HW_REV_MINOR      2u
#define ESP32_ROUTER_BOARD_ID_DEFAULT  0x5348u /* "SH": ESP32-S3 + ESP32-H2 Gateway */
#define ESP32_ROUTER_WS_PORT_DEFAULT   8765u

/* Persistent storage schema versions (bump on incompatible struct layout changes). */
#define GW_PERSIST_IDENTITY_VERSION    1u
#define GW_PERSIST_LIFE_VERSION        1u
#define GW_PERSIST_DIAG_VERSION        1u
#define GW_PERSIST_CFG_VERSION         1u

#endif /* EXO_S3H2_FW_VERSION_H */
