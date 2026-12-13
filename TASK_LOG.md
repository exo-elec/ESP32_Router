# Task Log (`ESP32_Router`, `dev/S3H2`)

## 2026-12-13 — Project Bootstrap, Schematic Audit, Proven Dual-Stack Architecture & Host Gate (`v0.1.0`)

- **Fork & branch setup:** Cloned `exo-elec/ESP32_Router` (clean fork of `espressif/esp-thread-br` `main` @ `14fee1d`, ESP-IDF `v5.5.6`), added `upstream` remote, kept `main` untouched, and created MCU-named branch **`dev/S3H2`**.
- **Official hardware verification:** Verified target board from `TexasInstruments/matter` `matter-v1.5-ti/examples/thread-br-app/esp32` (`ESP Thread Border Router / Zigbee Gateway V1.2`, `ESP32-S3-WROOM-1-M0N4R2` + `ESP32-H2-MINI-1`) plus Espressif `Sub-Ethernet` W5500 daughter board. Downloaded and visually audited both official Espressif schematics:
  - `esp_thread_br_zigbee_gw_schematics_v1.3.pdf` (SHA-256 `cc72cc90ec0bc5ec33b1e1ad0e1be64ce083752985f8c34489d7b7c8bd0e0069`)
  - `esp_thread_br_zigbee_gw_sub_ethernet_schematiccs_v1.0.pdf` (SHA-256 `7cc457dc40aa4e1e7f1115f0a071904e765d2cbe7dce570d6b53f587886b6e2d`)
- **Upstream baseline alignment:** Verified exact APIs from `espressif/esp-zigbee-sdk` `v2.1.1` (`1c634c9`), `espressif/esp-thread-br` (`14fee1d`), and `espressif/esp-idf` `v5.5.6` (`880a203`), confirming one unified ESP32-H2 `ot_rcp` image (`CONFIG_OPENTHREAD_NCP_VENDOR_HOOK=y`) serves both Phase 1 Zigbee 3.0 Gateway and Phase 2 OpenThread Border Router.
- **Software deliverables:** Implemented strict-C89 `00_common..70_application/`, ESP-IDF projects `firmware/{rcp_h2,zigbee_gateway,thread_br}/`, full design docs, and automated verification gate `tools/run_checks.py` + `.github/workflows/ci.yml`.
- **ESP-IDF `v5.5.5` cross-compilation verified (2026-12-13, all 3 images linked cleanly for Hardware V1.2 4 MB + W5500):**
  - `esp_ot_rcp.bin` (`esp32h2`, `CONFIG_OPENTHREAD_NCP_VENDOR_HOOK=y`): `0x33030` B (`208,944` B, **80% free**).
  - `exo_zigbee_gateway.bin` (`esp32s3`, `esp-zigbee-lib 2.1.1`, auto-bind + ZCL Configure Reporting + IAS CIE write, async Ethernet + runtime `wifi <ssid> [pass]` CLI, mDNS, WS/REST port 8765, embedded `rcp_fw.bin` at `0x2a1000`): `0x127d40` B (`1,211,712` B, **54% free** of 2.5 MB app slot).
  - `exo_thread_br.bin` (`esp32s3`, OpenThread Border Router + Web GUI `web_storage.bin` at `0x310000` + embedded `rcp_fw.bin` at `0x342000`): `0x1411e0` B (`1,315,296` B, **58% free** of 3.0 MB app slot).
