# ESP32_Router Design Document (`dev/S3H2`, Hardware V1.2)

> **Confirmed Hardware Target:** Espressif **ESP Thread Border Router / Zigbee Gateway V1.2** (`ESP32-S3-WROOM-1` with **8 MB** probed Quad Flash / 4 MB default image + 2 MB Quad PSRAM + `ESP32-H2-MINI-1-D4N2`) with **Sub-Ethernet Daughter Board V1.0** (`Wiznet W5500` RJ45 LAN on `J4`/`J2`).
> **Status (`v0.2.0`):** Local checks (`20/20` mutants killed), ESP-IDF `v5.5.5` cross-compilation (`esp_ot_rcp`, `zigbee_gateway`, `thread_br`), and USB2 (`COM12`) dual-chip bring-up verified on physical hardware (see [`TASK_LOG.md`](TASK_LOG.md) and [`docs/HANDOFF.md`](docs/HANDOFF.md)). Companion debug host: `exo-elec/ESP32_HOST` (`dev/S3H2`).

---

## 1. Purpose & Role in the EXO-ELEC Ecosystem

`ESP32_Router` turns the official Espressif **ESP Thread Border Router / Zigbee Gateway V1.2 + Sub-Ethernet** board into two tightly aligned roles for our **EFR32MG26B520 + IWR6843AOP** product (`EFR32_Zigbee`, `EFR32_HOST`, `EFR32_Flutter`):

1. **Production LAN/Wi-Fi Smart Home Gateway for `EFR32_Zigbee`:**
   - **Phase 1 (Now — Zigbee 3.0):** Runs official Espressif `esp-zigbee-sdk` v2.1.1 (`firmware/zigbee_gateway/`) as a **Zigbee 3.0 Coordinator + IAS Zone CIE** paired with `ESP32-H2` (`ot_rcp`), bridging `EFR32_Zigbee`'s 6 standard ZCL endpoints (`EP1–EP6`) over **W5500 Ethernet LAN** (or Wi-Fi STA fallback) to `EFR32_Flutter` via RFC-6455 WebSocket `ws://<gateway-ip>:8765/vitals` (both `VitalsReading.fromJson()` JSON and 32 B `efr32_sync_proto` v2 binary frames) and bidirectional control (`flash_zone.push/pull`, `ir.*`, `plug.*`).
   - **Phase 2 (Next — OpenThread & Matter 1.5):** Runs the forked `espressif/esp-thread-br` (`firmware/thread_br/`) with W5500 Ethernet + Web GUI + SRP/mDNS/NAT64/TREL + auto-RCP update as our Thread 1.4 Border Router, with a clean upgrade path to Matter 1.5 `thread-br-app` (`TexasInstruments/matter` `matter-v1.5-ti/examples/thread-br-app/esp32` / `espressif/esp-matter`) once `EFR32MG26` adds Matter-over-Thread firmware.
2. **Automated EFR32 Hardware-in-the-Loop (HIL) Test Platform:**
   - Exercises `EFR32_Zigbee` end-to-end over **both** wireless IEEE 802.15.4 (join latency, ZCL EP1–EP6 attribute reporting cadence, LQI/RSSI, IAS Zone `0x0500` CIE enrollment & sub-2 s fall-alert latency) **and** optional wired J4 `UART0` (`GPIO43/44` ↔ `EFR32 PB02/PB03`) speaking the exact `host_frame` v1 (`0xA5 0x5A`) and `sync_proto` v2 (`0xCA 0x5E`) wire protocols.
   - Exposes live grading and machine-readable JSON bench reports over USB2 (`USB-Serial-JTAG` console) and Ethernet/Wi-Fi HTTP REST (`/api/v1/status`, `/api/v1/test/report`, `/api/v1/permit-join`).

---

## 2. Proven Official Stack & OSI 7-Layer Design

