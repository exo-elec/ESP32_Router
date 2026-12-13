# Changelog (`ESP32_Router`, `dev/S3H2`)

All notable EXO-ELEC changes on branch `dev/S3H2` (forked from `espressif/esp-thread-br` `main` @ `14fee1d`) are documented here.

## [0.3.0] - 2026-12-13

### Added
- **Multiplexed USB2 `host_frame` v1 Protocol (`20_datalink/usb_host_link.{h,c}` + `exo_uart_bench.c`):**
  - Reuses byte-identical `00_common/host_frame.{h,c}` (`0xA5 0x5A`, IEEE CRC-32, Streams `1..5`) with automatic zero-breakage dual-mode coexistence (boots in clean ASCII `exo-gw>` console without escape-sequence noise; auto-engages binary framed mode upon first valid CRC-32 frame from `ESP32_HOST`).
  - Redirects `esp_log_set_vprintf()` to Stream 5 (`HOST_STREAM_LOG`, drop-oldest ring) while framed, emits live 32 B `sync_proto` v2 Zigbee vitals on Stream 1 (`HOST_STREAM_RELAY`), 1 Hz Router + Zigbee status JSON on Stream 3 (`HOST_STREAM_TELEMETRY`), and binary TLV RPC (`0x01..0x03`, `0x10..0x1F`) on Stream 4 (`HOST_STREAM_CONTROL`).
  - Added bench loopback `zcl-sim` CLI command for end-to-end Zigbee → Stream 1 `sync_proto` → WebSocket `/vitals` verification.
- **`EFR32_Flutter` WebSocket Control Parity (`60_presentation/ws_json_codec.c`):** Added `hub_cmd.ack` handling for all `HomeControllerService` & `ActivitySessionService` prefixes (`room.*`, `hub.*`, `home.*`, `automation.*`, `device.*`, `hvac.*`, `activity.*`) plus `target` device fallback on `ir.tx`.

## [0.2.0] - 2026-12-13

### Added
- **C2000-caliber Persistent Version Control, Fault Memory & Observability Core (`00_common/`):**
  - `00_common/fw_version.h`: C2000-aligned packed 16-bit semantic version (`[15:12]=major, [11:6]=minor, [5:0]=patch`), hex-BCD `ESP32_ROUTER_BUILD_STAMP_U32`, board ID `0x5348`, and persistent schema version constants.
  - `00_common/dtc.{h,c}`: 14-slot SAE J1939-inspired persistent Diagnostic Trouble Code (DTC) engine (`0x1101..0x1601`, fixed per-code slots, active vs latched history, critical MIL persistence, occurrence saturation at `126`, freeze-frame `detail`).
  - `00_common/debug_monitor.{h,c}`: Single-symbol sequence-locked `g_gw_debug_monitor` (`seq` odd/even lock-free coherency) + 8-slot microsecond stage profiler (`ZCL_REPORT`, `IAS_NOTIF`, `WS_FORMAT`, `WS_BROADCAST`, `UART_MUX`, `NVS_COMMIT`, `TEST_REPORT`, `LOOP_TICK`).
  - `00_common/persist_store.{h,c}`: CRC-32/IEEE + `0x5A5A`/`0xA5A5` commit-sentinel A/B ping-pong persistent records (`Identity`, `Lifecycle`, `Diagnostics`, `Config`) with automatic dirty power-loss detection, abnormal reset critical DTC, firmware upgrade tracking, Auto-`FTIME` UTC clock sync, and unified CLI/REST JSON formatters.
- **ESP32-S3 NVS A/B Backend, CLI & REST Observability (`firmware/zigbee_gateway/`):**
  - `exo_persist_nvs.{h,c}`: Power-loss-safe A/B NVS namespace `exo_persist`, hardware Flash/PSRAM/chip-rev/MAC serial auto-probe, `esp_reset_reason()` mapping, clean-shutdown `reboot` flow.
  - New USB2 `exo-gw>` commands (`version`/`info`, `diag`/`dtc`, `dtc-clear`, `dbg`, `prof`, `ftime`, `persist-save`, `reboot`) and HTTP REST endpoints (`GET /api/v1/info`, `GET /api/v1/diag`, `POST /api/v1/diag/clear`, `GET /api/v1/debug`, `POST /api/v1/time`).
  - Companion standalone debug host repository created at `exo-elec/ESP32_HOST` (`dev/S3H2`).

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
