# System Architecture & Proven Stack (`ESP32_Router`, `dev/S3H2`)

> **Status (`v0.4.0`, 2026-12-13):** Host verification (`python3 tools/run_checks.py`, `28/28` mutants killed), ESP-IDF `v5.5.5` cross-compilation (`firmware/rcp_h2`, `firmware/zigbee_gateway`, `firmware/thread_br`), and physical V1.2 board USB2 (`COM12`) dual-chip bring-up (`ESP32-S3` + auto-flashed `ESP32-H2` LED-mirror RCP, `W5500` `20 MHz` SPI2 + `ETH_EVENT`, live `D10/D11` blink, `0xFC00` loopback) are **VERIFIED** ([`docs/HANDOFF.md`](../HANDOFF.md)). Live RJ45 DHCP link and over-the-air physical `EFR32_Zigbee` join remain pending next bench hookup.

---

## 1. End-to-End EXO-ELEC System Topology

The Espressif **ESP Thread Border Router / Zigbee Gateway + Sub-Ethernet** board sits between our `EFR32MG26B520` + `IWR6843AOP` sensor nodes and the LAN / `EFR32_Flutter` / `EFR32_HOST` / Matter fabric:

```mermaid
flowchart LR
    subgraph NODE["EXO-ELEC Sensor Node (EFR32_Zigbee dev/B520)"]
        IWR["TI IWR6843AOP\n60 GHz Radar\n(HWA + C674x DSS + R4F MSS)"]
        EFR["Silicon Labs EFR32MG26B520\nZigbee 3.0 Router + BLE DMP\nZCL EP1..EP6 + IAS Zone 0x0500"]
        IWR -- "SPIA 8 MHz / UARTA" --> EFR
    end

    subgraph GW["ESP32_Router (dev/S3H2) — ESP Thread BR / Zigbee GW + Sub-Ethernet"]
        H2["ESP32-H2-MINI-1\nfirmware/rcp_h2 (ESP-IDF ot_rcp)\nIEEE 802.15.4 Spinel RCP + D10/D11 LED Mirror\n(OPENTHREAD_NCP_VENDOR_HOOK=y)"]
        S3["ESP32-S3-WROOM-1-M0N4R2 (V1.2 4MB)\nProfile 1: firmware/zigbee_gateway (esp-zigbee-lib v2)\nProfile 2: firmware/thread_br (esp-thread-br + Matter 1.5)\nShared: OSI L0..L7 C89 Core (00_common..70_application)"]
        ETH["Sub-Ethernet Daughter Board\nWiznet W5500 (SPI2 20 MHz + ETH_EVENT)\nRJ45 10/100 LAN"]
        H2 <-- "UART1 460800 (S3 GPIO17/18)\n+ RESET/BOOT (GPIO7/8)\n+ 4-wire PTA (GPIO10..13)\n+ R18/R19 LEDs (S3 GPIO6/5 -> H2 IO12/4)" --> S3
        S3 <-- "SPI2 (GPIO21/45/38/41/39/40)" --> ETH
    end

    subgraph CLIENTS["LAN Clients & Engineering Bench"]
        FLUTTER["EFR32_Flutter App\nws://<ip>:8765/vitals\nJSON + 32 B sync_proto v2"]
        HOST["EFR32_HOST / CI Bench\nUSB2 Console + HTTP /api/v1/*\nOptional J4 UART0 Bridge"]
        MATTER["Matter 1.5 Fabric\n(Phase 2: Thread BR / chip-tool)"]
    end

    EFR <-- "IEEE 802.15.4\nPhase 1: Zigbee 3.0 ZCL EP1..6\nPhase 2: Thread / Matter 1.5" --> H2
    EFR -. "Optional Bench Wire (J4 UART0)\nGPIO43/44 <-> PB03/PB02\nhost_frame v1 / sync_proto v2" .-> S3
    ETH -- "LAN Ethernet (Primary)\nor S3 Wi-Fi STA (Fallback)" --> FLUTTER
    ETH --> HOST
    ETH -. "Phase 2 IPv6 / SRP / mDNS / NAT64" .-> MATTER
```

---

## 2. Proven Official Stack Matrix

We strictly follow the EXO-ELEC rule of rebasing on **official vendor SDKs** rather than custom radio stacks:

| Layer | Phase 1: `firmware/zigbee_gateway` (Now) | Phase 2: `firmware/thread_br` (Thread / Matter 1.5) | Upstream Authority |
|---|---|---|---|
| **Base RTOS & Drivers** | ESP-IDF `v5.5.6` (`FreeRTOS`, `lwIP`, `esp_eth` W5500, `esp_http_server` WS, `esp_console`) | ESP-IDF `v5.5.6` (`FreeRTOS`, `lwIP` IPv6 forward + NAT64, `esp_eth` W5500, `mdns`) | `espressif/esp-idf` (`880a203`) |
| **ESP32-H2 Radio Firmware** | In-repo `firmware/rcp_h2/` (`OPENTHREAD_NCP_VENDOR_HOOK=y` + `D10/D11` LED mirror) | In-repo `firmware/rcp_h2/` (identical binary!) | `espressif/esp-idf` (`880a203`) |
| **RCP Auto-Flashing** | `espressif/esp_rcp_update` (~1.6/1.7) over `GPIO7` (RESET) / `GPIO8` (BOOT) + `rcp_fw` SPIFFS | `espressif/esp_rcp_update` (~1.7) over `GPIO7` / `GPIO8` + `rcp_fw` SPIFFS | `espressif/esp-thread-br` (`14fee1d`) & `esp-zigbee-sdk` (`1c634c9`) |
| **802.15.4 Host Stack** | `espressif/esp-zigbee-lib >= 2.0.0` (Zigbee 3.0 Coordinator + ZHA Gateway + IAS Zone CIE) | Forked `espressif/esp-thread-br` (`esp_ot_br_server`, `esp_br_http_ota`, `esp_ot_cli_extension`, `thread_border_router`) | `espressif/esp-zigbee-sdk` (`1c634c9`) / `espressif/esp-thread-br` (`14fee1d`) |
| **Backbone Network** | W5500 Sub-Ethernet LAN (primary, zero 2.4 GHz RF coex penalty) or Wi-Fi STA (fallback) | W5500 Sub-Ethernet LAN (primary) or Wi-Fi STA + SoftAP setup | `espressif/esp-idf` `protocol_examples_common` |
| **EXO-ELEC OSI Core** | `00_common..70_application/{00_common,10_phy,20_datalink,30_network,60_presentation,70_application/75_core}` | `00_common..70_application/{00_common,10_phy,20_datalink,70_application/75_core}` | `exo-elec/ESP32_Router` (`dev/S3H2`) & `EFR32_Zigbee` (`dev/B520`) |
| **Matter 1.5 Evolution** | Optional Matter Bridge (future) | Direct alignment with `TexasInstruments/matter` `matter-v1.5-ti/examples/thread-br-app/esp32` / `espressif/esp-matter` | `TexasInstruments/matter` (`matter-v1.5-ti`) |

### Why Separate Build Profiles Over One Shared `ot_rcp`?

1. **Zero experimental radio-sharing bugs:** Running Zigbee 3.0 and OpenThread simultaneously on one 802.15.4 RCP requires tight time-slicing or same-channel locking and leaves minimal flash/RAM margin on 4 MB V1.2 boards (`M0N4R2`).
2. **Instant protocol switching over USB2:** Because `firmware/rcp_h2/` enables `CONFIG_OPENTHREAD_NCP_VENDOR_HOOK=y`, the exact same ESP32-H2 RCP image works for both `exo_zigbee_gateway` and `exo_thread_br` (and `AUTO_UPDATE_RCP=y` reflashes H2 automatically whenever the bundled RCP image changes).
3. **Clean fork separation:** Upstream `espressif/esp-thread-br` remains 100% untouched on branch `main` (`14fee1d`), while `dev/S3H2` keeps only the 5 official Thread BR components (`components/`) alongside our clean OSI root and `firmware/` targets.

---

## 3. Flash Partition Maps (Default V1.2 4 MB vs Optional V1.3 8 MB)

Our hardware is **V1.2 (`ESP32-S3-WROOM-1-M0N4R2`, 4 MB flash + 2 MB PSRAM)**, so **4 MB (`partitions.csv`) is the default** in both target projects, while 8 MB (`partitions_8mb.csv` + `sdkconfig.defaults.8mb`) is provided for V1.3 `N8R2` hardware (both enforced by `tools/check_configs.py`):

