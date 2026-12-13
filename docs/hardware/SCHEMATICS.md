# Official Espressif Schematics, Datasheets, CAD & Reference Storage (Hardware V1.2)

This repository stores the complete official Espressif + Wiznet hardware reference library locally under `docs/hardware/reference/` (PDFs/ZIPs are gitignored so the public fork stays lightweight; run `./docs/hardware/reference/fetch_hardware_docs.sh` to re-download and SHA-256 verify all 9 files on any machine).

> **Confirmed target board revision:** **`ESP Thread Border Router / Zigbee Gateway V1.2`** (`ESP32-S3-WROOM-1-M0N4R2` **4 MB Flash + 2 MB Quad PSRAM** + `ESP32-H2-MINI-1-D4N2`) + **`Sub-Ethernet V1.0`** (`Wiznet W5500` RJ45 LAN daughter board mounted on `J4`/`J2`).
> Note that Sheet 2 of Espressif's published `esp_thread_br_zigbee_gw_schematics_v1.3.pdf` is literally titled **`Rev 1.2`** (`ESP-Thread BR&Zigbee GW`, matching your V1.2 PCB!).

---

## 1. Complete Local Hardware Document Library (`docs/hardware/reference/`)

| Document | Local File | Official Upstream URL | Verified SHA-256 |
|---|---|---|---|
| **Main Board Schematic (V1.3 pkg / Sheet 2 Rev 1.2)** | `docs/hardware/reference/esp_thread_br_zigbee_gw_schematics_v1.3.pdf` | https://dl.espressif.com/dl/schematics/esp_thread_br_zigbee_gw_schematics_v1.3.pdf | `cc72cc90ec0bc5ec33b1e1ad0e1be64ce083752985f8c34489d7b7c8bd0e0069` |
| **Sub-Ethernet Daughter Board Schematic (W5500 V1.0)** | `docs/hardware/reference/esp_thread_br_zigbee_gw_sub_ethernet_v1.0.pdf` | https://dl.espressif.com/dl/schematics/esp_thread_br_zigbee_gw_sub_ethernet_schematiccs_v1.0.pdf | `7cc457dc40aa4e1e7f1115f0a071904e765d2cbe7dce570d6b53f587886b6e2d` |
| **ESP32-S3-WROOM-1 Module Datasheet (`M0N4R2` / `N8R2`)** | `docs/hardware/reference/esp32-s3-wroom-1_datasheet_en.pdf` | https://www.espressif.com/sites/default/files/documentation/esp32-s3-wroom-1_wroom-1u_datasheet_en.pdf | `27d71971da07c280c6068d08c74720d1a25b8f20cf8494dc1765bdd28d40d435` |
| **ESP32-H2-MINI-1 Module Datasheet (`D4N2`)** | `docs/hardware/reference/esp32-h2-mini-1_datasheet_en.pdf` | https://www.espressif.com/sites/default/files/documentation/esp32-h2-mini-1_mini-1u_datasheet_en.pdf | `33f21dd6428aa34814616caea8af18805372deac724fb99c984aa34d1bca7965` |
| **ESP32-S3 SoC Datasheet** | `docs/hardware/reference/esp32-s3_datasheet_en.pdf` | https://www.espressif.com/sites/default/files/documentation/esp32-s3_datasheet_en.pdf | `2d5a7cb7fd559d8d972bd88db32669c0196d23f22d7afaafb0f63d099b589a3f` |
| **ESP32-H2 SoC Datasheet** | `docs/hardware/reference/esp32-h2_datasheet_en.pdf` | https://www.espressif.com/sites/default/files/documentation/esp32-h2_datasheet_en.pdf | `c93da18527f397cdd2553c072a37f13bb8fba91950bd1cebc18a1be3361b8c9a` |
| **Wiznet W5500 Ethernet MAC+PHY Datasheet (v1.1.0)** | `docs/hardware/reference/W5500_datasheet_v1.1.0.pdf` | https://docs.wiznet.io/img/products/w5500/W5500_ds_v110e.pdf | `7b826b808084ccd986bcc22904c00a07a508ef42fb93d079fe7150a4c4f1a63d` |
| **Main Board 3D Mechanical CAD (`.STEP`)** | `docs/hardware/reference/ESP-Thread_BR_Zigbee_GW_V1_CAD.zip` | https://dl.espressif.com/dl/schematics/ESP-Thread%20BR&Zigbee%20GW_V1.zip | `7d19a3db5e5a0c7d164ebd320b64d540de9e4950b640b2391abe976a6f0bd8f4` |
| **Sub-Ethernet 3D Mechanical CAD (`.STEP`)** | `docs/hardware/reference/ESP-Thread_BR_Zigbee_GW_Sub_Ethernet_V1_CAD.zip` | https://dl.espressif.com/dl/schematics/ESP-Thread%20BR&Zigbee%20GW_Sub_Ethernet_V1.zip | `b3e24448cfb6e88838ecc68f71a108dbd195049593ec397d620f65e35cdb643b` |