1. **Single Unified ESP32-H2 Radio Co-Processor (`ot_rcp`) & 1-Cable Dual-Chip Flashing:**
   - Verified directly from both `espressif/esp-thread-br` (`14fee1d`) and `espressif/esp-zigbee-sdk` (`1c634c9`): **both** Espressif's Thread Border Router and Zigbee 3.0 Gateway use the **exact same ESP-IDF `$IDF_PATH/examples/openthread/ot_rcp`** firmware on `ESP32-H2` (built with `CONFIG_OPENTHREAD_NCP_VENDOR_HOOK=y`), over the **exact same UART1 Spinel link (`460800 8N1`, S3 `GPIO17/18` ↔ H2 `GPIO24/23`)** and **exact same auto-RCP update pins (`S3 GPIO7 -> H2 EN`, `S3 GPIO8 -> H2 GPIO9`)**.
   - With `CONFIG_AUTO_UPDATE_RCP=y`, ESP32-S3 automatically flashes ESP32-H2 on boot over a single USB2 cable (and USB1 remains available for direct manual H2 flashing).
2. **Exact OSI 7-Layer Architecture at Repo Root (Matching `C2000_RADAR` & `EFR32_Zigbee`):**
   - `00_common/` — Canonical V1.2 pins (`board_pins.h`), C2000-aligned packed version & build stamp (`fw_version.h`), 14-slot persistent DTC fault memory (`dtc.{h,c}`), sequence-locked debug monitor + 8-slot profiler (`debug_monitor.{h,c}`), CRC-32 + `0x5A5A`/`0xA5A5` A/B persistent engine (`persist_store.{h,c}`), and byte-identical `sync_proto.{h,c}` & `host_frame.{h,c}`
   - `10_phy/` — Board Support Package (`bsp_s3h2_v12.{h,c}`: V1.2 4 MB flash/PSRAM, W5500 SPI2, RCP UART1, J4 bench UART0, strapping & collision validator)
   - `20_datalink/` — Wired EFR32 dual-protocol stream mux (`efr32_uart_mux.{h,c}`: concurrent `0xCA 0x5E` + `0xA5 0x5A` RX demux & control probes)
   - `30_network/` — Zigbee 3.0 ZCL EP1–EP6 + IAS Zone `0x0500` CIE state model (`zcl_efr32.{h,c}`: LQI/RSSI + fail-closed `< 25%` quality & `65 s` staleness guard)
   - `60_presentation/` — `EFR32_Flutter` RFC-6455 JSON & control command codec (`ws_json_codec.{h,c}`: `VitalsReading.fromJson()`, `flash_zone.push/pull`, `ir.*`, `plug.*`)
   - `70_application/75_core/` — Automated 7-gate EFR32 RF/HIL test harness (`efr32_test_harness.{h,c}`)
3. **V1.2 (4 MB Flash + W5500 Ethernet) Default Out of the Box:**
   - Both firmware targets default to `CONFIG_ESPTOOLPY_FLASHSIZE_4MB=y` + 4 MB `partitions.csv` + `CONFIG_EXAMPLE_CONNECT_ETHERNET=y` + `CONFIG_EXAMPLE_USE_W5500=y` so builds fit V1.2 `M0N4R2` hardware with comfortable headroom (`856 KiB` free in `zigbee_gateway`, `156 KiB` free in `thread_br`). Optional `sdkconfig.defaults.8mb` + `partitions_8mb.csv` enable dual-slot OTA on V1.3 `N8R2` hardware.

---

## 3. Clean Repository Arrangement (`dev/S3H2`)