### 3.1 `firmware/zigbee_gateway`

| Partition | Default V1.2 4 MB (`partitions.csv`, `M0N4R2`) | Optional V1.3 8 MB (`partitions_8mb.csv`, `N8R2`) | Purpose |
|---|---|---|---|
| `nvs` | `24 KiB` (`0x6000`) | `24 KiB` (`0x6000`) | ETH/Wi-Fi config, Zigbee NVRAM, Room Zones |
| `otadata` | `8 KiB` (`0x2000`) | `8 KiB` (`0x2000`) | Active OTA slot selector |
| `phy_init` | `4 KiB` (`0x1000`) | `4 KiB` (`0x1000`) | RF PHY calibration data |
| `factory` / `ota_*` | `factory`: `2560 KiB` | `ota_0`: `2048 KiB` + `ota_1`: `2048 KiB` | Gateway firmware (single factory slot on V1.2 4 MB; A/B OTA on V1.3 8 MB) |
| `zb_fct` | `4 KiB` (`0x1000`) | `4 KiB` (`0x1000`) | Zigbee factory/commissioning data (`esp-zigbee-sdk` layout) |
| `rcp_fw` | `640 KiB` (SPIFFS) | `640 KiB` (SPIFFS) | Bundled ESP32-H2 `ot_rcp` image for `AUTO_UPDATE_RCP` |
| **Total Allocated** | **`3,240 KiB` / `4,096 KiB`** (`856 KiB` headroom) | **`4,776 KiB` / `8,192 KiB`** (`3,416 KiB` headroom) | Verified by `tools/check_configs.py` |

### 3.2 `firmware/thread_br`

Mirrors upstream `espressif/esp-thread-br` `examples/basic_thread_border_router/{partitions_4mb.csv,partitions.csv}`:
- **Default V1.2 4 MB (`partitions.csv`):** `nvs` (`24K`) + `phy_init` (`4K`) + `factory` (`3M`) + `web_storage` (`200K`) + `rcp_fw` (`640K`) = `3,940 KiB / 4,096 KiB` (`156 KiB` headroom).
- **Optional V1.3 8 MB (`partitions_8mb.csv`):** `nvs` (`24K`) + `otadata` (`8K`) + `phy_init` (`4K`) + `ota_0` (`2M`) + `ota_1` (`2M`) + `web_storage` (`200K`) + `rcp_fw` (`640K`) = `4,972 KiB / 8,192 KiB`.

---

## 4. Strict-C89 OSI 7-Layer Rules (`00_common/`..`70_application/`, Matching `C2000_RADAR` & `EFR32_Zigbee`)

Enforced automatically by `tools/check_layers.py` and `tools/check_c89.py` (includes go strictly upward, zero dynamic heap, zero ESP-IDF header leakage):

| OSI Layer | Directory | Modules | Allowed Dependencies |
|---|---|---|---|
| **00 — Common** | `00_common/` | `board_pins.h`, `fw_version.h`, `sync_proto.{h,c}`, `host_frame.{h,c}` (byte-identical to `EFR32_Zigbee`) | C89 stdlib headers only |
| **10 — PHY / BSP** | `10_phy/` | `bsp_s3h2_v12.{h,c}` (V1.2 hardware BSP descriptors, strapping & pin-collision validation) | `00_common` |
| **20 — Data Link** | `20_datalink/` | `efr32_uart_mux.{h,c}` (dual `0xCA5E` `sync_proto` + `0xA55A` `host_frame` UART0 stream demux & control probes) | `00_common`, `10_phy` |
| **30 — Network** | `30_network/` | `zcl_efr32.{h,c}` (Zigbee 3.0 ZCL EP1–EP6 + IAS Zone `0x0500` CIE state & 65 s fail-closed guard) | `00_common`, `10_phy`, `20_datalink` |
| **60 — Presentation** | `60_presentation/` | `ws_json_codec.{h,c}` (`EFR32_Flutter` `VitalsReading.fromJson()` JSON + `flash_zone`/`ir`/`plug` control codec) | `00_common` .. `30_network` |
| **70 — Application** | `70_application/75_core/` | `efr32_test_harness.{h,c}` (7-gate automated RF + HIL bench grader & JSON report) | `00_common` .. `60_presentation` |