Plus the official Espressif Board Support Component & Online Docs:
- Official Espressif Border Router Board Support Component: [`components/thread_border_router/`](../../components/thread_border_router/)
- Official Espressif ESP Thread BR Online Docs (Hardware, Build, RCP Update, Web GUI, Ethernet): https://docs.espressif.com/projects/esp-thread-br/en/latest/ (full upstream Sphinx sources also preserved on branch `main` at `14fee1d`)

---

## 2. Critical V1.2 Hardware Facts Before First Power-On

1. **V1.2 Flash Size Is 4 MB (`ESP32-S3-WROOM-1-M0N4R2`):**
   - V1.2 main boards populate `ESP32-S3-WROOM-1-M0N4R2` (**4 MB Quad SPI Flash + 2 MB Quad PSRAM**), unlike newer V1.3 boards (`N8R2` = 8 MB flash).
   - Both `firmware/zigbee_gateway/` and `firmware/thread_br/` therefore **default to 4 MB flash (`CONFIG_ESPTOOLPY_FLASHSIZE_4MB=y` + 4 MB `partitions.csv`)** so V1.2 boards build and boot safely out of the box. Optional `sdkconfig.defaults.8mb` + `partitions_8mb.csv` remain included for V1.3 boards.
   - Always confirm once on the bench with `esptool.py --port /dev/ttyACM0 flash_id` on **USB2**.
2. **USB Ports (`USB1` vs `USB2`):**
   - **USB2 (`J2`, lower port beside ESP32-S3):** Primary development/console/flashing port wired directly to ESP32-S3 native **USB-Serial-JTAG** (`GPIO19/20`, enumerates as `/dev/ttyACMx` on Linux/WSL). On V1.2, `U4` (`CP2102N`) and `U5` are **NC** (not populated).
   - **USB1 (`J1`, upper port beside ESP32-H2):** Wired directly to ESP32-H2 native **USB-Serial-JTAG** (`GPIO26/27`). Not required for normal operation because `AUTO_UPDATE_RCP=y` lets ESP32-S3 flash ESP32-H2 automatically via `GPIO7/8/17/18`.
   - Both Type-C VBUS rails are OR-ed through `1N5819HW-7-F` Schottky diodes (`D1`, `D5`), so powering via USB2 alone (or both simultaneously) is electrically safe.
3. **Sub-Ethernet Daughter Board (`W5500`) Mounting & `PMODE` DIP Switch:**
   - **Disconnect USB cables before seating/removing the daughter board.**
   - Mate bottom female `J2` (Sub-Ethernet) squarely onto male `J4` (Main Board).
   - Confirm all 3 switches on `J5` (`EU-03KS`, labeled `PMODE`) are **OFF** (`PMODE[2:0] = 111` = 10/100 Mbps auto-negotiation enabled).
4. **Power Headroom (`U3` `SGM2212-3.3XKC3G/TR`):**
   - One 3.3 V LDO powers ESP32-S3, ESP32-H2, and W5500 (filtered via `L1` `120 Ω @ 100 MHz`). Use a clean 5 V / >= 1 A USB supply when running Ethernet + 802.15.4 + Wi-Fi concurrently.