```text
ESP32_Router/                         # Fork of espressif/esp-thread-br (main untouched @ 14fee1d)
├── 00_common/                        # OSI L0: pins, fw_version, dtc, debug_monitor, persist_store, sync_proto, host_frame
├── 10_phy/                           # OSI L1: bsp_s3h2_v12.{h,c} (V1.2 BSP & GPIO validator)
├── 20_datalink/                      # OSI L2: efr32_uart_mux.{h,c} (dual 0xCA5E + 0xA55A mux)
├── 30_network/                       # OSI L3: zcl_efr32.{h,c} (ZCL EP1-EP6 + IAS Zone + 65 s guard)
├── 60_presentation/                  # OSI L6: ws_json_codec.{h,c} (Flutter JSON + control cmds)
├── 70_application/75_core/           # OSI L7: efr32_test_harness.{h,c} (7-gate HIL bench grader)
├── firmware/                         # Ready-to-build ESP-IDF v5.5.6 projects (V1.2 4MB + W5500)
│   ├── rcp_h2/                       # Unified ESP32-H2 ot_rcp overlay (Zigbee + Thread)
│   ├── zigbee_gateway/               # Phase 1: Zigbee 3.0 + W5500/Wi-Fi + WS /vitals + HIL
│   └── thread_br/                    # Phase 2: OpenThread BR + W5500/Wi-Fi + Matter 1.5 base
├── components/                       # Official espressif/esp-thread-br components only
├── docs/
│   ├── HANDOFF.md                    # Dual-chip flashing & V1.2 board bring-up runbook
│   ├── hardware/
│   │   ├── PINS.md                   # Canonical V1.2 schematic-verified pinout (CI-checked)
│   │   ├── SCHEMATICS.md             # Official schematics/datasheets/CAD library index
│   │   ├── BSP-V1.2.md               # Board Support Package guide (V1.2 + W5500)
│   │   └── reference/                # Local official PDFs & STEP CAD ZIPs + fetch script
│   └── architecture/
│       ├── SYSTEM-ARCHITECTURE.md    # End-to-end topology, proven stack, OSI layers, flash maps
│       ├── EFR32-GATEWAY-PROTOCOL.md # ZCL EP1-6, WS /vitals, control cmds, Matter 1.5 path
│       └── EFR32-TEST-PLATFORM.md    # Automated HIL test harness & acceptance gates
├── tests/
│   ├── golden/                       # Byte-identical sync_proto & host_frame golden vectors
│   ├── test_gateway_core.c           # Strict-C89 unit, golden, & Flutter contract tests
│   └── test_mutations.py             # Source-level mutation suite (0 survivors required)
├── tools/
│   ├── run_checks.py                 # Single mandatory local pre-commit gate (no GitHub CI)
│   ├── check_pinmux.py               # Verifies PINS.md <-> board_pins.h <-> sdkconfig.defaults*
│   ├── check_layers.py               # Enforces strict upward-only OSI include rules
│   ├── check_c89.py                  # Strict C89 sweep on all 00_common..70_application files
│   ├── check_configs.py              # Validates 4 MB/8 MB partitions, CMake, sibling parity
│   └── build.sh                      # One-command build & dual-chip flash helper
└── AGENTS.md · CHANGELOG.md · DESIGN.md · LICENSE · README.md · SOURCE.md · TASK_LOG.md
```

---

## 4. Detailed Design Documents

- **Hardware BSP, Pinout & Schematics:** [`docs/hardware/BSP-V1.2.md`](docs/hardware/BSP-V1.2.md) · [`docs/hardware/PINS.md`](docs/hardware/PINS.md) · [`docs/hardware/SCHEMATICS.md`](docs/hardware/SCHEMATICS.md)
- **System Architecture & OSI Stack:** [`docs/architecture/SYSTEM-ARCHITECTURE.md`](docs/architecture/SYSTEM-ARCHITECTURE.md)
- **EFR32 Gateway, ZCL, WebSocket & Matter 1.5 Protocol:** [`docs/architecture/EFR32-GATEWAY-PROTOCOL.md`](docs/architecture/EFR32-GATEWAY-PROTOCOL.md)
- **EFR32 HIL Test Platform & Bench Acceptance:** [`docs/architecture/EFR32-TEST-PLATFORM.md`](docs/architecture/EFR32-TEST-PLATFORM.md)
- **Dual-Chip Flashing & Bring-Up Handoff:** [`docs/HANDOFF.md`](docs/HANDOFF.md)
