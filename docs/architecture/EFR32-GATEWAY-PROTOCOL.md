# EFR32 Gateway Protocol Specification (`ZCL`, `WebSocket`, `UART`, `Matter 1.5`)

This specification locks the exact wire contracts between `EFR32_Zigbee` (`dev/B520`), `ESP32_Router` (`dev/S3H2`), `EFR32_Flutter` (`dev/B520`), and `EFR32_HOST` (`dev/B520`).

---

## 1. Zigbee 3.0 ZCL Contract (`EFR32_Zigbee` → `exo_zigbee_gateway`)

`EFR32_Zigbee` runs as a **Zigbee 3.0 Router** (`SLI_ZIGBEE_NETWORK_DEVICE_TYPE_ROUTER`) and publishes 6 standard ZCL endpoints (`app.c` lines 69–82 & `tier2_fusion.h` lines 115–118). `exo_zigbee_gateway` acts as the **Zigbee 3.0 Coordinator + IAS Zone CIE** (endpoint `10`, registering client clusters for `0x0406`, `0x000C`, `0x0012`, `0x0500`):

| EFR32 Src EP | ZCL Cluster ID | Attribute / Command | ZCL Data Type | Semantics in `30_network/zcl_efr32.c` |
|---:|---|---|---|---|
| **EP 1** | `0x0406` Occupancy Sensing | Attr `0x0000` (`Occupancy`) | `bitmap8` (bit 0) | `occupied` (`1` = occupied, `0` = unoccupied) |
| **EP 1** | `0x000C` Analog Input | Attr `0x0055` (`PresentValue`) | `single` (`float32`) | `heart_rate_bpm` (stored as `0.1 BPM` fixed-point; coerced to `0` if unoccupied or non-finite) |
| **EP 2** | `0x000C` Analog Input | Attr `0x0055` (`PresentValue`) | `single` (`float32`) | `respiration_rate_rpm` (stored as `0.1 RPM`; coerced to `0` if unoccupied or non-finite) |
| **EP 3** | `0x000C` Analog Input | Attr `0x0055` (`PresentValue`) | `single` (`float32`) | `signal_quality` (`0..100 %`, clamped) |
| **EP 4** | `0x0012` Multistate Input | Attr `0x0055` (`PresentValue`) | `uint16` | `vital_state` (`0=Unknown, 1=Awake, 2=Restless, 3=Light, 4=Deep, 5=REM`) |
| **EP 5** | `0x0500` IAS Zone | Attr `0x0002` (`ZoneStatus`) & Cmd `0x00` (`ZoneStatusChangeNotification`) | `bitmap16` | Bit `0` (`0x0001`) = `fall_alert`; Bit `1` (`0x0002`) = `bed_exit`; Bit `6` (`0x0040`) = `radar_trouble` |
| **EP 6** | `0x0012` Multistate Input | Attr `0x0055` (`PresentValue`) | `uint16` | `awake_member` (`0=None, 1=Away, 2=Resting, 3=Quiet, 4=Active, 5=Exercise`) |

### Mandatory Fail-Closed Safety Rules (Parity With `EFR32_Zigbee` & `EFR32_Flutter`)

1. **Unknown stays Unknown:** Whenever `occupied == 0` OR `signal_quality < 25`, `zcl_efr32_snapshot()` coerces `vital_state = VITAL_STATE_UNKNOWN (0)`, `state_confidence = 0`, and when unoccupied sets `hr_bpm_x10 = 0`, `rr_rpm_x10 = 0`, `fall_alert = 0`, `bed_exit = 0`, `awake_member = AWAKE_MEMBER_AWAY (1)`.
2. **65-Second Link Expiry:** Matching `EFR32_Zigbee` `CMD1`/`CMA1` fail-safe timeout (`65,000 ms`), if no valid ZCL report or wired `sync_proto` frame arrives from the EFR32 for `>= 65,000 ms`, `zcl_efr32_tick(ctx, now_ms)` marks `link_stale = 1` and forces `occupied = 0`, `vital_state = UNKNOWN`, `fall_alert = 0`, `bed_exit = 0`, and raises `radar_trouble = 1` so stale vital signs or ghost fall alerts are never re-broadcast to `EFR32_Flutter`.
3. **IAS Zone CIE Auto-Enrollment:** When `EFR32_Zigbee` EP5 sends `EZB_ZCL_CORE_IAS_ZONE_ENROLL_CB_ID`, the gateway replies immediately with `EZB_ZCL_IAS_ZONE_ENROLL_RESPONSE_CODE_SUCCESS` (`zone_id = 1`) via `ezb_zcl_ias_zone_enroll_cmd_resp()` so unsolicited `< 2 s` `ZoneStatusChangeNotification` fall alerts flow without manual polling.

