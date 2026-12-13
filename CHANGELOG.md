# Changelog (`ESP32_Router`, `dev/S3H2`)

All notable EXO-ELEC changes on branch `dev/S3H2` (forked from `espressif/esp-thread-br` `main` @ `14fee1d`) are documented here.

## [0.1.0] - 2026-12-13

### Added
- **Branch `dev/S3H2`** branched cleanly off untouched upstream `espressif/esp-thread-br` `main` (`14fee1d`, ESP-IDF `v5.5.6`).
- **Schematic-verified hardware documentation (`docs/hardware/PINS.md`, `SCHEMATICS.md`, `schematics/fetch_schematics.sh`):** Full pinout audit from official Espressif `esp_thread_br_zigbee_gw_schematics_v1.3.pdf` (Sheet 2 Rev 1.2) and `esp_thread_br_zigbee_gw_sub_ethernet_schematiccs_v1.0.pdf` (W5500), including 4 MB (`M0N4R2` V1.2) vs 8 MB (`N8R2` V1.3) flash coverage and free J4 `UART0` (`GPIO43/44`) bench hookup to `EFR32_Zigbee`.
- **Architecture & protocol design docs (`DESIGN.md`, `SOURCE.md`, `AGENTS.md`, `docs/architecture/{SYSTEM-ARCHITECTURE,EFR32-GATEWAY-PROTOCOL,EFR32-TEST-PLATFORM}.md`, `docs/HANDOFF.md`).**
- **Strict-C89 zero-heap portable core (`00_common..70_application/`):**
  - Canonical schematic-verified `board_pins.h` and single-source `fw_version.h` (`0.1.0`).
  - Byte-identical `sync_proto.{h,c}` and `host_frame.{h,c}` synced from `EFR32_Zigbee` (`dev/B520`) with matching golden vectors under `tests/golden/`.
  - `zcl_efr32.{h,c}`: ZCL EP1–EP6 + IAS Zone `0x0500` aggregator with fail-closed `< 25%` quality and `65 s` staleness guards.
  - `ws_json_codec.{h,c}`: Zero-heap `EFR32_Flutter` `VitalsReading.fromJson()` serializer and bidirectional `flash_zone.push/pull` & `ir.*`/`plug.*` control responder.
  - `efr32_test_harness.{h,c}`: Deterministic 7-gate HIL/RF test bench grader with JSON report output.
- **Proven official ESP-IDF target projects (`firmware/`):**
  - `firmware/rcp_h2/`: Unified ESP32-H2 `ot_rcp` overlay (`CONFIG_OPENTHREAD_NCP_VENDOR_HOOK=y`) serving both Zigbee and Thread.
  - `firmware/zigbee_gateway/`: Rebased on `espressif/esp-zigbee-sdk` v2.1.1 (`1c634c9`) with W5500 Sub-Ethernet, ZCL EP1–EP6 client clusters, IAS Zone CIE auto-enrollment, RFC-6455 WebSocket `/vitals` (`:8765`), HTTP REST `/api/v1/*`, J4 UART0 bench bridge, USB2 console, and 4 MB + 8 MB presets.
  - `firmware/thread_br/`: Rebased directly on forked `espressif/esp-thread-br` (`14fee1d`) with W5500 Sub-Ethernet LAN, Web GUI, `AUTO_UPDATE_RCP`, and 4 MB + 8 MB presets, ready for Phase 2 Matter 1.5 Thread BR (`TexasInstruments/matter` `matter-v1.5-ti`).
- **Automated verification suite & CI (`tools/{run_checks,check_pinmux,check_layers,check_c89,check_configs}.py`, `tools/build.sh`, `tests/{test_gateway_core.c,test_mutations.py}`, `.github/workflows/ci.yml`).**