- **Zigbee protocol compatibility audit (`IWR6843 + EFR32_Zigbee` ↔ `ESP32_Router` ↔ `EFR32_Flutter`):** Audited `EFR32_Zigbee/config/zcl/zcl_config.zap` and `app.c`. Fixed missing ZDO `Bind_req` + ZCL `Configure Reporting` (EP1–EP6, `max=30 s < 65 s`) directly in `zigbee_gateway.c`; documented remaining `EFR32_Zigbee` ZAP IAS CIE attributes (`0x0010`/`0x0011`) and optional `0xFC00` vendor cluster for extended 4D/room-zone/IR features in `docs/architecture/EFR32-GATEWAY-PROTOCOL.md`.
- **Physical Board Bring-Up & Dual-Chip Verification PASSED (2026-12-13, USB2 `COM12` via `esptool.exe v5.7.0`, 1 USB-C cable only):**
  - **Hardware ID probed:** `ESP32-S3 (QFN56) rev v0.2`, `MAC=7c:4f:ad:82:f4:90`, `2 MB` Embedded Quad PSRAM, **`8 MB` Quad Flash** (`Mfr=0x20 Dev=0x4017`, confirming this V1.2 board has an 8 MB flash module; 4 MB image runs cleanly and `--flash-size 8mb` dual-OTA is also supported).
  - **Dual-chip flash & auto-update:** Erased + flashed all 5 partitions (`bootloader`, `partition-table`, `ota_data`, `exo_zigbee_gateway.bin`, `rcp_fw.bin`) with SHA-256 hash verification. On first boot, ESP32-S3 automatically updated `ESP32-H2` over `GPIO7/8/17/18` (`Running RCP version: openthread-esp32/b774170f-b678a4f; esp32h2; 2026-12-13 09:46:53 UTC`) with zero cable connected to `USB1`.
  - **Live subsystem milestones observed on `COM12`:**
    - `EXO_ZB_GW: EXO-ELEC dev/S3H2 fw=0.1.0 hw=V1.2 bsp_check=0x00`
    - `esp_eth.netif.netif_glue: 7c:4f:ad:82:f4:93` (`W5500` Sub-Ethernet initialized cleanly on SPI2)
    - `EXO_WS: Listening on port 8765 (WS /vitals + REST /api/v1/*)`
    - `EXO_BENCH: J4 EFR32 HIL UART0 active (TX=GPIO43 RX=GPIO44 @ 460800)`
    - `EXO_ZB_GW: Coordinator rebooted (PAN=0x8302 ch=13)` + `Permit join status: 180 s`
    - USB2 `exo-gw>` loop tests: `status`, `net-status`, `permit-join 60` (`ESP_OK`), `test-start rf` (`OK`), `test-report` (valid JSON), `efr-ping` (`ESP_OK`), `efr-version` (`ESP_OK`).
- **Remaining physical bench items:** Connect Ethernet cable (or run `wifi <ssid> <pass>` to iPhone 2.4 GHz hotspot) to verify IPv4 DHCP + `http://<ip>:8765/api/v1/status`, then pair live `EFR32_Zigbee` node and capture RF RSSI/LQI + `EFR32_Flutter` WebSocket vitals.

## 2026-12-13 — C2000-Grade Persistent Version Control, DTCs, Debug Monitor & Standalone `ESP32_HOST` (`v0.2.0`)

- **Portable `00_common/` observability & persistence core (strict C89, zero-heap, SDK-free):**
  - `00_common/fw_version.h`: bumped to `0.2.0` with C2000-aligned 16-bit packed version (`[15:12]=major, [11:6]=minor, [5:0]=patch`, `128`), hex-BCD `ESP32_ROUTER_BUILD_STAMP_U32 = 0x20261213UL`, board ID `0x5348`, and schema versions.
  - `00_common/dtc.{h,c}`: 14-slot SAE J1939-inspired persistent fault memory (`0x1101..0x1601`, fixed slots, occurrence saturation at `126`, critical MIL latching across reboot).
  - `00_common/debug_monitor.{h,c}`: single-symbol sequence-locked `g_gw_debug_monitor` (`seq` odd/even coherency) + 8-slot microsecond profiler (`g_gw_prof_last_us`/`max_us`).
  - `00_common/persist_store.{h,c}`: CRC-32/IEEE + `0x5A5A`/`0xA5A5` commit-sentinel A/B ping-pong records (`Identity`, `Lifecycle`, `Diagnostics`, `Config`), dirty power-loss detection, abnormal reset critical DTC, Auto-`FTIME` UTC sync, and unified JSON formatters.
