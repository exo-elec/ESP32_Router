# Board Support Package Guide — ESP Thread BR / Zigbee GW V1.2 + W5500 Sub-Ethernet

This document describes the **Board Support Package (BSP)** for our **V1.2** hardware (`00_common/board_pins.h` + `10_phy/bsp_s3h2_v12.{h,c}` + upstream `components/thread_border_router/`).

---

## 1. What Makes Up the V1.2 Board Support Package?

Espressif does not publish a separate `espressif/esp-bsp` package for this board; instead, official board support lives in **`components/thread_border_router/`** (from `espressif/esp-thread-br`, already in this repository!) and **`espressif/esp-zigbee-sdk` `examples/zigbee_gateway/`**.

Our OSI **Layer 0 (`00_common/board_pins.h`) + Layer 1 (`10_phy/bsp_s3h2_v12.{h,c}`)** consolidates those official board definitions into one **single-source, schematic-verified, C89-validated BSP** shared across both firmware profiles (`exo_zigbee_gateway` and `exo_thread_br`):

| BSP Subsystem | Hardware Spec (V1.2) | Canonical Macros / Structs |
|---|---|---|
| **Host MCU** | `ESP32-S3-WROOM-1-M0N4R2` (240 MHz dual-core LX7, **4 MB Quad Flash**, **2 MB Quad PSRAM**, Wi-Fi 4 + BLE 5.0) | `BSP_S3H2_HW_REV_MAJOR = 1`, `BSP_S3H2_HW_REV_MINOR = 2`, `BSP_S3H2_DEFAULT_FLASH_MIB = 4` |
| **802.15.4 RCP** | `ESP32-H2-MINI-1-D4N2` (RISC-V 96 MHz, IEEE 802.15.4 Zigbee 3.0 + Thread 1.4 + BLE 5.0) | `BSP_RCP_UART_PORT = 1`, `BSP_RCP_UART_BAUD = 460800`, `BOARD_PIN_S3_RCP_{RX,TX,RESET,BOOT}` |
| **RF Coexistence** | 4-wire PTA (`S3 GPIO12/10/13/11` ↔ `H2 GPIO0/2/1/3`, all `0 Ω` fitted) | `BOARD_PIN_S3_PTA_{REQ,PRIO,GRANT,TXLINE}` |
| **LAN Backbone** | Sub-Ethernet V1.0 (`Wiznet W5500` on `SPI2` up to `36 MHz`, PHY addr `1`, 25 MHz Xtal, RJ45 magnetics) | `BSP_ETH_SPI_HOST = 2`, `BSP_ETH_SPI_CLOCK_MHZ = 36`, `BOARD_PIN_S3_ETH_*` |
| **Host Console** | Native USB-Serial-JTAG on `USB2` (`S3 GPIO19/20`, `U4` CP2102N NC) | `BOARD_PIN_S3_USB_DN = 19`, `BOARD_PIN_S3_USB_DP = 20` |
| **EFR32 HIL Bench** | Free J4 hardware `UART0` (`S3 GPIO43 TX / GPIO44 RX`, `460800 8N1`) + optional `GPIO14` `EFR_NRST` | `BSP_EFR32_UART_PORT = 0`, `BSP_EFR32_UART_BAUD = 460800`, `BOARD_PIN_S3_EFR32_*` |

---

## 2. Boot Strapping & Pin-Safety Matrix (Verified in `bsp_s3h2_v12_validate()`)

`bsp_s3h2_v12_validate()` runs at host-test time and at device startup to assert **zero GPIO collisions** across RCP UART, RCP RESET/BOOT, 4-wire PTA, W5500 SPI2, USB-Serial-JTAG, and the J4 EFR32 bench UART:

- **Strapping pins on `ESP32-S3` to respect:**
  - `GPIO0` (`BOOT2` button `SW4`): Download-mode strap (internal pull-up). Never repurpose.
  - `GPIO3` (`J4 Pin 7`): JTAG signal source strap. Leave free.
  - `GPIO45` (`J4 Pin 14` = `W5500 MOSI`): `VDD_SPI` voltage strap (must stay low at reset; W5500 MOSI input is high-Z with `R31 33 Ω`, verified safe by Espressif).
  - `GPIO46` (`J4 Pin 8`): Boot / ROM log strap (must stay low at reset). Leave free — never wire to an external pull-up.
- **Octal-PSRAM portability note:** Even though V1.2 `M0N4R2` uses Quad PSRAM (leaving `GPIO35/36/37` physically available), our BSP keeps `GPIO35/36` unassigned so firmware stays pin-compatible with `N8R8`/`N16R8` modules too.
- **ESP32-H2 `J5` header caution:** `J5 Pin 2` (`H2_TXD0`) and `J5 Pin 4` (`H2_RXD0`) are directly wired through `0 Ω` resistors (`R16`/`R17`) to `ESP32-S3` `GPIO17`/`GPIO18`. Use `J5` only for passive logic-analyzer probing unless `R16`/`R17` are removed.

---

## 3. Recommended Reading Order for Hardware Bring-Up

1. **This BSP Guide** (`docs/hardware/BSP-V1.2.md`) + **Canonical Pin Table** ([`docs/hardware/PINS.md`](PINS.md))
2. **Main Board Schematic PDF:** `docs/hardware/reference/esp_thread_br_zigbee_gw_schematics_v1.3.pdf` (Sheet 2 = Rev 1.2)
3. **Sub-Ethernet Schematic PDF:** `docs/hardware/reference/esp_thread_br_zigbee_gw_sub_ethernet_v1.0.pdf`
4. **Module Datasheets:** `esp32-s3-wroom-1_datasheet_en.pdf` (check `M0N4R2` electrical & RF specs) + `esp32-h2-mini-1_datasheet_en.pdf` + `W5500_datasheet_v1.1.0.pdf`
5. **Dual-Chip Flashing & Bring-Up Runbook:** [`docs/HANDOFF.md`](../HANDOFF.md) (and online upstream docs at https://docs.espressif.com/projects/esp-thread-br/en/latest/)
