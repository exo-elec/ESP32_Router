/*
 * SPDX-FileCopyrightText: 2022-2026 Espressif Systems (Shanghai) CO LTD
 * SPDX-License-Identifier: LicenseRef-Included
 *
 * Rebased from espressif/esp-zigbee-sdk v2.1.1 (1c634c9) examples/zigbee_gateway/main/zigbee_gateway.h
 * and wired to EXO-ELEC OSI stack (00_common..70_application) for Hardware V1.2 + W5500 Sub-Ethernet.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "00_common/debug_monitor.h"
#include "00_common/dtc.h"
#include "00_common/fw_version.h"
#include "00_common/persist_store.h"
#include "00_common/zcl_exo_mfg.h"
#include "10_phy/bsp_s3h2_v12.h"
#include "20_datalink/efr32_uart_mux.h"
#include "30_network/zb_mesh_registry.h"
#include "30_network/zcl_efr32.h"
#include "60_presentation/ws_json_codec.h"
#include "70_application/75_core/edge_rules.h"
#include "70_application/75_core/efr32_test_harness.h"

#define ESP_ZIGBEE_PRIMARY_CHANNEL_MASK     (1U << CONFIG_EXO_ZB_PRIMARY_CHANNEL)
#define ESP_ZIGBEE_SECONDARY_CHANNEL_MASK   CONFIG_EXO_ZB_SECONDARY_CHANNEL_MASK

#define ESP_ZIGBEE_CUSTOM_GATEWAY_EP_ID     (10)
#define ESP_ZIGBEE_STORAGE_PARTITION_NAME   "nvs"

#define ESP_MANUFACTURER_NAME               "\x08""EXO-ELEC"
#define ESP_MODEL_IDENTIFIER                "\x0B""ESP32_S3H2G"

#if defined(CONFIG_ZB_GW_RCP_CHIP_ESP32C6)
#define ESP_ZIGBEE_RCP_TARGET_CHIP ESP32C6_CHIP
#elif defined(CONFIG_ZB_GW_RCP_CHIP_ESP32H2)
#define ESP_ZIGBEE_RCP_TARGET_CHIP ESP32H2_CHIP
#else
#define ESP_ZIGBEE_RCP_TARGET_CHIP ESP_UNKNOWN_CHIP
#endif

#define ESP_ZIGBEE_ZC_CONFIG()                          \
    {                                                   \
        .device_type = EZB_NWK_DEVICE_TYPE_COORDINATOR, \
        .install_code_policy = false,                   \
        .zczr_config = {                                \
            .max_children = 16,                         \
        },                                              \
    }

#define ESP_ZIGBEE_UART_CONFIG()                     \
    {                                                \
        .port = BSP_RCP_UART_PORT,                   \
        .uart_config =                               \
            {                                        \
                .baud_rate = BSP_RCP_UART_BAUD,      \
                .data_bits = UART_DATA_8_BITS,       \
                .parity = UART_PARITY_DISABLE,       \
                .stop_bits = UART_STOP_BITS_1,       \
                .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, \
                .rx_flow_ctrl_thresh = 0,            \
                .source_clk = UART_SCLK_DEFAULT,     \
            },                                       \
        .rx_pin = CONFIG_DEFAULT_PIN_TO_RCP_TX,      \
        .tx_pin = CONFIG_DEFAULT_PIN_TO_RCP_RX,      \
    }

#define ESP_ZIGBEE_PLATFORM_CONFIG()                                 \
    {                                                                \
        .storage_partition_name = ESP_ZIGBEE_STORAGE_PARTITION_NAME, \
        .radio_config = {                                            \
            .radio_mode = ESP_ZIGBEE_RADIO_MODE_UART_RCP,            \
            .radio_uart_config = ESP_ZIGBEE_UART_CONFIG(),           \
        },                                                           \
    }

#define ESP_ZIGBEE_DEFAULT_CONFIG()                      \
    {                                                    \
        .device_config = ESP_ZIGBEE_ZC_CONFIG(),         \
        .platform_config = ESP_ZIGBEE_PLATFORM_CONFIG(), \
    }

#define ESP_ZIGBEE_RCP_CONFIG()                                \
    {                                                          \
        .rcp_type = RCP_TYPE_UART,                             \
        .uart_rx_pin = CONFIG_DEFAULT_PIN_TO_RCP_TX,           \
        .uart_tx_pin = CONFIG_DEFAULT_PIN_TO_RCP_RX,           \
        .uart_port = BSP_RCP_UART_PORT,                        \
        .uart_baudrate = BSP_RCP_UPDATE_INIT_BAUD,             \
        .reset_pin = CONFIG_DEFAULT_PIN_TO_RCP_RESET,          \
        .boot_pin = CONFIG_DEFAULT_PIN_TO_RCP_BOOT,            \
        .update_baudrate = BSP_RCP_UPDATE_FLASH_BAUD,          \
        .firmware_dir = "/" CONFIG_RCP_PARTITION_NAME "/ot_rcp", \
        .target_chip = ESP_ZIGBEE_RCP_TARGET_CHIP,             \
    }

typedef struct {
    SemaphoreHandle_t    lock;
    gw_persist_state_t   persist;
    zcl_efr32_state_t    zcl;
    zb_mesh_registry_t   mesh;
    efr32_uart_mux_t     uart_mux;
    ws_codec_state_t     ws_codec;
    efr32_test_harness_t test_harness;
    edge_rules_engine_t  rules;
    uint16_t             pan_id;
    uint16_t             last_efr32_short;
    uint8_t              channel;
    bool                 network_formed;
    bool                 rcp_ready;
    bool                 eth_phy_link_up;
    bool                 eth_link_up;
    bool                 wifi_link_up;
    uint16_t             eth_speed_mbps;
    bool                 eth_full_duplex;
} exo_gw_runtime_t;

exo_gw_runtime_t *exo_gw_get_runtime(void);
uint32_t exo_gw_now_ms(void);
esp_err_t exo_gw_open_permit_join(uint8_t seconds);
esp_err_t exo_gw_wifi_connect(const char *ssid, const char *password);
esp_err_t exo_gw_wifi_clear(void);
void exo_gw_publish_current_vitals(void);
void exo_gw_raise_dtc(uint16_t code, uint16_t detail, bool critical);
void exo_gw_clear_dtc_active(uint16_t code);
esp_err_t exo_gw_clear_all_dtcs(void);
esp_err_t exo_gw_sync_utc(uint32_t unix_utc_s);
esp_err_t exo_gw_save_persist(void);
void exo_gw_clean_reboot(void);
size_t exo_gw_format_info_json(char *out, size_t cap);
size_t exo_gw_format_diag_json(char *out, size_t cap);
size_t exo_gw_format_debug_json(char *out, size_t cap);
esp_err_t exo_gw_send_plug_onoff(uint16_t short_addr, uint8_t dst_ep, uint8_t cmd);
esp_err_t exo_gw_send_exo_zone_cli(uint16_t short_addr, const char *ascii_line);
esp_err_t exo_gw_send_exo_ir_tx(uint16_t short_addr, const zcl_exo_ir_tx_t *ir);

/* v0.5.0 Production Gateway: Mesh Topology, RF/WS Latency & Local Edge Rules (no exo prefix) */
size_t    gw_mesh_format_json(char *out, size_t cap);
esp_err_t gw_mesh_scan(uint16_t target_short);
esp_err_t gw_mesh_rf_ping(uint16_t target_short, uint8_t dst_ep);
void      gw_mesh_record_ws_rtt(uint16_t rtt_ms);
size_t    gw_rules_format_json(char *out, size_t cap);
uint8_t   gw_rule_add(uint8_t trigger, uint16_t target_short, uint8_t target_ep, uint8_t action, uint8_t cooldown_s);
esp_err_t gw_rule_set_enabled(uint8_t rule_id, bool enabled);
esp_err_t gw_rule_delete(uint8_t rule_id);
