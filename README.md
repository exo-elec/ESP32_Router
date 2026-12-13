<div align="center" style="text-align: center;">

<h1>ESP32_Router · EFR32 Gateway &amp; Test Platform (`dev/S3H2`)</h1>

<p><b>Espressif ESP Thread Border Router / Zigbee Gateway V1.2 (ESP32-S3-WROOM-1-M0N4R2 4 MB + ESP32-H2-MINI-1 + W5500 Sub-Ethernet LAN): official Zigbee 3.0 Coordinator &amp; OpenThread Border Router stack, OSI 7-layer strict-C89 core, EFR32_Flutter WebSocket bridge, and 7-gate EFR32 HIL test platform.</b></p>

<h3>
  <a href="#hardware">Hardware V1.2</a> ·
  <a href="#osi-architecture">OSI Architecture</a> ·
  <a href="#flashing-both-chips">Build &amp; Dual-Chip Flash</a> ·
  <a href="#verify">Local Checks</a> ·
  <a href="#docs">Design Docs</a>
</h3>

[![Branch](https://img.shields.io/badge/Branch-dev%2FS3H2-blue)](https://github.com/exo-elec/ESP32_Router/tree/dev/S3H2)
[![Hardware](https://img.shields.io/badge/Hardware-V1.2%20(S3%2BH2%2BW5500)-green)](docs/hardware/BSP-V1.2.md)
[![Bench](https://img.shields.io/badge/Board%20Bring--Up-USB2%20dual--chip%20verified-brightgreen)](docs/HANDOFF.md)

</div>

------

> **Status (`v0.3.0`):** Verified locally with `python3 tools/run_checks.py` (`24/24` mutants killed), ESP-IDF `v5.5.5` cross-compilation (`esp_ot_rcp`, `zigbee_gateway`, `thread_br`), and physical V1.2 board USB2 (`COM12`) dual-chip bring-up over multiplexed `host_frame` v1 (`ESP32-S3` + auto-flashed `ESP32-H2` + `W5500` Sub-Ethernet + live Zigbee 3.0 Coordinator + A/B NVS upgrade & clean-reboot persistence). Branch `main` remains untouched at upstream `espressif/esp-thread-br` (`14fee1d`). Companion host debug tool: [ESP32_HOST](https://github.com/exo-elec/ESP32_HOST) (`dev/S3H2`).

<a id="hardware"></a>

## Hardware Target (Confirmed V1.2 + Sub-Ethernet LAN)

- **Main Board:** Espressif **ESP Thread Border Router / Zigbee Gateway V1.2** (`ESP32-S3-WROOM-1-M0N4R2` **4 MB Flash + 2 MB PSRAM** host + `ESP32-H2-MINI-1-D4N2` 802.15.4 RCP, wired internally on `GPIO17/18` UART1 + `GPIO7/8` auto-RCP RESET/BOOT + `GPIO10..13` 4-wire PTA).
- **LAN Daughter Board (mounted on top of `J4`):** **Sub-Ethernet V1.0** (`Wiznet W5500` on `SPI2` `GPIO21/45/38/41/39/40`, 3-pos `PMODE` DIP switches all **OFF** = auto-negotiation).
- **Local Official Reference Library (`docs/hardware/reference/`):** Official Espressif schematics (`v1.3` Sheet 2 Rev 1.2 + `Sub-Ethernet v1.0`), `ESP32-S3-WROOM-1` / `ESP32-H2-MINI-1` / `W5500` datasheets, and 3D `.STEP` CAD archives (see [`docs/hardware/SCHEMATICS.md`](docs/hardware/SCHEMATICS.md) or run `./docs/hardware/reference/fetch_hardware_docs.sh`).

<a id="osi-architecture"></a>

## OSI 7-Layer Structure (Matching `EFR32_Zigbee` & `C2000_RADAR`)

Includes flow strictly upward (`tools/check_layers.py`), strict C89 zero-heap (`tools/check_c89.py`), zero vendor SDK leakage inside the portable stack:

- `00_common/` — `board_pins.h` (V1.2 schematic pins), `fw_version.h` (`0.3.0` packed version + hex-BCD build stamp), `dtc.{h,c}` (14-slot SAE J1939-style persistent fault memory), `debug_monitor.{h,c}` (sequence-locked runtime monitor + 8-slot profiler), `persist_store.{h,c}` (CRC-32 + `0x5A5A`/`0xA5A5` A/B Identity/Lifecycle/Diagnostics/Config engine), and byte-identical `EFR32_Zigbee` codecs `sync_proto.{h,c}` (`0xCA 0x5E`) & `host_frame.{h,c}` (`0xA5 0x5A`)
- `10_phy/` — `bsp_s3h2_v12.{h,c}` (V1.2 BSP descriptor, 4 MB flash/PSRAM, W5500 SPI2, strapping & GPIO collision checks)
- `20_datalink/` — `usb_host_link.{h,c}` (USB2 auto-detect ASCII + `host_frame` v1 Streams `1..5` strict-priority multiplexer) & `efr32_uart_mux.{h,c}` (optional J4 `UART0` `GPIO43/44` dual `sync_proto` + `host_frame` demux)
- `30_network/` — `zcl_efr32.{h,c}` (Zigbee 3.0 ZCL `EP1..EP6` + IAS Zone `0x0500` CIE aggregator + `< 25%` quality & `65 s` fail-closed guards)
- `60_presentation/` — `ws_json_codec.{h,c}` (`EFR32_Flutter` `VitalsReading.fromJson()` JSON + `flash_zone.push/pull` & `ir.*`/`plug.*` control router)
- `70_application/75_core/` — `efr32_test_harness.{h,c}` (7-gate automated RF + HIL bench grader & JSON report emitter)
- `firmware/` — Three build-ready ESP-IDF `v5.5.6` targets rebased on official Espressif SDKs:
  - `firmware/rcp_h2/` — Unified `ESP32-H2` `ot_rcp` overlay (`CONFIG_OPENTHREAD_NCP_VENDOR_HOOK=y`, serves both Zigbee & Thread!)
  - `firmware/zigbee_gateway/` — **Phase 1 (Now):** Official `espressif/esp-zigbee-sdk` `v2.1.1` Coordinator + W5500 Ethernet + `WS /vitals` (`:8765`) + REST `/api/v1/*` + USB2 CLI
  - `firmware/thread_br/` — **Phase 2 (Thread / Matter 1.5):** Official forked `espressif/esp-thread-br` (`14fee1d`) Border Router + W5500 Ethernet + Web GUI

<a id="flashing-both-chips"></a>

## Build & Dual-Chip Flashing (ESP32-S3 + ESP32-H2)

Install **ESP-IDF `v5.5.6`** (`./install.sh esp32s3,esp32h2` and `source ~/esp/esp-idf/export.sh`).

### Method 1 (Recommended — 1 USB-C Cable on **USB2** Only)
`ESP32-S3` controls `ESP32-H2` `EN` (`GPIO7`), `BOOT` (`GPIO8`), and `UART0` (`GPIO17/18`). `AUTO_UPDATE_RCP=y` packs the `ESP32-H2` image into `rcp_fw` SPIFFS and **automatically flashes `ESP32-H2` on first boot**:

```bash
# 1. Build unified ESP32-H2 ot_rcp binary (no cable needed on USB1):
./tools/build.sh rcp

# 2. Plug USB2 (lower port, near ESP32-S3) and flash Phase 1 Zigbee Gateway (V1.2 4 MB + W5500):
./tools/build.sh zigbee --port /dev/ttyACM0 --erase --flash-monitor

# (Or flash Phase 2 OpenThread Border Router on the exact same V1.2 board:)
./tools/build.sh thread --port /dev/ttyACM0 --erase --flash-monitor
```

### Method 2 (Direct 2-Port Manual Flash — Optional Recovery)
```bash
# 1. Plug USB1 (upper port, near ESP32-H2) and flash ESP32-H2 directly:
./tools/build.sh rcp --port /dev/ttyACM0 --flash

# 2. Plug USB2 (lower port, near ESP32-S3) and flash ESP32-S3:
./tools/build.sh zigbee --port /dev/ttyACM0 --erase --flash-monitor
```

Pass `--net wifi` when the Sub-Ethernet board is detached, or `--flash-size 8mb` on V1.3 `N8R2` boards.

<a id="verify"></a>

## Local Verification & Companion Host

```bash
python3 tools/run_checks.py
```

For USB2 / LAN diagnostics, 9-gate pre-flight health checks, DTC inspection, Auto-`FTIME` UTC sync, and JSONL session recording, use sibling repo [ESP32_HOST](https://github.com/exo-elec/ESP32_HOST):
```bash
python3 -m esp32_host scan
python3 -m esp32_host --port COM12 health --sync-time
```

<a id="docs"></a>

## Design & Hardware Documentation

- [`DESIGN.md`](DESIGN.md) · [`AGENTS.md`](AGENTS.md) · [`SOURCE.md`](SOURCE.md) · [`docs/HANDOFF.md`](docs/HANDOFF.md)
- [`docs/hardware/BSP-V1.2.md`](docs/hardware/BSP-V1.2.md) · [`docs/hardware/PINS.md`](docs/hardware/PINS.md) · [`docs/hardware/SCHEMATICS.md`](docs/hardware/SCHEMATICS.md)
- [`docs/architecture/SYSTEM-ARCHITECTURE.md`](docs/architecture/SYSTEM-ARCHITECTURE.md) · [`docs/architecture/EFR32-GATEWAY-PROTOCOL.md`](docs/architecture/EFR32-GATEWAY-PROTOCOL.md) · [`docs/architecture/EFR32-TEST-PLATFORM.md`](docs/architecture/EFR32-TEST-PLATFORM.md)
