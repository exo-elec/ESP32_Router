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
  - `{"cmd":"ir.<action>","device_id":"..."}` / `{"cmd":"plug.<action>","device_id":"..."}` → logs/dispatches command, replies `{"type":"hub_cmd.ack","ok":true,"cmd":"...","device_id":"..."}`.

---

## 3. Optional Wired J4 Bench Bridge (`EFR32` ↔ `ESP32-S3` UART0 `GPIO43/44`)

When wired per [`docs/hardware/PINS.md`](../hardware/PINS.md) Section 5 (`460800 8N1`), the gateway runs both canonical `EFR32_Zigbee` streaming decoders side by side (zero modification to `EFR32_Zigbee`):
- **`00_common/sync_proto.{h,c}` (`0xCA 0x5E`, 32 B, CRC-16/CCITT-FALSE):** Ingests `0x01 VITALS`, `0x02 EPOCH30`, and `0x04 ZIGBEE_STAT` frames directly from `EFR32` VCOM, verifying `EFR32`'s reported PAN ID / channel / join flag against the ESP32 Zigbee Coordinator's live view!
- **`00_common/host_frame.{h,c}` (`0xA5 0x5A`, IEEE CRC-32, Streams 1..5):** Sends `0x01 PING` and `0x02 GET_VERSION` control frames (Stream 4) and monitors Stream 3 JSON telemetry + Stream 2 `FLASH ZONE` CLI replies for closed-loop bench testing via `20_datalink/efr32_uart_mux.{h,c}`.

---

## 4. Phase 2 — OpenThread Border Router & Matter 1.5 Readiness

Once `EFR32MG26` adds Matter-over-Thread firmware (`SiliconLabs/matter` / Simplicity SDK Matter):
1. Flash `firmware/thread_br/` onto ESP32-S3 (`USB2`). The same ESP32-H2 `ot_rcp` image boots Thread 1.4 automatically over W5500 Ethernet with SRP, mDNS, NAT64, TREL, and the Espressif Web GUI (`http://esp-ot-br.local`).
2. For full Matter 1.5 Border Router Management cluster support (`ThreadBorderRouterManagement` `SetActiveDatasetRequest` via `chip-tool`), build `TexasInstruments/matter` `matter-v1.5-ti/examples/thread-br-app/esp32` (or `espressif/esp-matter` `examples/thread_border_router`) using the exact verified `ESP32-S3` + `ESP32-H2` pinout and 4 MB/8 MB flash constraints documented in [`docs/hardware/PINS.md`](../hardware/PINS.md) and [`docs/hardware/SCHEMATICS.md`](../hardware/SCHEMATICS.md).