---

## 2. LAN WebSocket Telemetry & Control Contract (`exo_zigbee_gateway` ↔ `EFR32_Flutter`)

Matches `EFR32_Flutter/lib/services/zigbee_vitals_service.dart`, `lib/models/vitals_reading.dart`, and `EFR32_HOST/tools/vitals_ws_bridge.py`:

- **Endpoint:** `ws://<gateway-ip>:8765/vitals` (RFC-6455 over ESP-IDF `esp_http_server` with `CONFIG_HTTPD_WS_SUPPORT=y`).
- **Gateway → Client Text Frames (JSON matching `VitalsReading.fromJson()`):**
  ```json
  {
    "occupied": true,
    "heart_rate_bpm": 64.5,
    "respiration_rate_rpm": 14.0,
    "signal_quality": 90,
    "vital_state": "LIGHT",
    "state_confidence": 86,
    "ddisp_um": 190.0,
    "branch": "dev/air",
    "timestamp_ms": 125456,
    "awake_member": "None",
    "fall_alert": false,
    "bed_exit": false,
    "fan_3d_vetoed": false,
    "radar_sleeping": false,
    "radome_blocked": false,
    "lqi": 248,
    "rssi_dbm": -42,
    "link_stale": false
  }
  ```
- **Gateway → Client Binary Frames (optional binary mode):** Exact 32-byte `efr32_sync_proto` v2 `MSG_VITALS (0x01)` frames (`0xCA 0x5E ... CRC-16/CCITT-FALSE`), accepted natively by `ZigbeeVitalsService.ingestBleVitalsFrame()`.
- **Client → Gateway Control Commands (bidirectional JSON):**
  - `{"cmd":"flash_zone.push","room_id":"...","seq":1,"zones":[...]}` → validates `room_id` non-empty and `<= 12` zones, stores/forwards over bench UART Stream 2 (`FLASH ZONE ...`) when wired, replies `{"type":"flash_zone.ack","ok":true,"room_id":"...","zone_count":N,"seq":1}`.
  - `{"cmd":"flash_zone.pull","room_id":"..."}` → replies `{"type":"flash_zone.state","room_id":"...","preset_id":0,"width_cm":400,"depth_cm":500,"mount_x_cm":0,"room_flags":0,"zones":[...]}`.
  - `{"cmd":"ir.<action>","device_id":"..."|"target":"..."}`, `{"cmd":"plug.<action>","device_id":"..."}`, and `room.*` / `hub.*` / `home.*` / `automation.*` / `device.*` / `hvac.*` / `activity.*` → replies `{"type":"hub_cmd.ack","ok":true,"cmd":"...","device_id":"..."}`.

---

## 3. USB2 Multiplexed Host Protocol (`ESP32_Router` ↔ `ESP32_HOST`) & J4 HIL Bridge

