/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 10_phy
 * File         : 10_phy/bsp_s3h2_v12.h
 * Version      : 1.0
 *
 * Brief description:
 * Board Support Package (BSP) descriptor and pin-safety validator for Espressif ESP Thread
 * Border Router / Zigbee Gateway Board V1.2 (ESP32-S3-WROOM-1-M0N4R2 4 MB Flash / 2 MB PSRAM +
 * ESP32-H2-MINI-1-D4N2) with Sub-Ethernet V1.0 (Wiznet W5500 on SPI2).
 *
 * Strict C89, zero heap, zero ESP-IDF header dependency so host tests and target ESP-IDF code
 * consume the exact same hardware descriptor.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#ifndef EXO_BSP_S3H2_V12_H
#define EXO_BSP_S3H2_V12_H

#include <stdint.h>

#include "00_common/board_pins.h"
#include "00_common/fw_version.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BSP_S3H2_HW_REV_MAJOR        1u
#define BSP_S3H2_HW_REV_MINOR        2u
#define BSP_S3H2_DEFAULT_FLASH_MIB   4u
#define BSP_S3H2_DEFAULT_PSRAM_MIB   2u

#define BSP_RCP_UART_PORT            1u
#define BSP_RCP_UART_BAUD            460800UL
#define BSP_RCP_UPDATE_INIT_BAUD     115200UL
#define BSP_RCP_UPDATE_FLASH_BAUD    460800UL

#define BSP_ETH_SPI_HOST             2u
#define BSP_ETH_SPI_CLOCK_MHZ        36u
#define BSP_ETH_PHY_ADDR             1u

#define BSP_EFR32_UART_PORT          0u
#define BSP_EFR32_UART_BAUD          460800UL

/* Bitmask of validation failures returned by bsp_s3h2_v12_validate() */
#define BSP_VALID_OK                 0x00u
#define BSP_ERR_GPIO_COLLISION       0x01u
#define BSP_ERR_STRAPPING_CONFLICT   0x02u
#define BSP_ERR_OCTAL_PSRAM_PIN      0x04u
#define BSP_ERR_INVALID_BAUD         0x08u
#define BSP_ERR_INVALID_FLASH_SIZE   0x10u

typedef struct {
    uint8_t  hw_rev_major;
    uint8_t  hw_rev_minor;
    uint8_t  flash_mib;
    uint8_t  psram_mib;

    uint8_t  rcp_uart_port;
    uint8_t  rcp_uart_rx_pin;
    uint8_t  rcp_uart_tx_pin;
    uint8_t  rcp_reset_pin;
    uint8_t  rcp_boot_pin;
    uint32_t rcp_uart_baud;

    uint8_t  pta_req_pin;
    uint8_t  pta_prio_pin;
    uint8_t  pta_grant_pin;
    uint8_t  pta_txline_pin;

    uint8_t  eth_spi_host;
    uint8_t  eth_sclk_pin;
    uint8_t  eth_mosi_pin;
    uint8_t  eth_miso_pin;
    uint8_t  eth_cs_pin;
    uint8_t  eth_int_pin;
    uint8_t  eth_rst_pin;
    uint8_t  eth_spi_clock_mhz;
    uint8_t  eth_phy_addr;

    uint8_t  usb_dn_pin;
    uint8_t  usb_dp_pin;

    uint8_t  efr32_uart_port;
    uint8_t  efr32_uart_tx_pin;
    uint8_t  efr32_uart_rx_pin;
    uint8_t  efr32_nrst_pin;
    uint32_t efr32_uart_baud;
} bsp_s3h2_board_desc_t;

/* Populate *desc with the canonical schematic-verified V1.2 board configuration. */
void bsp_s3h2_v12_get_desc(bsp_s3h2_board_desc_t *desc);

/* Validate pin uniqueness, strapping pin safety, octal-PSRAM avoidance, and UART/flash bounds.
 * Returns BSP_VALID_OK (0) when clean, or a non-zero bitmask of BSP_ERR_* flags. */
uint8_t bsp_s3h2_v12_validate(const bsp_s3h2_board_desc_t *desc);

/* Return 1 if gpio is an ESP32-S3 strapping pin (0, 3, 45, 46), 0 otherwise. */
uint8_t bsp_s3h2_is_strapping_pin(uint8_t gpio);

/* Return 1 if gpio is reserved on Octal-PSRAM ESP32-S3 modules (35, 36, 37), 0 otherwise. */
uint8_t bsp_s3h2_is_octal_psram_pin(uint8_t gpio);

#ifdef __cplusplus
}
#endif

#endif /* EXO_BSP_S3H2_V12_H */