- **Target NVS backend, CLI & REST (`firmware/zigbee_gateway/`):**
  - Added `exo_persist_nvs.{h,c}` (`exo_persist` A/B NVS slots, silicon MAC serial auto-provisioning `S3-7C4FAD82F490`, clean reboot marker), 10 new USB2 CLI commands (`version`/`info`, `diag`/`dtc`, `dtc-clear`, `dbg`, `prof`, `ftime`, `persist-save`, `reboot`), and 5 new REST endpoints (`/api/v1/info`, `/api/v1/diag`, `/api/v1/diag/clear`, `/api/v1/debug`, `/api/v1/time`).
  - Removed `.github/` CI workflow per owner policy (local verification only via `python3 tools/run_checks.py`).
- **Verification & Live `COM12` Hardware Proof via standalone `exo-elec/ESP32_HOST` (`dev/S3H2`):**
  - `python3 tools/run_checks.py`: **ALL PASSED (`20/20` mutants killed, `0` survivors)**.
  - `idf.py build` (`v0.2.0`): `exo_zigbee_gateway.bin` = `0x12a9b0` B (`1,223,088` B, **53% free**).
  - Flashed `COM12` via `python3 -m esp32_host flash zigbee --erase` (auto-detected `303a:1001`, excluded C2000 `COM7`).
  - Live `esp32_host health --sync-time`: `8/9 PASS` (`WARN` only on unattached RJ45/Wi-Fi), `free_heap=201,956 B`, `LOOP_TICK=80 us` (`max 91 us`), `NVS_COMMIT=1839 us`, `MIL=off`, `0` DTCs.
  - Live clean-reboot persistence test (`esp32_host reboot` → `info` + `diag`): verified `boot_count` incremented `1 → 2`, `total_uptime_s=61`, `last_utc_s=1797157740` persisted in A/B NVS, `reset_reason=SW`, `mil_on=false`, `0` false dirty-power DTCs.
  - Live JSONL session recording verified (`record --tag live_v020 --count 2` → 3 valid rows).

## 2026-12-13 — Cross-Ecosystem Research, Multiplexed USB2 `host_frame` v1 Protocol & `ESP32_HOST` Upgrade (`v0.3.0`)

- **Cross-repo protocol audit:** Surveyed `IWR6843_RADAR`/`IWR6843_BLT`/`IWR6843_HOST`, `C2000_RADAR`/`C2000_HOST`, and `EFR32_Zigbee`/`EFR32_HOST`/`EFR32_Flutter` to unify USB2 framing, single-owner priority TX, lossless raw logging, and Flutter WebSocket control parity.
- **USB2 `host_frame` v1 Multiplexer (`20_datalink/usb_host_link.{h,c}` + `exo_uart_bench.c`):**
  - Kept `00_common/{host_frame,sync_proto}.{h,c}` **6/6 byte-identical** with `EFR32_Zigbee`.
  - Replaced blocking `esp_console` REPL on USB-Serial-JTAG with direct dual-mode `usb2_link_task` (boots in clean ASCII `exo-gw>` mode without escape noise; auto-switches to CRC-32 `host_frame` v1 Streams `1..5` on first valid frame, hooking `esp_log_set_vprintf()` to Stream 5 drop-oldest ring and serving Stream 1 32 B `sync_proto` Zigbee vitals, Stream 2 CLI, Stream 3 1 Hz status JSON, and Stream 4 TLVs `0x01..0x03`, `0x10..0x1F`).
  - Expanded `60_presentation/ws_json_codec.c` `hub_cmd.ack` coverage across all `EFR32_Flutter` `HomeControllerService` & `ActivitySessionService` command prefixes (`ir.*`, `plug.*`, `room.*`, `hub.*`, `home.*`, `automation.*`, `device.*`, `hvac.*`, `activity.*`).
