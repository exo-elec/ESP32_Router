/*==================================================================================================
 * Project      : ESP32_Router (dev/S3H2)
 * Layer        : 00_common
 * File         : 00_common/board_pins.h
 * Version      : 1.0
 *
 * Brief description:
 * Canonical schematic-verified GPIO allocation for the Espressif ESP Thread Border Router /
 * Zigbee Gateway Board V1.2 (ESP32-S3-WROOM-1-M0N4R2 + ESP32-H2-MINI-1-D4N2) paired with the
 * Sub-Ethernet V1.0 daughter board (Wiznet W5500 on J4/J2).
 *
 * Verified against docs/hardware/PINS.md by tools/check_pinmux.py.
 * Strict C89, zero ESP-IDF header dependencies.
 *
 * Copyright (c) 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 ==================================================================================================*/
#ifndef EXO_S3H2_BOARD_PINS_H
#define EXO_S3H2_BOARD_PINS_H

#ifdef __cplusplus
extern "C" {
#endif

/*--------------------------------------------------------------------------------------------------
 * ESP32-S3 <-> ESP32-H2 fixed on-board interface (all populated with 0-ohm R14..R24 on V1.2/V1.3)
 *--------------------------------------------------------------------------------------------------*/
#define BOARD_PIN_S3_RCP_RESET       7u   /* R14 -> H2_EN (active-low reset, AUTO_UPDATE_RCP) */
#define BOARD_PIN_S3_RCP_BOOT        8u   /* R15 -> H2_GPIO9 (download strap, AUTO_UPDATE_RCP) */
#define BOARD_PIN_S3_RCP_UART_RX     17u  /* R16 <- H2_TXD0 (GPIO24), Spinel UART1 RX */
#define BOARD_PIN_S3_RCP_UART_TX     18u  /* R17 -> H2_RXD0 (GPIO23), Spinel UART1 TX */

#define BOARD_PIN_S3_RCP_RSV0        6u   /* R18 <-> H2_GPIO12: S3->H2 D10 GREEN LED control */
#define BOARD_PIN_S3_RCP_RSV1        5u   /* R19 <-> H2_GPIO4 : S3->H2 D11 BLUE LED control */
#define BOARD_PIN_S3_RCP_RSV2        4u   /* R20 <-> H2_GPIO5 : reserved inter-chip GPIO */

/* Semantic aliases for S3->H2 real-time LED control across populated 0R bridges R18/R19 */
#define BOARD_PIN_S3_LED_GREEN_CTRL  BOARD_PIN_S3_RCP_RSV0
#define BOARD_PIN_S3_LED_BLUE_CTRL   BOARD_PIN_S3_RCP_RSV1

#define BOARD_PIN_S3_PTA_REQ         12u  /* R23 <-> H2_GPIO0 (RF coex request / opt SPI SCLK) */
#define BOARD_PIN_S3_PTA_PRIO        10u  /* R21 <-> H2_GPIO2 (RF coex priority / opt SPI CS) */
#define BOARD_PIN_S3_PTA_GRANT       13u  /* R24 <-> H2_GPIO1 (RF coex grant / opt SPI MISO) */
#define BOARD_PIN_S3_PTA_TXLINE      11u  /* R22 <-> H2_GPIO3 (RF coex tx_line / opt SPI MOSI) */

/* ESP32-H2 side pin numbers (for documentation and RCP cross-checks) */
#define BOARD_PIN_H2_UART_TX         24u  /* H2_TXD0 -> S3_GPIO17 */
#define BOARD_PIN_H2_UART_RX         23u  /* H2_RXD0 <- S3_GPIO18 */
#define BOARD_PIN_H2_BOOT            9u   /* SW1 BOOT1 <- S3_GPIO8 */
#define BOARD_PIN_H2_LED_GREEN_IN    12u  /* R18 <- S3_GPIO6 (mirrors to D10 GREEN LED) */
#define BOARD_PIN_H2_LED_BLUE_IN     4u   /* R19 <- S3_GPIO5 (mirrors to D11 BLUE LED) */
#define BOARD_PIN_H2_LED_GREEN       22u  /* D10 green status LED (active-low via R10 1k) */
#define BOARD_PIN_H2_LED_BLUE        25u  /* D11 blue status LED (active-low via R12 1k) */
#define BOARD_PIN_H2_USB_DN          26u  /* USB1 (J1) native USB-Serial-JTAG D- */
#define BOARD_PIN_H2_USB_DP          27u  /* USB1 (J1) native USB-Serial-JTAG D+ */

/*--------------------------------------------------------------------------------------------------
 * ESP32-S3 <-> Sub-Ethernet V1.0 daughter board (Wiznet W5500, SPI2 via J4/J2)
 *--------------------------------------------------------------------------------------------------*/
#define BOARD_PIN_S3_ETH_SPI_SCLK    21u  /* J4 pin 11, R30 33R -> W5500 pin 33 SCLK */
#define BOARD_PIN_S3_ETH_SPI_MOSI    45u  /* J4 pin 14, R31 33R -> W5500 pin 35 MOSI */
#define BOARD_PIN_S3_ETH_SPI_MISO    38u  /* J4 pin 18, R23 33R <- W5500 pin 34 MISO */
#define BOARD_PIN_S3_ETH_SPI_CS      41u  /* J4 pin 21, R25 0R  -> W5500 pin 32 SCSn */
#define BOARD_PIN_S3_ETH_INT         39u  /* J4 pin 19, R21 0R  <- W5500 pin 36 INTn */
#define BOARD_PIN_S3_ETH_PHY_RST     40u  /* J4 pin 20, R24 0R  -> W5500 pin 37 RSTn */

/*--------------------------------------------------------------------------------------------------
 * ESP32-S3 native USB-Serial-JTAG & buttons
 *--------------------------------------------------------------------------------------------------*/
#define BOARD_PIN_S3_USB_DN          19u  /* USB2 (J2) R39 0R D- */
#define BOARD_PIN_S3_USB_DP          20u  /* USB2 (J2) R40 0R D+ */
#define BOARD_PIN_S3_BOOT_BTN        0u   /* SW4 BOOT2 (strapping pin) */

/*--------------------------------------------------------------------------------------------------
 * EXO-ELEC optional wired EFR32MG26 bench interface on J4 (free with W5500 mounted)
 *--------------------------------------------------------------------------------------------------*/
#define BOARD_PIN_S3_EFR32_UART_TX   43u  /* J4 pin 24 (S3_TXD0) -> EFR32 PB03 (UART_RX1) */
#define BOARD_PIN_S3_EFR32_UART_RX   44u  /* J4 pin 23 (S3_RXD0) <- EFR32 PB02 (UART_TX1) */
#define BOARD_PIN_S3_EFR32_NRST_CTL  14u  /* J4 pin 10 -> optional open-drain EFR_NRST */

#ifdef __cplusplus
}
#endif

#endif /* EXO_S3H2_BOARD_PINS_H */
