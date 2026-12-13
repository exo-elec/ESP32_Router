# ESP Thread Border Router / Zigbee Gateway Board — Canonical Pin Allocation

> **Audited directly from official Espressif schematics (2026-12-13):**
> - Main board: `esp_thread_br_zigbee_gw_schematics_v1.3.pdf` (Sheet 1 Rev V1.1, Sheet 2 Rev 1.2 dated 2026-02-03, SHA-256 `cc72cc90ec0bc5ec33b1e1ad0e1be64ce083752985f8c34489d7b7c8bd0e0069`)
> - Sub-Ethernet daughter board: `esp_thread_br_zigbee_gw_sub_ethernet_schematiccs_v1.0.pdf` (Rev V1.0 dated 2023-04-11, SHA-256 `7cc457dc40aa4e1e7f1115f0a071904e765d2cbe7dce570d6b53f587886b6e2d`)
> - Verified against `00_common/board_pins.h`, `10_phy/bsp_s3h2_v12.c`, and `firmware/*/sdkconfig.defaults*` by `python3 tools/check_pinmux.py`.

---

## 1. Host (ESP32-S3-WROOM-1) ↔ RCP (ESP32-H2-MINI-1) Fixed On-Board Interface

All 11 inter-chip nets are populated with `0 Ω (1%)` series jumpers (`R14..R24`) on the main board. Never reassign these pins to external peripherals.

<!-- S3_H2_TABLE_BEGIN -->
| Function | Net Group | ESP32-S3 GPIO | Series R | ESP32-H2 Pin | Direction / Role |
|---|---|---:|---|---|---|
| RCP_RESET | RESET | 7 | R14 0R | EN | S3 -> H2 active-low reset (`AUTO_UPDATE_RCP`) |
| RCP_BOOT | BOOT | 8 | R15 0R | GPIO9 | S3 -> H2 boot-mode strap (`AUTO_UPDATE_RCP`) |
| RCP_UART_RX | UART0 | 17 | R16 0R | GPIO24 (H2_TXD0) | S3 UART1 RX <- H2 TX (Spinel 460800 8N1) |
| RCP_UART_TX | UART0 | 18 | R17 0R | GPIO23 (H2_RXD0) | S3 UART1 TX -> H2 RX (Spinel 460800 8N1) |
| RCP_RSV0 | LED_GREEN_CTRL | 6 | R18 0R | GPIO12 | S3 -> H2 real-time control for `D10` Green LED (`H2_GPIO22`) |
| RCP_RSV1 | LED_BLUE_CTRL | 5 | R19 0R | GPIO4 | S3 -> H2 real-time control for `D11` Blue LED (`H2_GPIO25`) |
| RCP_RSV2 | Reserved | 4 | R20 0R | GPIO5 | Reserved inter-chip GPIO (unused by default) |
| PTA_REQ | PTA | 12 | R23 0R | GPIO0 | 4-wire RF Coex request (or optional SPI RCP SCLK) |
| PTA_PRIO | PTA | 10 | R21 0R | GPIO2 | 4-wire RF Coex priority (or optional SPI RCP CS) |
| PTA_GRANT | PTA | 13 | R24 0R | GPIO1 | 4-wire RF Coex grant (or optional SPI RCP MISO) |
| PTA_TXLINE | PTA | 11 | R22 0R | GPIO3 | 4-wire RF Coex tx_line (S3-specific; or SPI RCP MOSI) |
<!-- S3_H2_TABLE_END -->

---

## 2. Host (ESP32-S3) ↔ Sub-Ethernet Daughter Board (Wiznet W5500, `J4` ↔ `J2`)

The Sub-Ethernet daughter board plugs on top of `J4` (`CON13X2` male) via its bottom female header `J2` (`CON13X2`). Note that `J2` pin numbering is inverted relative to `J4` (`J4 Pin 1` mates `J2 Pin 25`, `J4 Pin 2` mates `J2 Pin 26`, etc.), and the verified electrical connections are:

<!-- W5500_TABLE_BEGIN -->
| Function | ESP32-S3 GPIO | J4 Pin | Sub-Eth Series R | W5500 Pin | Direction / Note |
|---|---:|---:|---|---|---|
| ETH_SPI_SCLK | 21 | 11 | R30 33R | 33 (SCLK) | SPI2 clock (`20 MHz` GPIO-matrix safe, 33R EMI) |
| ETH_SPI_MOSI | 45 | 14 | R31 33R | 35 (MOSI) | SPI2 MOSI (33R EMI; S3 `VDD_SPI` strap — safe, W5500 input Hi-Z) |
| ETH_SPI_MISO | 38 | 18 | R23 33R | 34 (MISO) | SPI2 MISO (33R EMI) |
| ETH_SPI_CS | 41 | 21 | R25 0R | 32 (SCSn) | SPI2 chip select (active low) |
| ETH_INT | 39 | 19 | R21 0R | 36 (INTn) | W5500 interrupt input (active low) |
| ETH_PHY_RST | 40 | 20 | R24 0R | 37 (RSTn) | W5500 hardware reset output (active low) |
<!-- W5500_TABLE_END -->

- **Power to Sub-Ethernet:** `VCC_3V3` via `J4 Pin 4` (`J2 Pin 24`), filtered into `3V3A` via ferrite bead `L1` (`120 Ω @ 100 MHz`), `GND` via `J4 Pin 1/2` (`J2 Pin 25/26`).
- **W5500 PMODE DIP Switch (`J5` `EU-03KS`):** Keep all 3 switches **OFF** (`PMODE[2:0] = 111`, 10/100 Mbps auto-negotiation, all speeds & duplex enabled).

---

## 3. Native USB-Serial-JTAG, Buttons & Optional LEDs

| SoC | Function | Pin(s) | Schematic Ref | Note |
|---|---|---|---|---|
| ESP32-S3 | USB2 D- / D+ | GPIO19 / GPIO20 | `J2`, R39/R40 0R | Primary dev/flash/console port (`CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y`). `U4` CP2102N is **NC**. |
| ESP32-S3 | BOOT2 / RESET2 | GPIO0 / EN | `SW4` / `SW3` | Runtime: short press `BOOT2` = Permit Join 180 s, long press (>=2.5 s) = Clear DTCs. Hold + RESET2 for manual ROM download. |
| ESP32-H2 | USB1 D- / D+ | GPIO26 / GPIO27 | `J1` | Direct H2 flash/monitor (optional; not needed when `AUTO_UPDATE_RCP=y`). |
| ESP32-H2 | BOOT1 / RESET1 | GPIO9 / EN | `SW1` / `SW2` | Shared with S3 `GPIO8`/`GPIO7` auto-RCP control. |
| ESP32-H2 | Green / Blue LED | GPIO22 / GPIO25 | `D10` / `D11` (R10/R12 1k) | Active-low to `VCC_3V3`. Mirrored live from `S3_GPIO6 -> H2_GPIO12` (Green: Zigbee/EFR32) and `S3_GPIO5 -> H2_GPIO4` (Blue: LAN/Wi-Fi/DTC). |
| Sub-Ethernet | RJ45 Link / Act LEDs | W5500 pin 25 / 27 | `J1` `YLED` / `GLED` (R13/R12 330R) | Hardware-driven by W5500: Yellow = 10/100 PHY Link UP, Green = Ethernet Activity blink. |
| Main Board | Red Power LED | `VCC_3V3` | `D9` (R9 5.1k) | Always on solid when 3.3 V LDO (`U3` `SGM2212-3.3`) is powered. |

---

## 4. Complete `J4` (ESP32-S3 `CON13X2`) & `J5` (ESP32-H2 `CON4X2`) Expansion Pinout

### 4.1 `J4` (ESP32-S3 2×13 Header)

