/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 10_phy
 * File         : 10_phy/bsp_s3h2_v12.c
 * Version      : 1.0
 *
 * Brief description:
 * V1.2 Board Support Package implementation and deterministic GPIO/strapping validator.
 * Strict C89, zero heap.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#include "10_phy/bsp_s3h2_v12.h"

#include <stddef.h>
#include <string.h>

void bsp_s3h2_v12_get_desc(bsp_s3h2_board_desc_t *desc)
{
    if (desc == NULL) {
        return;
    }
    memset(desc, 0, sizeof(*desc));

    desc->hw_rev_major       = BSP_S3H2_HW_REV_MAJOR;
    desc->hw_rev_minor       = BSP_S3H2_HW_REV_MINOR;
    desc->flash_mib          = BSP_S3H2_DEFAULT_FLASH_MIB;
    desc->psram_mib          = BSP_S3H2_DEFAULT_PSRAM_MIB;

    desc->rcp_uart_port      = BSP_RCP_UART_PORT;
    desc->rcp_uart_rx_pin    = BOARD_PIN_S3_RCP_UART_RX;
    desc->rcp_uart_tx_pin    = BOARD_PIN_S3_RCP_UART_TX;
    desc->rcp_reset_pin      = BOARD_PIN_S3_RCP_RESET;
    desc->rcp_boot_pin       = BOARD_PIN_S3_RCP_BOOT;
    desc->rcp_uart_baud      = BSP_RCP_UART_BAUD;

    desc->pta_req_pin        = BOARD_PIN_S3_PTA_REQ;
    desc->pta_prio_pin       = BOARD_PIN_S3_PTA_PRIO;
    desc->pta_grant_pin      = BOARD_PIN_S3_PTA_GRANT;
    desc->pta_txline_pin     = BOARD_PIN_S3_PTA_TXLINE;

    desc->eth_spi_host       = BSP_ETH_SPI_HOST;
    desc->eth_sclk_pin       = BOARD_PIN_S3_ETH_SPI_SCLK;
    desc->eth_mosi_pin       = BOARD_PIN_S3_ETH_SPI_MOSI;
    desc->eth_miso_pin       = BOARD_PIN_S3_ETH_SPI_MISO;
    desc->eth_cs_pin         = BOARD_PIN_S3_ETH_SPI_CS;
    desc->eth_int_pin        = BOARD_PIN_S3_ETH_INT;
    desc->eth_rst_pin        = BOARD_PIN_S3_ETH_PHY_RST;
    desc->eth_spi_clock_mhz  = BSP_ETH_SPI_CLOCK_MHZ;
    desc->eth_phy_addr       = BSP_ETH_PHY_ADDR;

    desc->usb_dn_pin         = BOARD_PIN_S3_USB_DN;
    desc->usb_dp_pin         = BOARD_PIN_S3_USB_DP;

    desc->efr32_uart_port    = BSP_EFR32_UART_PORT;
    desc->efr32_uart_tx_pin  = BOARD_PIN_S3_EFR32_UART_TX;
    desc->efr32_uart_rx_pin  = BOARD_PIN_S3_EFR32_UART_RX;
    desc->efr32_nrst_pin     = BOARD_PIN_S3_EFR32_NRST_CTL;
    desc->efr32_uart_baud    = BSP_EFR32_UART_BAUD;
}

uint8_t bsp_s3h2_is_strapping_pin(uint8_t gpio)
{
    if ((gpio == 0u) || (gpio == 3u) || (gpio == 45u) || (gpio == 46u)) {
        return 1u;
    }
    return 0u;
}

uint8_t bsp_s3h2_is_octal_psram_pin(uint8_t gpio)
{
    if ((gpio == 35u) || (gpio == 36u) || (gpio == 37u)) {
        return 1u;
    }
    return 0u;
}

uint8_t bsp_s3h2_v12_validate(const bsp_s3h2_board_desc_t *desc)
{
    uint8_t pins[19];
    uint8_t errs;
    size_t i;
    size_t j;

    if (desc == NULL) {
        return BSP_ERR_GPIO_COLLISION;
    }

    errs = BSP_VALID_OK;

    pins[0]  = desc->rcp_uart_rx_pin;
    pins[1]  = desc->rcp_uart_tx_pin;
    pins[2]  = desc->rcp_reset_pin;
    pins[3]  = desc->rcp_boot_pin;
    pins[4]  = desc->pta_req_pin;
    pins[5]  = desc->pta_prio_pin;
    pins[6]  = desc->pta_grant_pin;
    pins[7]  = desc->pta_txline_pin;
    pins[8]  = desc->eth_sclk_pin;
    pins[9]  = desc->eth_mosi_pin;
    pins[10] = desc->eth_miso_pin;
    pins[11] = desc->eth_cs_pin;
    pins[12] = desc->eth_int_pin;
    pins[13] = desc->eth_rst_pin;
    pins[14] = desc->usb_dn_pin;
    pins[15] = desc->usb_dp_pin;
    pins[16] = desc->efr32_uart_tx_pin;
    pins[17] = desc->efr32_uart_rx_pin;
    pins[18] = desc->efr32_nrst_pin;

    for (i = 0u; i < 19u; i++) {
        if (pins[i] > 48u) {
            errs |= BSP_ERR_GPIO_COLLISION;
        }
        if (bsp_s3h2_is_octal_psram_pin(pins[i]) != 0u) {
            errs |= BSP_ERR_OCTAL_PSRAM_PIN;
        }
        for (j = i + 1u; j < 19u; j++) {
            if (pins[i] == pins[j]) {
                errs |= BSP_ERR_GPIO_COLLISION;
            }
        }
    }

    /* GPIO45 (W5500 MOSI) is the sole permitted strapping pin (Espressif Sub-Ethernet V1.0).
     * None of the EFR32 bench pins or RCP control pins may touch S3 strapping pins. */
    if ((bsp_s3h2_is_strapping_pin(desc->efr32_uart_tx_pin) != 0u) ||
        (bsp_s3h2_is_strapping_pin(desc->efr32_uart_rx_pin) != 0u) ||
        (bsp_s3h2_is_strapping_pin(desc->efr32_nrst_pin) != 0u) ||
        (bsp_s3h2_is_strapping_pin(desc->rcp_reset_pin) != 0u) ||
        (bsp_s3h2_is_strapping_pin(desc->rcp_boot_pin) != 0u)) {
        errs |= BSP_ERR_STRAPPING_CONFLICT;
    }

    if ((desc->rcp_uart_baud < 115200UL) || (desc->efr32_uart_baud < 115200UL) ||
        (desc->rcp_uart_port == desc->efr32_uart_port)) {
        errs |= BSP_ERR_INVALID_BAUD;
    }

    if ((desc->flash_mib != 4u) && (desc->flash_mib != 8u) && (desc->flash_mib != 16u)) {
        errs |= BSP_ERR_INVALID_FLASH_SIZE;
    }

    return errs;
}
