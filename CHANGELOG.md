# Changelog (`ESP32_Router`, `dev/S3H2`)

All notable EXO-ELEC changes on branch `dev/S3H2` (forked from `espressif/esp-thread-br` `main` @ `14fee1d`) are documented here.

## [0.6.0] - 2026-12-13

### Added
- **OSI Layer 4 Cloud-Free Multi-Protocol LAN Wi-Fi Smart Switch/Plug Engine (`40_transport/lan_plug_proto.{h,c}`, `firmware/zigbee_gateway/main/lan_plug_client.{h,c}`):**
  - Clean-room local wire-protocol compatibility with zero vendor SDK/app dependency: **Tuya / Smart Life** local TCP `:6668` (**v3.3** `55AA` AES-128-ECB + CRC-32, **v3.4** `55AA` 3-way session key + HMAC-SHA256, **v3.5** `6699` AES-128-GCM), **eWeLink / Sonoff** LAN `:8081` (`POST /zeroconf/switch` DIY plaintext + AES-128-CBC LAN v2), **OpenBeken / Tasmota** HTTP (`/cm?cmnd=Power`), and **Shelly Gen2/3/4** Local RPC (`/rpc/Switch.Set`).
  - CRC-32-sealed NVS persistence (`gw_plugs`), active UDP `6666`/`6667` + mDNS `_ewelink._tcp`/`_shelly._tcp` LAN discovery, secret-safe JSON (`has_key` only, never leaks `local_key`), and virtual short addresses `0xFF01..0xFF08` so `edge_rules` dispatches Fall/Presence triggers seamlessly to **both** Zigbee 3.0 and Wi-Fi LAN smart switches/plugs.
- **AWS IoT Core Remote Bridge & Unique Silicon Hardware Device ID (`40_transport/aws_iot_proto.{h,c}`, `firmware/zigbee_gateway/main/aws_iot_client.{h,c}`):**
  - Derives immutable per-board `device_id` (`S3-<12-hex-eFuse-MAC>`, e.g. `S3-7C4FAD82F490`) and unique inside-room zero-DNS mDNS host (`gw-7c4fad82f490.local`, TXT `id=S3-7C4FAD82F490`).
  - Official ESP-IDF `esp-mqtt` TLS 1.2 client (`:8883` or `:443` ALPN `x-amzn-mqtt-ca`), NVS PEM certificate storage, Device Shadow reported/delta (`$aws/things/<id>/shadow/update`), and remote command dispatch (`gw/<id>/cmd` → Zigbee & LAN Wi-Fi plugs, permit-join, LAN scan).
- **Direct Bluetooth 5.0 LE Setup GATT on ESP32-S3 (`40_transport/ble_setup_proto.{h,c}`, `firmware/zigbee_gateway/main/ble_setup_gatt.{h,c}`):**
  - NimBLE peripheral-only GATT server (separate from `ESP32-H2` Zigbee radio) advertising `Hub-GW-<MAC4>` (`e5000001-5333-4832-a5a5-487562536574`) for direct mobile onboarding (`wifi|...`, `aws|...`, `permit-join|...`, `lan-scan`, `lan-plug-add|...`) with live LAN IP handoff notifications.
- **Unified Interfaces:** REST `/api/v1/{lan-plugs,lan-plugs/scan,aws,ble}`, USB2 Stream 4 TLVs `0x22..0x27`, and CLI `lan-plugs`, `lan-plug-add`, `lan-plug-cmd`, `lan-plug-del`, `lan-scan`, `aws-status`, `aws-config`, `ble-setup`.

## [0.5.0] - 2026-12-13

### Added
- **Multi-Device Zigbee Mesh Registry, Repeater/LQI Topology & Continuous Latency Telemetry (`30_network/zb_mesh_registry.{h,c}`, `zigbee_gateway.c`, `exo_ws_server.c`, `exo_uart_bench.c`):**
  - Tracks up to 16 joined Zigbee devices (Coordinator, Routers/Repeaters, Radar nodes, Smart Plugs) and 24 ZDO neighbor LQI links (`ezb_zdo_nwk_mgmt_lqi_req`), automatic 120 s stale offline sweep, continuous ZCL Basic Read RF RTT ping (`avg`/`max` ms), and end-to-end `ZCL → WS` delivery latency (`e2e_zcl_to_ws_us`).
  - Upgraded WebSocket server to `8` concurrent clients with LRU socket purge, 15 s RFC-6455 `PING`/`PONG` keepalive, live LAN WebSocket RTT measurement (`ws_rtt_last_ms` / `ws_rtt_avg_ms`), and unresponsive client eviction.
  - Added zero-conf Apple TV / Bonjour mDNS discovery (`zigbee-gw.local`, `_zigbee-gw._tcp` TXT metadata with `fw`, `xy`, `ws`, `hw`, `serial` — no redundant `exo` prefix).
  - Exposed `GET /api/v1/mesh`, `POST /api/v1/mesh/scan`, USB2 TLVs `0x1D (GET_MESH)` / `0x1E (MESH_SCAN)`, and CLI `mesh` / `mesh-scan` / `rf-ping`.