| Odd Pin | Signal | Status w/ W5500 | Even Pin | Signal | Status w/ W5500 |
|---:|---|---|---:|---|---|
| 1 | `GND` | Used (GND) | 2 | `GND` | Used (GND) |
| 3 | `VCC_5V` | Free (5 V USB OR) | 4 | `VCC_3V3` | Used (W5500 3.3 V) |
| 5 | `S3_GPIO15` | Free | 6 | `S3_GPIO16` | Free |
| 7 | `S3_GPIO3` | Free (*JTAG strap*) | 8 | `S3_GPIO46` | Free (*Boot strap — avoid pull-up*) |
| 9 | `S3_GPIO9` | Free | 10 | `S3_GPIO14` | **EXO Bench: EFR32 NRST Trigger (optional)** |
| 11 | `S3_GPIO21` | **Used: W5500 SCLK** | 12 | `S3_GPIO47` | Free |
| 13 | `S3_GPIO48` | Free | 14 | `S3_GPIO45` | **Used: W5500 MOSI** (*VDD_SPI strap*) |
| 15 | `S3_GPIO35` | Avoid (*NC on N8R8/N16R8*) | 16 | `S3_GPIO36` | Avoid (*NC on N8R8/N16R8*) |
| 17 | `S3_GPIO37` | Free (*NC on N8R8/N16R8*) | 18 | `S3_GPIO38` | **Used: W5500 MISO** |
| 19 | `S3_GPIO39` | **Used: W5500 INTn** | 20 | `S3_GPIO40` | **Used: W5500 RSTn** |
| 21 | `S3_GPIO41` | **Used: W5500 SCSn** | 22 | `S3_GPIO42` | Free |
| 23 | `S3_RXD0` (`GPIO44`) | **EXO Bench: EFR32 UART RX** | 24 | `S3_TXD0` (`GPIO43`) | **EXO Bench: EFR32 UART TX** |
| 25 | `S3_GPIO2` | Free | 26 | `S3_GPIO1` | Free |

### 4.2 `J5` (ESP32-H2 2×4 Header)

| Odd Pin | Signal | Note | Even Pin | Signal | Note |
|---:|---|---|---:|---|---|
| 1 | `GND` | Ground | 2 | `H2_TXD0` (`GPIO24`) | **Shared w/ S3 GPIO17 (RCP UART) — probe only!** |
| 3 | `H2_GPIO13` | NC if 32.768 kHz `Y1` fitted | 4 | `H2_RXD0` (`GPIO23`) | **Shared w/ S3 GPIO18 (RCP UART) — probe only!** |
| 5 | `H2_GPIO10` | Free H2 GPIO | 6 | `H2_GPIO14` | NC if 32.768 kHz `Y1` fitted |
| 7 | `H2_GPIO11` | Free H2 GPIO | 8 | `H2_GPIO8` | Free H2 GPIO (pull-up R3 10k) |

---

## 5. EXO-ELEC Wired EFR32 Bench Interface (Optional, Free With W5500 Mounted)

Because `USB2` (`GPIO19/20`) handles the ESP32-S3 console/JTAG and `UART1` (`GPIO17/18`) talks to `ESP32-H2`, hardware **`UART0` (`GPIO43/44`)** on `J4` is completely free even with the W5500 Sub-Ethernet daughter board installed (or accessible via a stacking header / bottom test pads).

<!-- EFR32_BENCH_TABLE_BEGIN -->
| Function | ESP32-S3 GPIO | J4 Pin | EFR32MG26 Pin (`EFR32_Zigbee/docs/hardware/PINS.md`) | Electrical / Protocol |
|---|---:|---:|---|---|
| EFR32_UART_TX | 43 | 24 | `PB03` (`UART_RX1`, EUSART0 RX) | 3.3 V CMOS, 460800 8N1 (`host_frame` v1 / `sync_proto` v2) |
| EFR32_UART_RX | 44 | 23 | `PB02` (`UART_TX1`, EUSART0 TX) | 3.3 V CMOS, 460800 8N1 (`host_frame` v1 / `sync_proto` v2) |
| EFR32_NRST_CTL | 14 | 10 | `RESETn` (`EFR_NRST`, H1 pin 10) | Optional open-drain pulse for automated bench reboot tests |
<!-- EFR32_BENCH_TABLE_END -->

> **Hardware safety check:** Both `ESP32-S3` and `EFR32MG26B520` run at `3.3 V` I/O. Never connect `J4 Pin 3 (VCC_5V)` to any EFR32 pin (abs max `3.6 V`). If `EFR32` is simultaneously plugged into its on-board `CH343P` USB bridge, disconnect `CH343P` or isolate `PB02/PB03` to avoid TX contention; otherwise wireless Zigbee 3.0 testing requires **zero** wires between boards.