- **Verification & Live `COM12` Proof (`v0.3.0` flashed without erase over `v0.2.0`):**
  - `python3 tools/run_checks.py`: **ALL PASSED (`24/24` mutants killed, `0` survivors)**.
  - `idf.py build` (`v0.3.0`): `exo_zigbee_gateway.bin` = `0x129b90` B (`1,219,472` B, **53% free** — smaller than `v0.2.0`!).
  - Live `ESP32_HOST` `health --sync-time`: `framed=True`, `frames_ok=16`, `crc_err=0`, `seq_gaps=0`, **`boot=#3 upgrades=1`** (proved live A/B NVS `0.2.0 -> 0.3.0` upgrade tracking!), live `ESP32-H2` RCP string returned via `0x02 GET_VERSION`.
  - Live `zcl-sim 1 64.5 14.0 92 3 --ias 0x0001` bench loopback: verified bit-exact parity between Stream 1 32 B `sync_proto` v2 (`0xCA 0x5E`, CRC-16) and `0x1B GET_ZCL` `EFR32_Flutter` JSON.
  - Live `monitor`, lossless `record`, offline `replay` (`2334` raw bytes, `5` frames, `0` CRC errors, `0` seq gaps), and binary `0x19 CLEAN_REBOOT` (`boot_count: 3 -> 4`, `reset_reason="SW"`, `0` DTCs) all passed on hardware.

## 2026-12-13 — EXO `0xFC00` 2nd-Gen Bridge, Smart Plug `0x0006`, S3→H2 `D10/D11` LEDs, W5500 LAN PHY & `vx.y.z` Policy (`v0.4.0`)

- **EXO Vendor ZCL Cluster `0xFC00` (mfg `0x1049`, EP1) & Smart Plug `0x0006` (`00_common/zcl_exo_mfg.{h,c}`, `30_network/zcl_efr32.{h,c}`, `60_presentation/ws_json_codec.c`, `firmware/zigbee_gateway/`):**
  - Added byte-identical strict-C89 zero-heap `zcl_exo_mfg.{h,c}` + `tests/golden/zcl_exo_mfg_golden.json` (`9/9` files locked byte-identically with `EFR32_Zigbee`), fail-closed `zcl_efr32_snapshot()` coercion, full 2nd-gen `EFR32_Flutter` `VitalsReading.fromJson()` fields, Zigbee Smart Plug `On/Off (0x0006)` (`plug` CLI + USB2 TLV `0x1C`), `zcl-ext-sim` bench loopback, and untruncated `rcp_version[80]`.
  - Enforced cross-repo `vx.y.z` compatibility (`ESP32_HOST` ↔ `ESP32_Router` share exact `x.y = 0.4`, independent `z` patches).
- **Hardware V1.2 LED & LAN Pinmux Fix (`00_common/board_pins.h`, `docs/hardware/PINS.md`, `firmware/rcp_h2/`, `firmware/zigbee_gateway/main/exo_board_io.{h,c}`):**
  - Audited official V1.2 schematics confirming `D9` Red is hardwired to `3V3` and `D10` Green (`H2_GPIO22`) / `D11` Blue (`H2_GPIO25`) are wired to `ESP32-H2` (zero LEDs on `ESP32-S3`).
  - Wired populated `0 Ω` bridges `R18` (`S3_GPIO6 → H2_GPIO12 → D10 Green`) and `R19` (`S3_GPIO5 → H2_GPIO4 → D11 Blue`), built self-contained `firmware/rcp_h2/` with 2× boot blink POST + 25 ms mirror (`CONFIG_RCP_SRC_DIR="${CMAKE_SOURCE_DIR}/../rcp_h2/build"`), added `exo_board_io` live patterns + `SW4 BOOT2 (GPIO0)` short/long press + `led <auto|on|off|blink>` CLI.
  - Lowered W5500 Sub-Ethernet SPI2 clock `36 MHz → 20 MHz` and registered `ETH_EVENT` PHY link/speed/duplex tracking (`net-status` + `GW_DTC_ETH_W5500_LINK_DOWN`).