- **Deterministic Local Edge Automation Engine (`70_application/75_core/edge_rules.{h,c}`):**
  - Apple Home Hub-style offline-capable local rules (up to 8 rules, `< 50 µs` evaluation, rising/falling transition triggers `FALL_ALERT / BED_EXIT / OCCUPIED / VACANT / SLEEP_DEEP / WAKE_UP`, per-rule cooldown anti-chatter, fail-closed stale suppression, dispatching Zigbee Smart Plug `On/Off 0x0006` in `< 20 ms`).
  - Exposed `GET/POST /api/v1/rules`, USB2 TLVs `0x20 (GET_RULES)` / `0x21 (SET_RULE)`, and CLI `rules` / `rule-add` / `rule-del`.
- **Simultaneous Zigbee 3.0 + Matter 1.4/1.5 Bridge Blueprint & Project Scaffold (`firmware/matter_zigbee_bridge/`, `docs/architecture/SIMULTANEOUS-ZIGBEE-MATTER.md`):**
  - Official `espressif/esp-matter` simultaneous Zigbee-on-H2 + Matter-Bridge-over-W5500-Ethernet project scaffold targeting 8 MB Flash (`partitions_8mb.csv`), exposing `EFR32_Zigbee` + Zigbee Smart Plugs natively to Apple Home / Apple TV / Google Home without 802.15.4 radio time-slicing degradation.

## [0.4.0] - 2026-12-13

### Added
- **EXO Manufacturer-Specific ZCL Cluster `0xFC00` (mfg code `0x1049`, EP1) Full 2nd-Gen Bridge (`00_common/zcl_exo_mfg.{h,c}`, `30_network/zcl_efr32.{h,c}`, `60_presentation/ws_json_codec.c`, `firmware/zigbee_gateway/`):**
  - Byte-identical strict-C89 zero-heap codec synced 9/9 with `EFR32_Zigbee` (`dev/B520`), carrying 4D posture, 2D `(target_x_cm, target_y_cm)` + `active_zone_type`, `state_confidence`, HRV (`RMSSD`/`SDNN`), `resp_pause_flag`, HVAC PMV comfort band (`-3..+3`), `radar_sleeping`, `radome_blocked`, up to 4 compact co-sleeper slots, `FLASH ZONE` CLI commands/replies, `128 B` `vital_params` OTA chunks, and `IR_TX`/`IR_ACK`.
  - Enforced strict fail-closed coercion in `zcl_efr32_snapshot()` (empty room or stale link zeroes posture, `(target_x, target_y)`, HRV, and co-sleepers; quality `< 25%` withholds HRV/resp_pause).
  - Emits full 2nd-gen `EFR32_Flutter` `VitalsReading.fromJson()` WebSocket JSON (`posture`, `target_x_cm`, `target_y_cm`, `active_zone_type`, `hrv_rmssd_ms`, `hrv_sdnn_ms`, `resp_pause_flag`, `hvac_pmv_band`, `radar_sleeping`, `radome_blocked`, `co_sleep_guarded`, `co_sleep_separated`, `co_sleepers[]`).
  - Added real Zigbee 3.0 Smart Plug `On/Off (0x0006)` control (`exo_gw_send_plug_onoff`, CLI `plug <short_hex> <ep> <on|off|toggle>`, and USB2 Stream 4 Control TLV `0x1C`), `0xFC00` ZDO bind during device interview, `zcl-ext-sim` bench loopback injector, and expanded `rcp_version[80]` so full `ESP32-H2` version timestamps never truncate.
- **Hardware V1.2 S3→H2 Status LEDs, `SW4 BOOT2` Button & W5500 LAN PHY Control (`00_common/board_pins.h`, `firmware/rcp_h2/`, `firmware/zigbee_gateway/main/exo_board_io.{h,c}`):**
  - Assigned populated `0 Ω` inter-chip bridges `R18` (`S3_GPIO6 → H2_GPIO12 → D10 Green H2_GPIO22`) and `R19` (`S3_GPIO5 → H2_GPIO4 → D11 Blue H2_GPIO25`) for real-time status LED control with zero Spinel modification (since `ESP32-S3` has no direct on-board LEDs and `D9` Red is hardwired to `3V3`).
  - Added self-contained `firmware/rcp_h2/` ESP32-H2 unified RCP project (`OPENTHREAD_NCP_VENDOR_HOOK=y`) with 2× power-on blink POST and 25 ms active-low LED mirror (`CONFIG_RCP_SRC_DIR="${CMAKE_SOURCE_DIR}/../rcp_h2/build"`, auto-flashed via `AUTO_UPDATE_RCP`).
  - Added `exo_board_io` live patterns (D10 Green = Zigbee / Permit-Join / Occupied / Fall SOS; D11 Blue = W5500 LAN PHY / IPv4 / Wi-Fi / Critical MIL), `SW4 BOOT2 (GPIO0)` short-press Permit Join & long-press DTC clear, and CLI `led <auto|on|off|blink>`.
  - Lowered Sub-Ethernet V1.0 W5500 SPI2 clock from `36 MHz` to `20 MHz` (GPIO-matrix reliable across `J4/J2`) and registered `ETH_EVENT` PHY link/speed/duplex tracking (`net-status` + `GW_DTC_ETH_W5500_LINK_DOWN`).
- **Cross-Repo `vx.y.z` Compatibility Policy:** Locked `ESP32_Router` firmware and `ESP32_HOST` to share matching `MAJOR.MINOR` (`0.4.x`) while allowing independent `PATCH` (`z`) upgrades on either side.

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
