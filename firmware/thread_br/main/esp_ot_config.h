/*
 * SPDX-FileCopyrightText: 2021-2026 Espressif Systems (Shanghai) CO LTD
 * SPDX-License-Identifier: CC0-1.0
 *
 * Rebased from espressif/esp-thread-br (14fee1d) examples/basic_thread_border_router/main/esp_ot_config.h
 * for EXO-ELEC ESP32_Router (dev/S3H2, Hardware V1.2 + W5500 Sub-Ethernet).
 */
#pragma once

#include "esp_openthread_types.h"
#include "10_phy/bsp_s3h2_v12.h"

#if CONFIG_OPENTHREAD_RADIO_SPINEL_UART
#define ESP_OPENTHREAD_DEFAULT_RADIO_CONFIG()              \
    {                                                      \
        .radio_mode = RADIO_MODE_UART_RCP,                 \
        .radio_uart_config = {                             \
            .port = BSP_RCP_UART_PORT,                     \
            .uart_config =                                 \
                {                                          \
                    .baud_rate = BSP_RCP_UART_BAUD,        \
                    .data_bits = UART_DATA_8_BITS,         \
                    .parity = UART_PARITY_DISABLE,         \
                    .stop_bits = UART_STOP_BITS_1,         \
                    .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, \
                    .rx_flow_ctrl_thresh = 0,              \
                    .source_clk = UART_SCLK_DEFAULT,       \
                },                                         \
            .rx_pin = CONFIG_PIN_TO_RCP_TX,                \
            .tx_pin = CONFIG_PIN_TO_RCP_RX,                \
        },                                                 \
    }
#else
#define ESP_OPENTHREAD_DEFAULT_RADIO_CONFIG()              \
    {                                                      \
        .radio_mode = RADIO_MODE_SPI_RCP,                  \
        .radio_spi_config = {                              \
            .host_device = SPI2_HOST,                      \
            .dma_channel = 2,                              \
            .spi_interface =                               \
                {                                          \
                    .mosi_io_num = CONFIG_PIN_TO_RCP_MOSI, \
                    .miso_io_num = CONFIG_PIN_TO_RCP_MISO, \
                    .sclk_io_num = CONFIG_PIN_TO_RCP_SCLK, \
                    .quadwp_io_num = -1,                   \
                    .quadhd_io_num = -1,                   \
                },                                         \
            .spi_device =                                  \
                {                                          \
                    .cs_ena_pretrans = 2,                  \
                    .input_delay_ns = 100,                 \
                    .mode = 0,                             \
                    .clock_speed_hz = 2500 * 1000,         \
                    .spics_io_num = CONFIG_PIN_TO_RCP_CS,  \
                    .queue_size = 5,                       \
                },                                         \
            .intr_pin = CONFIG_DEFAULT_PIN_TO_RCP_BOOT,    \
        },                                                 \
    }
#endif

#if CONFIG_AUTO_UPDATE_RCP

#if defined(CONFIG_ESP_BR_H2_TARGET)
#define ESP_BR_RCP_TARGET_ID ESP32H2_CHIP
#elif defined(CONFIG_ESP_BR_C6_TARGET)
#define ESP_BR_RCP_TARGET_ID ESP32C6_CHIP
#else
#error RCP target type not supported.
#endif

#define ESP_OPENTHREAD_RCP_UPDATE_CONFIG()                                                                   \
    {                                                                                                        \
        .rcp_type = RCP_TYPE_UART, .uart_rx_pin = CONFIG_PIN_TO_RCP_TX, .uart_tx_pin = CONFIG_PIN_TO_RCP_RX, \
        .uart_port = BSP_RCP_UART_PORT, .uart_baudrate = BSP_RCP_UPDATE_INIT_BAUD,                           \
        .reset_pin = CONFIG_DEFAULT_PIN_TO_RCP_RESET, .boot_pin = CONFIG_DEFAULT_PIN_TO_RCP_BOOT,            \
        .update_baudrate = BSP_RCP_UPDATE_FLASH_BAUD,                                                        \
        .firmware_dir = "/" CONFIG_RCP_PARTITION_NAME "/ot_rcp", .target_chip = ESP_BR_RCP_TARGET_ID         \
    }
#else
#define ESP_OPENTHREAD_RCP_UPDATE_CONFIG() \
    {                                      \
        0                                  \
    }
#endif

#define ESP_OPENTHREAD_DEFAULT_HOST_CONFIG()               \
    {                                                      \
        .host_connection_mode = HOST_CONNECTION_MODE_NONE, \
    }

#define ESP_OPENTHREAD_DEFAULT_PORT_CONFIG()                                            \
    {                                                                                   \
        .storage_partition_name = "nvs", .netif_queue_size = 10, .task_queue_size = 10, \
    }