- **Verification & Live `COM12` Hardware Proof (`v0.4.0` flashed without erase via USB2):**
  - `python3 tools/run_checks.py`: **ALL PASSED (`28/28` mutants killed, `0` survivors, `9/9` EFR32 parity, `ESP32_HOST x.y=0.4` matched)**.
  - `idf.py build`: `firmware/rcp_h2/build/esp_ot_rcp.bin` (`0x338c0` B, 80% free) packed into `exo_zigbee_gateway.bin` (`0x12b6b0` B, 53% free) + `rcp_fw.bin`.
  - Flashed `COM12` via `python3 -m esp32_host --port COM12 flash zigbee`: `AUTO_UPDATE_RCP` automatically updated `ESP32-H2` (`openthread-esp32/b774170f-b678a4f; esp32h2;  2026-12-13 11:36:42 UTC`, untruncated), incremented A/B NVS `upgrades=2` (`boot=#6`, `reset=SW`), verified `led blink` / `led auto` (`ESP_OK`), `net-status` W5500 PHY tracking, full `0xFC00` `zcl-ext-sim` → `vitals` JSON, and `0` CRC errors / `0` seq gaps.
  - Updated `README.md` across `ESP32_Router`, `ESP32_HOST`, and `EFR32_Zigbee` to FrogPilot style with Mermaid dual-ESP & software-separation diagrams.

## 2026-12-13 — Production Gateway Upgrade: Mesh/Repeater LQI, RF/WS Latency, Zero-Conf mDNS, Local Edge Rules & Simultaneous Zigbee+Matter Bridge Blueprint (`v0.5.0`)

- **Portable Strict-C89 OSI Core (Zero `exo` Prefix on New Modules):**
  - `30_network/zb_mesh_registry.{h,c}`: 16-device Zigbee mesh roster, 24-link ZDO `Mgmt_Lqi_req` neighbor/repeater topology, 120 s stale offline sweep, continuous ZCL Basic Read RF RTT EMA/max tracker, WS Ping/Pong RTT, and `e2e_zcl_to_ws_us`.
  - `70_application/75_core/edge_rules.{h,c}`: 8-rule deterministic local edge automation engine (rising/falling transitions on `FALL_ALERT / BED_EXIT / OCCUPIED / VACANT / SLEEP_DEEP / WAKE_UP`, per-rule cooldown anti-chatter, fail-closed stale suppression, `< 20 ms` local Smart Plug `0x0006` dispatch).
- **Gateway Server, Zero-Conf mDNS & Simultaneous Zigbee+Matter Bridge (`firmware/`):**
  - Upgraded `exo_ws_server.c` to `8` clients + LRU purge + 15 s RFC-6455 Ping/Pong LAN RTT keepalive + dead-socket eviction + REST `/api/v1/mesh`, `/api/v1/mesh/scan`, `/api/v1/rules`.
  - Added Apple TV / Bonjour zero-conf mDNS (`zigbee-gw.local`, `_zigbee-gw._tcp` TXT metadata) and USB2 TLVs `0x1D/0x1E/0x20/0x21` + CLI `mesh`, `mesh-scan`, `rf-ping`, `rules`, `rule-add`, `rule-del`.
  - Added simultaneous Zigbee 3.0 + Matter 1.4/1.5 Bridge scaffold [`firmware/matter_zigbee_bridge/`](firmware/matter_zigbee_bridge/README.md) & [`docs/architecture/SIMULTANEOUS-ZIGBEE-MATTER.md`](docs/architecture/SIMULTANEOUS-ZIGBEE-MATTER.md) rebased on official `espressif/esp-matter/examples/bridge_apps/zigbee_bridge` (8 MB Flash + 2 MB PSRAM).
- **Verification & Live `COM12` Proof (`v0.5.0` flashed without erase):**
  - `python3 tools/run_checks.py`: **ALL PASSED (`30` OSI files, `32/32` mutants killed, `ESP32_HOST x.y=0.5` matched)**.
  - `idf.py build`: `exo_zigbee_gateway.bin` = `0x12e2e0` B (**53% free**).
  - Live `COM12`: `fw=0.5.0`, `boot=#7`, `upgrades=3`, Coordinator IEEE `1051dbfffe672ac9` in mesh roster, live `mesh-scan` OK, live local rule #1 (`FALL_ALERT → 0x5678 PLUG_ON`) fired (`fire_count=1`), `e2e_zcl_to_ws_us=379 µs`, live `ESP32_HOST v0.5.0` zero-click Windows GUI auto-connect in **`0.34 s`** (`0` CRC errors / `0` seq gaps).