### 3.1 USB2 Dual-Mode Protocol (`20_datalink/usb_host_link.{h,c}`)
Reuses canonical byte-identical `00_common/host_frame.{h,c}` (`0xA5 0x5A`, version `1`, IEEE CRC-32, Streams `1..5`) over ESP32-S3 native `USB-Serial-JTAG` (`USB2`):
- **Auto-Detect Zero-Breakage Coexistence:** Boots in clean human-readable ASCII `exo-gw>` console mode (zero escape-sequence noise). Upon receiving any valid CRC-32 `0xA5 0x5A` frame (e.g., `0x01 PING` from `ESP32_HOST`), automatically engages Framed Mode, redirects `esp_log_set_vprintf()` to Stream 5 (`HOST_STREAM_LOG`, drop-oldest), and enforces strict non-blocking TX priority:
  1. **Stream 4 (`CONTROL`):** Binary TLV RPC — shared `0x01 PING`, `0x02 GET_VERSION` (`esp32_fw\0rcp_h2_fw\0wire_ver|board_id|fw_packed`), `0x03 SET_RELAY_MASK`, plus Router TLVs `0x10 GET_INFO`, `0x11 GET_DIAG`, `0x12 CLEAR_DTC`, `0x13 GET_DEBUG`, `0x14 SYNC_UTC`, `0x15 PERMIT_JOIN`, `0x16 TEST_START`, `0x17 TEST_REPORT`, `0x18 WIFI_CONNECT`, `0x19 CLEAN_REBOOT` (post-TX atomic reboot), `0x1A GET_NET`, `0x1B GET_ZCL`, `0x1F EXIT_FRAMED` (post-TX restore to ASCII CLI).
  2. **Stream 2 (`CLI`):** CRC-protected bidirectional `exo-gw>` CLI tunnel.
  3. **Stream 1 (`RELAY`, drop-oldest):** Live 32-byte `sync_proto` v2 (`0xCA 0x5E`) vitals frames synthesized from Zigbee ZCL EP1–EP6 updates.
  4. **Stream 3 (`TELEMETRY`, latest-wins):** 1 Hz compact JSON status (`gw_debug_monitor_t` + Zigbee PAN/ch/nodes/LQI/RSSI + EFR32 vitals + Eth/Wi-Fi + heap + DTC MIL/masks).
  5. **Stream 5 (`LOG`, drop-oldest):** Redirected ESP-IDF log lines (never interleaves with binary frames or blocks tasks).

### 3.2 Optional Wired J4 Bench Bridge (`EFR32` ↔ `ESP32-S3` UART0 `GPIO43/44`)

When wired per [`docs/hardware/PINS.md`](../hardware/PINS.md) Section 5 (`460800 8N1`), the gateway runs both canonical `EFR32_Zigbee` streaming decoders side by side (zero modification to `EFR32_Zigbee`):
- **`00_common/sync_proto.{h,c}` (`0xCA 0x5E`, 32 B, CRC-16/CCITT-FALSE):** Ingests `0x01 VITALS`, `0x02 EPOCH30`, and `0x04 ZIGBEE_STAT` frames directly from `EFR32` VCOM, verifying `EFR32`'s reported PAN ID / channel / join flag against the ESP32 Zigbee Coordinator's live view!
- **`00_common/host_frame.{h,c}` (`0xA5 0x5A`, IEEE CRC-32, Streams 1..5):** Sends `0x01 PING` and `0x02 GET_VERSION` control frames (Stream 4) and monitors Stream 3 JSON telemetry + Stream 2 `FLASH ZONE` CLI replies for closed-loop bench testing via `20_datalink/efr32_uart_mux.{h,c}`.

---

## 4. Compatibility Audit (`IWR6843 + EFR32_Zigbee` ↔ `ESP32_Router` ↔ `EFR32_Flutter`)

Audited directly against `EFR32_Zigbee/config/zcl/zcl_config.zap`, `EFR32_Zigbee/app.c`, `EFR32_Zigbee/EFR32_Zigbee.slcp`, and `EFR32_Flutter/lib/models/vitals_reading.dart`:

