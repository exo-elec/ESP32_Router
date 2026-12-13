# EFR32 Hardware-in-the-Loop (HIL) Test Platform (`ESP32_Router`, `dev/S3H2`)

Besides serving as our production LAN/Wi-Fi gateway, `ESP32_Router` is engineered to act as a **repeatable, automated test fixture for `EFR32_Zigbee`** during Phase 4 physical board bring-up and regression sweeps.

---

## 1. Test Bench Topologies

| Bench Mode | Physical Wiring | What It Validates on `EFR32_Zigbee` |
|---|---|---|
| **Wireless RF Mode (0 wires to EFR32)** | ESP32-S3 `USB2` → PC, Sub-Ethernet RJ45 → LAN switch, EFR32 powered independently | Zigbee 3.0 network formation, `EFR32` steering/join latency, LQI/RSSI link margin, ZCL EP1–EP6 report completeness, IAS Zone `0x0500` enrollment & fall-alert delivery, 65 s link-loss fail-closed safety, end-to-end `EFR32_Flutter` WebSocket streaming |
| **Full HIL Mode (+3 bench wires on J4)** | Add `J4 Pin 24 (GPIO43 TX)` → `EFR32 PB03`, `J4 Pin 23 (GPIO44 RX)` ← `EFR32 PB02`, `GND` ↔ `GND` (optional `GPIO14` → `EFR_NRST`) | Cross-checks wireless ZCL telemetry against wired `sync_proto` v2 (`0x01 VITALS`, `0x04 ZIGBEE_STAT`), runs `host_frame` v1 `PING` / `GET_VERSION` round-trips, verifies Stream 2 `FLASH ZONE` commands, and checks CRC/sequence-gap counts |

---

## 2. Automated Acceptance Gates (`70_application/75_core/efr32_test_harness.{h,c}`)

Each test run (`test-start` via USB2 console or `POST /api/v1/test/start`) resets deterministic counters and evaluates 7 concrete pass/fail criteria:

| Gate ID | Name | Default Pass Threshold | Metric Tracked |
|---|---|---|---|
| **G1** | `zb_join` | Joined within `<= 30,000 ms` of permit-join open | `join_latency_ms`, `efr32_short_addr`, `lqi_min`, `rssi_min_dbm` |
| **G2** | `zcl_coverage` | All 6 endpoints (`EP1..EP6`, mask `0x3F`) observed | `ep_seen_mask` (bit `0..5` for `EP1..EP6`) |
| **G3** | `zcl_cadence` | `>= 5` valid ZCL reports, zero decode errors | `zcl_reports_ok`, `zcl_decode_errors` |
| **G4** | `ias_safety` | IAS Zone enrolled & notification received within `<= 2,500 ms` of trigger (when safety test enabled) | `ias_enrolled`, `ias_notif_count`, `ias_latency_ms` |
| **G5** | `rf_margin` | Minimum observed `LQI >= 100` and `RSSI >= -80 dBm` | `lqi_min`, `lqi_last`, `rssi_min_dbm`, `rssi_last_dbm` |
| **G6** | `uart_parity` *(optional HIL)* | `>= 1` `host_frame` `PING` + `GET_VERSION` OK, `0` CRC errors, `0` seq gaps | `uart_sync_ok`, `uart_hf_ok`, `uart_crc_errors`, `uart_seq_gaps` |
| **G7** | `ws_delivery` | `>= 1` `EFR32_Flutter` WebSocket frame transmitted with `0` JSON format errors | `ws_tx_frames`, `ws_format_errors` |

---

## 3. Control Interfaces (USB2 Console + HTTP REST)

### 3.1 USB2 (`USB-Serial-JTAG`) Interactive Console Commands
- `status` — prints Ethernet/Wi-Fi IP, Zigbee PAN ID / channel / short addr, RCP version, EFR32 last snapshot, LQI/RSSI.
- `permit-join [sec]` — opens Zigbee 3.0 network steering (`default 180 s`) and arms `G1` join latency timer.
- `test-start [hil|rf]` — starts a fresh `efr32_test_harness_t` run in wireless-only (`rf`) or wired+wireless (`hil`) mode.
- `test-report` — prints compact JSON verdict from `efr32_test_harness_format_json()`.
- `efr-ping` — sends one `host_frame` v1 `0x01 PING` frame on J4 UART0 (`GPIO43/44`).
- `efr-version` — sends one `host_frame` v1 `0x02 GET_VERSION` frame on J4 UART0.

### 3.2 HTTP REST API (Port `8765`, Same Server as WebSocket `/vitals`)
- `GET /api/v1/status` — gateway identity (`fw_version`, `board`, `netif`, `zigbee_pan_id`, `zigbee_channel`, `efr32_online`).
- `GET /api/v1/test/report` — deterministic JSON output of `efr32_test_harness_format_json()` for automated CI/bench scripts in `EFR32_HOST`.
- `POST /api/v1/permit-join` — opens Zigbee permit-join window (`180 s`) and arms join timer.
- `POST /api/v1/test/start` — resets and starts a fresh HIL/RF test run.
- `WS /vitals` — live telemetry stream (`VitalsReading.fromJson()`) + bidirectional `flash_zone.*` / `ir.*` / `plug.*` control for `EFR32_Flutter`.