## 2026-12-13 — Local Wi-Fi Smart Plugs (Tuya/eWeLink/OpenBeken/Shelly), AWS IoT Device ID, Zero-DNS mDNS & Direct BLE 5.0 Setup + NVS Wi-Fi (`v0.6.0`)

- **Portable Strict-C89 OSI Layer 4 (`40_transport/`, Zero `exo` Prefix):**
  - `40_transport/lan_plug_proto.{h,c}`: Clean-room cloud-free wire codecs for **Tuya Local (`:6668` v3.3/3.4/3.5 `55AA`/`6699`)**, **eWeLink/Sonoff (`:8081` DIY plaintext & LAN v2 AES-CBC)**, **OpenBeken/Tasmota (`:80`)**, and **Shelly Gen2/3/4 (`:80` RPC)**, CRC-32 NVS blob, secret-redacted JSON (`has_key` only), and unified `0xFF01..0xFF08` virtual shorts for `edge_rules`.
  - `40_transport/aws_iot_proto.{h,c}`: Silicon eFuse MAC unique hardware identity (`S3-XXXXXXXXXXXX` AWS Thing Name + `gw-xxxxxxxxxxxx` zero-DNS mDNS hostname), AWS IoT Shadow reported/delta & remote command dispatch.
  - `40_transport/ble_setup_proto.{h,c}`: Direct BLE 5.0 Setup GATT (`Hub-GW-<MAC4>`, UUID `e5000001-5333-4832-a5a5-487562536574`) pipe command parser (`wifi`, `aws`, `permit-join`, `lan-scan`, `lan-plug-add`, `status`) and info JSON formatter.
- **ESP32-S3 Drivers, Locked Zero-Time-Slicing Architecture & Persistent NVS Wi-Fi (`firmware/zigbee_gateway/`):**
  - Added `lan_plug_client.{h,c}` (hardware `mbedtls` AES/HMAC + UDP `6666/6667` & mDNS `_ewelink`/`_shelly` scan + NVS persistence), `aws_iot_client.{h,c}` (`esp-mqtt` TLS `:8883`/`:443` ALPN), and `ble_setup_gatt.{h,c}` (NimBLE peripheral-only).
  - Upgraded `exo_gw_wifi_connect()` to `WIFI_STORAGE_FLASH` with non-blocking boot auto-reconnect from NVS + `wifi-clear` CLI so Wi-Fi credentials transferred over Direct BLE survive reboot while `ESP32-H2` remains **100% dedicated Zigbee 3.0** (zero time-slicing).
  - Added USB2 TLVs `0x22..0x27`, REST `/api/v1/{lan-plugs,lan-plugs/scan,aws,ble}`, and architecture doc [`docs/architecture/WIFI-SMART-PLUG-LOCAL.md`](docs/architecture/WIFI-SMART-PLUG-LOCAL.md).
- **Verification & Live `COM12` Proof (`v0.6.0` flashed without erase via USB2):**
  - `python3 tools/run_checks.py`: **ALL PASSED (`36` OSI files, `17 .c` + `19 .h` strict C89, `40/40` mutants killed, `0` survivors, `ESP32_HOST x.y=0.6` matched)**.
  - `idf.py build`: `exo_zigbee_gateway.bin` = **`0x17ce20` B (40% free)** with NimBLE + AWS MQTT + LAN Plugs + Zigbee + W5500 + NVS Wi-Fi.
  - Live `COM12` (`S3-7C4FAD82F490`, `boot=#9`, `upgrades=4`): `fw=0.6.0`, `adv_name="Hub-GW-F490"`, `ble_adv=true`, `mdns_host="gw-7c4fad82f490.local"`, `zb_pan="0x6C4D"`, `zb_ch=13`, live Tuya v3.4 (`0xFF01`) + eWeLink (`0xFF02`) NVS add & Fall Alert rule fire (`fire_count=1`, zero secret leak), `wifi-clear` → `ESP_OK`, and `0` CRC errors / `0` seq gaps.