| Feature Group | Current Status Over Zigbee | Gap / Root Cause | Action Needed |
|---|---|---|---|
| **Core Vitals & Sleep (EP1–EP4, EP6):** Occupancy, HR, RR, Quality, Sleep State, Awake Stage | **Compatible now** | `EFR32_Zigbee/config/zcl/zcl_config.zap` ships with `reporting: []` (0 default reporting entries). | **Solved on `ESP32_Router`:** `interview_joined_efr32()` automatically sends 7 ZDO `Bind_req` + 7 ZCL `Configure Reporting` (`max=30 s < 65 s` guard) on `DEVICE_ANNCE`. |
| **Fall / Bed-Exit / Radar-Trouble (EP5 IAS Zone `0x0500`)** | **Fallback works now; native CIE enroll needs ZAP edit** | `zcl_config.zap` EP5 has `0x0002` (`zone status`, reportable) but is **missing mandatory `0x0010` (`IAS_CIE_Address`), `0x0011` (`Zone_ID`), and `ZoneStatusChangeNotification`/`ZoneEnrollResponse` commands**. | 1) Immediate fallback active via `Configure Reporting` on `0x0500/0x0002` (`min=0 s`).<br>2) Add `0x0010`, `0x0011`, and IAS commands to `EFR32_Zigbee/config/zcl/zcl_config.zap` + regenerate ZAP so `sl_zigbee_af_ias_zone_server_update_zone_status()` delivers native sub-2 s CIE notifications. |
| **3rd-Party Zigbee Smart Plugs (`plug.*`)** | **Coordinator ready** | `ESP32_Router` EP10 already registers `On/Off (0x0006)` client; plug device-table mapping needed when pairing specific plugs. | Add paired-plug short-addr table & `0x0006` / `0x0B04` command dispatch in `firmware/zigbee_gateway`. |
| **Extended Radar Telemetry:** 4D `posture`, 2D `(tx, ty, active_zone_type)`, 4-person `co_sleepers[]`, HRV (`RMSSD/SDNN`), `resp_pause_flag`, `hvac_pmv_band`, `fan_3d_vetoed`, `radome_blocked`, `ddisp_um` | **BLE / Wired UART only (not on ZCL today)** | Standard ZCL EP1–EP6 have no standard cluster attributes for 4D radar point-cloud posture, 4-person co-sleep, HRV, or room coordinates. | Add **1 Manufacturer-Specific ZCL Cluster `0xFC00`** (mfg code `0x1049`, already configured in `zcl_config.zap`) on EP1 in both `EFR32_Zigbee` and `ESP32_Router`, packing compact binary payloads (`<= 64 B` unfragmented APS). |
| **Bidirectional Control Over Zigbee:** `flash_zone.push/pull` (1–12 room zones), 128 B `vital_params_store_t` OTA tuning, `ir.*` remote blaster (`EFR32 PD02 IR_TX`) | **BLE / Wired UART only (not on ZCL today)** | Currently carried over BLE GATT (`ble_gatt_vitals`) or wired `host_frame` Stream 2/4 (`zone_cli`), not ZCL. | Route as client→server commands on the same `0xFC00` cluster (`0x01=ZONE_CMD`, `0x02=PARAMS_CHUNK`, `0x03=IR_TX`, `0x04=TELEMETRY_EXT`) — reuses existing `zone_cli`, `vital_params`, and `sync_proto` parsers with zero duplication. |

---

## 5. Phase 2 — OpenThread Border Router & Matter 1.5 Readiness

Once `EFR32MG26` adds Matter-over-Thread firmware (`SiliconLabs/matter` / Simplicity SDK Matter):
1. Flash `firmware/thread_br/` onto ESP32-S3 (`USB2`). The same ESP32-H2 `ot_rcp` image boots Thread 1.4 automatically over W5500 Ethernet with SRP, mDNS, NAT64, TREL, and the Espressif Web GUI (`http://esp-ot-br.local`).
2. For full Matter 1.5 Border Router Management cluster support (`ThreadBorderRouterManagement` `SetActiveDatasetRequest` via `chip-tool`), build `TexasInstruments/matter` `matter-v1.5-ti/examples/thread-br-app/esp32` (or `espressif/esp-matter` `examples/thread_border_router`) using the exact verified `ESP32-S3` + `ESP32-H2` pinout and 4 MB/8 MB flash constraints documented in [`docs/hardware/PINS.md`](../hardware/PINS.md) and [`docs/hardware/SCHEMATICS.md`](../hardware/SCHEMATICS.md).
3. Note on Matter 1.5 feature parity: Standard Matter 1.5 covers Occupancy and basic alarms natively, so EXO's Sleep Stage, 4D Posture, 4-person Co-Sleep, and Room Zones will still require a vendor-specific Matter cluster (or a Matter Bridge running on `ESP32_Router` that exposes standard Occupancy/Alarm to Apple Home / Google Home while keeping full telemetry on `ws://<gateway>:8765/vitals`).
