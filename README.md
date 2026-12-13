<div align="center" style="text-align: center;">

<h1>ESP32_Router 🛰️ · Dual-Chip Zigbee 3.0 &amp; Thread Gateway (`dev/S3H2`)</h1>

<p><b>Espressif ESP Thread Border Router / Zigbee Gateway V1.2 (ESP32-S3-WROOM-1 + ESP32-H2-MINI-1 + W5500 Sub-Ethernet LAN): official Zigbee 3.0 Coordinator &amp; OpenThread Border Router stack, strict-C89 OSI 7-layer core, EXO <code>0xFC00</code> &amp; <code>EFR32_Flutter</code> WebSocket bridge, real-time S3→H2 status LEDs, and 7-gate EFR32 HIL test platform.</b></p>

<h3>
  <a href="#dual-esp">Dual-ESP Flow</a> ·
  <a href="#software-separation">Software Separation</a> ·
  <a href="#features">Features</a> ·
  <a href="#hardware">Hardware &amp; LEDs/LAN</a> ·
  <a href="#build-flash">Build &amp; Flash</a> ·
  <a href="#docs">Docs</a>
</h3>

[![Branch](https://img.shields.io/badge/Branch-dev%2FS3H2-blue)](https://github.com/exo-elec/ESP32_Router/tree/dev/S3H2)
[![Version](https://img.shields.io/badge/Version-v0.5.0%20(x.y%3D0.5)-28734f)](CHANGELOG.md)
[![Hardware](https://img.shields.io/badge/Hardware-V1.2%20(S3%2BH2%2BW5500)-green)](docs/hardware/BSP-V1.2.md)
[![Bench](https://img.shields.io/badge/Live%20Board-COM12%20USB2%20Verified-brightgreen)](docs/HANDOFF.md)

</div>

------

> **2026-12-13 (`v0.5.0`, live-verified on physical V1.2 board `COM12`):**
> - **Host gate (`python3 tools/run_checks.py`):** PASS — `check_pinmux` (20 header + 20 `sdkconfig` pins), `check_layers` (`30` OSI files / `33` strictly upward includes), `check_c89` (`14` `.c` + `16` standalone `.h`), `check_configs` (`9/9` byte-identical files with `EFR32_Zigbee`, `ESP32_HOST x.y=0.5` locked), `3` golden wire vectors, `EFR32_Flutter` `VitalsReading.fromJson()` contract, and **`32/32` mutants killed (`0` survivors)**.
> - **Real ESP-IDF `v5.5.5` dual-chip builds:** `firmware/rcp_h2/build/esp_ot_rcp.bin` (`0x338c0` B, 80% free, with `D10/D11` LED mirror) packed automatically into `firmware/zigbee_gateway/build/exo_zigbee_gateway.bin` (`0x12e2e0` B, 53% free) + `rcp_fw.bin`.
> - **Physical V1.2 board (`COM12`, `S3-7C4FAD82F490`, single USB2 cable):** Flashed `v0.5.0` without erase (`upgrades=3`, `boot=#7`); verified live Zigbee 3.0 Coordinator mesh roster (`IEEE 1051dbfffe672ac9`, `PAN=0x6C4D`, `ch=13`), ZDO `Mgmt_Lqi_req` repeater/neighbor scan (`mesh-scan`), offline-capable local edge rule execution (`FALL_ALERT → Smart Plug ON` fired live on silicon, `379 µs` ZCL→WS pipeline latency), 8-client WS Ping/Pong RTT + zero-conf mDNS `zigbee-gw.local` (`_zigbee-gw._tcp`), blinking `D10` Green + `D11` Blue LEDs, `W5500` `20 MHz` SPI2 + `ETH_EVENT`, and `0.34 s` zero-click `ESP32_HOST v0.5.0` auto-connect (`0` CRC errors / `0` seq gaps).
> - **Simultaneous Zigbee + Matter:** Official [`espressif/esp-matter/examples/bridge_apps/zigbee_bridge`](https://github.com/espressif/esp-matter/tree/main/examples/bridge_apps/zigbee_bridge) scaffold added at [`firmware/matter_zigbee_bridge/`](firmware/matter_zigbee_bridge/README.md) (`8 MB` Flash + `2 MB` PSRAM, Matter over W5500 Ethernet + dedicated Zigbee 3.0 on `ESP32-H2`; see [`docs/architecture/SIMULTANEOUS-ZIGBEE-MATTER.md`](docs/architecture/SIMULTANEOUS-ZIGBEE-MATTER.md)). Live RJ45 DHCP test, over-the-air physical `EFR32_Zigbee` join, and `esp-matter` SDK compile remain pending next steps. Upstream `main` stays untouched at `espressif/esp-thread-br` (`14fee1d`).

<a id="using"></a>

Using ESP32_Router
------

1. **Main Board:** Espressif **ESP Thread Border Router / Zigbee Gateway V1.2** (`ESP32-S3-WROOM-1-M0N4R2` 4 MB Flash + 2 MB PSRAM host, or V1.3 8 MB `N8R2`, paired with on-board `ESP32-H2-MINI-1` IEEE 802.15.4 radio).
2. **LAN Daughter Board:** Espressif **Sub-Ethernet V1.0** (`Wiznet W5500` on `SPI2` `20 MHz`, mounted squarely on `J4` with all 3 `J5 PMODE` DIP switches **OFF** for auto-negotiation).
3. **Sensor Node:** [`EFR32_Zigbee`](https://github.com/exo-elec/EFR32_Zigbee) (`dev/B520`, Silicon Labs `EFR32MG26B520` + TI `IWR6843AOP` 60 GHz radar) over IEEE 802.15.4 Zigbee 3.0 (`EP1..EP6` + `0xFC00`), plus optional 3-wire `J4 UART0` HIL bench hookup.
4. **Desktop Console & Flasher:** [`ESP32_HOST`](https://github.com/exo-elec/ESP32_HOST) (`dev/S3H2`, matching `x.y = 0.5` protocol parity — PySide6 GUI with zero-click USB2 auto-connect, standalone `Windows/ESP32_HOST.exe`, and zero-dep CLI).
5. **Toolchain:** ESP-IDF `v5.5.5` / `v5.5.6` (`esp32s3,esp32h2`), plus Python 3 + GCC for `python3 tools/run_checks.py`.

<a id="dual-esp"></a>

🔀 How the Two ESPs Work Together (Hardware &amp; Runtime Flow)
------

The V1.2 board separates **heavy networking, Zigbee/Thread intelligence, WebSocket/REST, NVS, and USB2 host debugging** onto **`ESP32-S3`** while dedicating **`ESP32-H2`** exclusively as a **real-time IEEE 802.15.4 Radio Co-Processor (RCP)** + **physical LED output driver** (because `D10` Green and `D11` Blue are hardwired to `ESP32-H2`, not `ESP32-S3`):

```mermaid
flowchart LR
    subgraph SENSORS["2.4 GHz IEEE 802.15.4 RF &amp; HIL Bench"]
        EFR["EFR32_Zigbee (dev/B520)<br/>IWR6843AOP + EFR32MG26<br/>ZCL EP1..EP6 + 0xFC00"]
        PLUG["Zigbee 3.0 Smart Plugs<br/>ZCL On/Off 0x0006"]
    end

    subgraph H2["ESP32-H2-MINI-1 (firmware/rcp_h2 — Radio Co-Processor)"]
        PHY802["802.15.4 Radio PHY/MAC<br/>OpenThread Spinel RCP<br/>(OPENTHREAD_NCP_VENDOR_HOOK=y)"]
        LEDMIR["exo_h2_led_mirror_task<br/>2x Boot POST + 25 ms Mirror"]
        D10["D10 Green LED<br/>H2_GPIO22 (active-low)"]
        D11["D11 Blue LED<br/>H2_GPIO25 (active-low)"]
        LEDMIR --> D10
        LEDMIR --> D11
    end

    subgraph S3["ESP32-S3-WROOM-1 (firmware/zigbee_gateway or thread_br — Application Host)"]
        ZB["Zigbee 3.0 Coordinator / Thread BR<br/>+ AUTO_UPDATE_RCP Flasher"]
        OSI["Strict-C89 OSI Core (00_common..70_application)<br/>ZCL+0xFC00 · WS JSON · DTC · A/B NVS · HIL"]
        BIO["exo_board_io<br/>LED Pattern FSM + SW4 BOOT2"]
        USB2["USB2 Native JTAG (GPIO19/20)<br/>ASCII + host_frame v1 (Streams 1..5)"]
        SPI2["W5500 Sub-Ethernet Driver<br/>SPI2 @ 20 MHz + ETH_EVENT"]
        ZB <--> OSI
        OSI --> BIO
        OSI <--> USB2
        OSI <--> SPI2
    end

    subgraph LAN["LAN / Desktop / Mobile"]
        RJ45["RJ45 10/100 LAN (W5500)<br/>YLED=Link · GLED=Activity"]
        FLUTTER["EFR32_Flutter App<br/>ws://&lt;ip&gt;:8765/vitals + REST"]
        HOST["ESP32_HOST (GUI / EXE / CLI)<br/>COM* USB2 + LAN HTTP/WS"]
    end

    EFR <-- "Zigbee 3.0 RF" --> PHY802
    PLUG <-- "ZCL 0x0006 RF" --> PHY802
    PHY802 <-- "UART1 460800 Spinel<br/>S3 GPIO17/18 <-> H2 GPIO24/23" --> ZB
    ZB -- "Auto-Flash Control<br/>S3 GPIO7(RST)/8(BOOT) -> H2 EN/IO9" --> PHY802
    ZB <-- "4-Wire RF Coex PTA<br/>S3 GPIO10..13 <-> H2 IO2/3/5/10" --> PHY802
    BIO -- "R18: S3_GPIO6 -> H2_GPIO12 (Green)<br/>R19: S3_GPIO5 -> H2_GPIO4 (Blue)" --> LEDMIR
    SPI2 <--> RJ45
    RJ45 <--> FLUTTER
    RJ45 <--> HOST
    USB2 <--> HOST
    EFR -. "Optional J4 HIL Wire<br/>GPIO43/44 <-> PB03/PB02" .-> OSI
```

### Single-Cable USB2 Boot, Auto-RCP Update &amp; Live Data Sequence

You only need **one USB-C cable plugged into USB2** (`ESP32-S3`): `ESP32-S3` carries the compiled `ESP32-H2` image inside its `rcp_fw` SPIFFS partition and automatically flashes `ESP32-H2` whenever the RCP version changes!

```mermaid
sequenceDiagram
    participant PC as ESP32_HOST (USB2 / LAN)
    participant S3 as ESP32-S3 (Host MCU)
    participant H2 as ESP32-H2 (802.15.4 RCP)
    participant EFR as EFR32_Zigbee Sensor

    Note over PC,S3: 1. Single-Cable USB2 Flash (esp32-host flash zigbee)
    PC->>S3: Flash exo_zigbee_gateway.bin + rcp_fw.bin (packed H2 build)
    S3->>S3: Boot v0.4.0 · Load A/B NVS · Start W5500 SPI2 (20 MHz) &amp; exo_board_io
    S3->>H2: Query Spinel RCP version over UART1 (GPIO17/18 @ 460800)
    alt H2 blank or version mismatch
        S3->>H2: Pull GPIO8 (BOOT) + pulse GPIO7 (RST) → ROM Download Mode
        S3->>H2: Stream esp_ot_rcp.bin from rcp_fw SPIFFS over UART1
        S3->>H2: Release GPIO8 &amp; reboot H2 (H2 runs 2x Green+Blue POST blink)
        S3->>S3: Clean SW reboot → now S3 + H2 versions match!
    end

    Note over S3,EFR: 2. Live Zigbee 3.0 Telemetry &amp; Control Loop
    S3->>H2: Form PAN (ch 13) + Drive R18/R19 (D10 Green heartbeat, D11 Blue LAN)
    EFR->>H2: IEEE 802.15.4 ZCL EP1..EP6 + IAS 0x0500 + EXO 0xFC00
    H2->>S3: Spinel RX frame over UART1 (zero app logic on H2)
    S3->>S3: zcl_efr32 fail-closed check → ws_json_codec + 32 B sync_proto
    S3-->>PC: USB2 Stream 1 (sync_proto) + Stream 3 (1 Hz JSON) + Stream 5 (Logs)
    S3-->>PC: LAN W5500 WS /vitals (:8765) for EFR32_Flutter
    PC->>S3: USB2 Stream 4 TLV 0x1C (Smart Plug) or WS hub_cmd / led / wifi
    S3->>H2: Spinel TX ZCL On/Off 0x0006 or GPIO6/5 LED state update
```

<a id="software-separation"></a>

🧩 Software Separation (OSI 7-Layer Core vs S3 Host vs H2 Radio)
------

Every line of business logic is strictly separated from vendor SDKs and verified automatically by `tools/check_layers.py` and `tools/check_c89.py`:

```mermaid
flowchart TB
    subgraph CORE["Portable Strict-C89 OSI Core (Zero Heap · Zero ESP-IDF Headers · Host-Tested + 28/28 Mutants)"]
        L7["L7 Application: 70_application/75_core/efr32_test_harness.{h,c} (7-Gate HIL/RF Grader)"]
        L6["L6 Presentation: 60_presentation/ws_json_codec.{h,c} (EFR32_Flutter JSON + hub_cmd ACKs)"]
        L3["L3 Network: 30_network/zcl_efr32.{h,c} (ZCL EP1..6 + IAS 0x0500 + 0xFC00 Fail-Closed)"]
        L2["L2 Data Link: 20_datalink/usb_host_link.{h,c} &amp; efr32_uart_mux.{h,c} (Streams 1..5)"]
        L1["L1 PHY / BSP: 10_phy/bsp_s3h2_v12.{h,c} (V1.2 Pin/Flash/W5500 Self-Check)"]
        L0["L0 Common: 00_common/{board_pins,fw_version,dtc,debug_monitor,persist_store,sync_proto,host_frame,zcl_exo_mfg}"]
        L7 --> L6 --> L3 --> L2 --> L1 --> L0
    end

    subgraph S3FW["ESP32-S3 Thin ESP-IDF v5.5 Shells (Choose Phase 1 or Phase 2)"]
        FW1["firmware/zigbee_gateway/ (Phase 1 Now)<br/>esp-zigbee-lib 2.1.1 · W5500 ETH · WS/REST :8765<br/>exo_board_io (LEDs/SW4) · exo_persist_nvs · USB2 Mux"]
        FW2["firmware/thread_br/ (Phase 2 Matter 1.5)<br/>Forked espressif/esp-thread-br (14fee1d)<br/>OpenThread BR + IPv6/NAT64 + Web GUI + W5500"]
    end

    subgraph H2FW["ESP32-H2 Dedicated Radio Firmware (Shared Identical Binary!)"]
        RCP["firmware/rcp_h2/ (esp32h2)<br/>Official ESP-IDF ot_rcp (OPENTHREAD_NCP_VENDOR_HOOK=y)<br/>+ 45-line exo_h2_led_mirror_task (H2_GPIO12/4 → D10/D11)<br/>ZERO Zigbee/Thread/HTTP/App code on H2!"]
    end

    FW1 --> CORE
    FW2 --> CORE
    FW1 -. "Packs rcp_fw.bin &amp;<br/>AUTO_UPDATE_RCP" .-> RCP
    FW2 -. "Packs rcp_fw.bin &amp;<br/>AUTO_UPDATE_RCP" .-> RCP
```

| Domain | Runs On | Responsibility | Never Contains |
|---|---|---|---|
| **`00_common/`..`70_application/`** | Host GCC tests &amp; `ESP32-S3` | Wire codecs (`9/9` byte-identical with `EFR32_Zigbee`), fail-closed ZCL/0xFC00 aggregator, WS JSON, DTC/NVS persistence, debug monitor, 7-gate HIL grader | `esp_*`, FreeRTOS, `malloc()`, SDK leaks |
| **`firmware/zigbee_gateway/`** | `ESP32-S3` | Official `esp-zigbee-lib` Coordinator, ZDO auto-bind, IAS CIE, Smart Plug `0x0006`, W5500 SPI2 `ETH_EVENT`, WS/REST `:8765`, USB2 `host_frame`, `exo_board_io` LED/button FSM | Direct 802.15.4 radio PHY registers |
| **`firmware/thread_br/`** | `ESP32-S3` | Official forked `esp-thread-br` (`14fee1d`) Thread 1.4 Border Router + Web GUI + W5500 IPv6 forwarding (Phase 2 Matter 1.5) | Zigbee ZCL application code |
| **`firmware/rcp_h2/`** | `ESP32-H2` | Pure IEEE 802.15.4 Spinel radio (`OPENTHREAD_NCP_VENDOR_HOOK=y` works for BOTH Zigbee &amp; Thread) + 25 ms `D10/D11` LED mirror | Wi-Fi, Ethernet, ZCL, HTTP, NVS app data |

<a id="features"></a>

🌟 Highlight Features
------

- **Apple-TV / Community Production Gateway Features (`v0.5.0`, `30_network/zb_mesh_registry.{h,c}`, `70_application/75_core/edge_rules.{h,c}`):**
  - **16-Device Mesh Roster &amp; Repeater LQI Topology:** Live ZDO `Mgmt_Lqi_req` neighbor/repeater map (`mesh-scan`), continuous ZCL Basic Read RF RTT ping (`rf-ping`), 8-client WebSocket with 15 s RFC-6455 Ping/Pong LAN RTT + dead-socket eviction, `379 µs` ZCL→WS pipeline latency tracking, and zero-conf Bonjour mDNS discovery (`zigbee-gw.local`, `_zigbee-gw._tcp`).
  - **Offline-Capable Local Edge Automation Rules:** Up to 8 deterministic rules evaluated directly on `ESP32-S3` in `< 50 µs` (`FALL_ALERT / BED_EXIT / OCCUPIED / VACANT / SLEEP_DEEP / WAKE_UP → Zigbee Smart Plug On/Off` in `< 20 ms`, per-rule cooldown, fail-closed on stale link — works even with Wi-Fi/internet offline).
  - **Simultaneous Zigbee 3.0 + Matter 1.4/1.5 Bridge Architecture:** Official [`espressif/esp-matter/examples/bridge_apps/zigbee_bridge`](https://github.com/espressif/esp-matter/tree/main/examples/bridge_apps/zigbee_bridge) scaffold (`firmware/matter_zigbee_bridge/`, `8 MB` Flash + `2 MB` PSRAM) keeps `ESP32-H2` 100% dedicated to Zigbee while exposing bridged devices over W5500 Ethernet to Apple Home / Apple TV / Google Home ([`docs/architecture/SIMULTANEOUS-ZIGBEE-MATTER.md`](docs/architecture/SIMULTANEOUS-ZIGBEE-MATTER.md)).
- **Full 2nd-Gen EXO Vendor Cluster `0xFC00` (mfg `0x1049`, EP1) &amp; Smart Plug Control (`v0.4.0`).** Byte-identical `00_common/zcl_exo_mfg.{h,c}` synced `9/9` with `EFR32_Zigbee` carries 4D posture, 2D `(target_x_cm, target_y_cm)` + `active_zone_type`, HRV (`RMSSD`/`SDNN`), `resp_pause_flag`, HVAC PMV band (`-3..+3`), up to 4 co-sleepers, `FLASH ZONE` CLI, `128 B` params OTA, and `IR_TX`/`IR_ACK`, plus real Zigbee 3.0 Smart Plug `On/Off (0x0006)` (`plug` CLI + USB2 TLV `0x1C`).
- **Fail-Closed Medical/Safety Guards (`30_network/zcl_efr32.c`).** Empty room or `> 65 s` stale link strictly zeroes posture, `(tx, ty)`, HRV, and co-sleepers; signal quality `< 25%` withholds HR/RR/HRV/resp_pause while keeping IAS Zone fall alerts armed.
- **Real-Time S3→H2 Board LEDs &amp; `SW4 BOOT2` Button (`exo_board_io.{h,c}` + `firmware/rcp_h2/`).** Drives `D10` Green &amp; `D11` Blue via populated `0 Ω` inter-chip bridges `R18/R19` with zero Spinel changes, plus runtime `SW4` short-press Permit Join (180 s) &amp; long-press (3 s) DTC clear.
- **Multiplexed USB2 `host_frame` v1 (`20_datalink/usb_host_link.{h,c}`).** Boots in clean ASCII `exo-gw>` mode and auto-switches to IEEE CRC-32 framed Streams `1..5` (`1=sync_proto`, `2=CLI`, `3=1 Hz JSON`, `4=TLV RPC`, `5=ESP-IDF Logs`) upon first valid frame from `ESP32_HOST`.
- **C2000-Grade Persistent Observability (`00_common/{fw_version,dtc,debug_monitor,persist_store}`).** Packed 16-bit version, 14-slot SAE J1939 DTC fault memory (`0x1101..0x1601`, critical MIL latching), CRC-32 A/B ping-pong NVS (`Identity`, `Lifecycle`, `Diagnostics`, `Config`), Auto-`FTIME` UTC sync, and 8-slot microsecond profiler.
- **Strict `vx.y.z` Cross-Repo Lock (`ESP32_Router` ↔ `ESP32_HOST`).** Both repos hold identical `MAJOR.MINOR` (`0.4`), while `PATCH` (`z`) increments independently on either side.

<a id="hardware"></a>

🔧 Hardware V1.2, Status LEDs &amp; LAN Port
------

Verified directly against official Espressif schematics (`esp_thread_br_zigbee_gw_schematics_v1.3.pdf` Sheet 2 Rev 1.2 &amp; `esp_thread_br_zigbee_gw_sub_ethernet_schematiccs_v1.0.pdf`, see [`docs/hardware/PINS.md`](docs/hardware/PINS.md) &amp; [`docs/hardware/SCHEMATICS.md`](docs/hardware/SCHEMATICS.md)):

### On-Board LEDs &amp; Button (`D9` / `D10` / `D11` / `SW4`)

| Indicator / Control | Physical Wiring (V1.2 Schematic) | Behavior in `led auto` (Default) |
|---|---|---|
| **`D9` (Red LED)** | Hardwired `VCC_3V3 → R9 (5.1k) → D9` | Solid ON whenever 3.3 V rail is powered (not GPIO-controlled) |
| **`D10` (Green LED)** | `S3_GPIO6 → R18 (0 Ω) → H2_GPIO12 → H2_GPIO22` (active-low) | **2× boot blink** (H2 POST) · **1 Hz blink** = Zigbee formed (vacant) · **Fast 5 Hz** = Permit-Join open · **Solid ON** = Room occupied · **Double-flash SOS** = Fall alert |
| **`D11` (Blue LED)** | `S3_GPIO5 → R19 (0 Ω) → H2_GPIO4 → H2_GPIO25` (active-low) | **2× boot blink** (H2 POST) · **1 Hz blink** = Waiting for IPv4 · **Fast 5 Hz** = ETH PHY UP (DHCP pending) · **Solid ON** = W5500 Ethernet or Wi-Fi IPv4 UP (brief dip on WS TX) · **Triple-flash** = Critical MIL DTC |
| **`SW4` (`BOOT2`)** | `S3_GPIO0` (active-low, internal pull-up) | **Short press (`80..1500 ms`)** = Open Zigbee Permit Join (180 s) · **Long press (`>= 3 s`)** = Clear latched DTCs / MIL |

Override at runtime anytime via CLI or `ESP32_HOST`: `led auto | on | off | blink`.

### Sub-Ethernet V1.0 LAN Port (`W5500` on `J4`)

- **SPI2 Pinout (`20 MHz` GPIO-matrix reliable):** `SCLK=GPIO21`, `MOSI=GPIO45`, `MISO=GPIO38`, `CS=GPIO41`, `INT=GPIO39`, `RST=GPIO40`.
- **RJ45 Hardware LEDs (`J1`):** Driven directly by the W5500 PHY (`YLED` Yellow = Link UP, `GLED` Green = RX/TX Activity).
- **DIP Switch `J5` (`PMODE[2:0]`):** Leave all 3 switches **OFF** (`111` = 10/100 Full/Half auto-negotiation).
- **Live Link Events (`ETH_EVENT`):** Tracks `eth_phy=UP/DOWN`, `speed=10/100Mbps`, `duplex=full/half`, raises `GW_DTC_ETH_W5500_LINK_DOWN` on unplug, and automatically updates `D11` Blue LED and `net-status`.

<a id="build-flash"></a>

🚀 Build, Single-Cable USB2 Flash &amp; Verify
------

```bash
# 1. Run full local verification gate (pinmux, OSI layers, C89, 9/9 EFR32 parity, x.y lock, 28/28 mutants):
python3 tools/run_checks.py

# 2. Build unified ESP32-H2 RCP (with D10/D11 LED mirror — NO cable needed on USB1):
source ~/esp/esp-idf/export.sh
./tools/build.sh rcp

# 3. Plug ONE USB-C cable into USB2 (lower port, near ESP32-S3) and build/flash Zigbee Gateway:
./tools/build.sh zigbee --port /dev/ttyACM0 --flash-monitor
# (Use --erase on first-time bring-up or when switching between zigbee and thread!)

# Or flash cleanly from Windows/WSL via companion ESP32_HOST (auto-detects 303a:1001, never touches COM7):
python3 -m esp32_host --port COM12 flash zigbee
python3 -m esp32_host --port COM12 health --sync-time
python3 -m esp32_host --port COM12 led blink
```

*(Pass `--net wifi` if Sub-Ethernet is detached, `--flash-size 8mb` for V1.3 `N8R2` dual-OTA, or `./tools/build.sh thread` for Phase 2 OpenThread Border Router using the exact same `firmware/rcp_h2` binary.)*

<a id="docs"></a>

📚 Docs &amp; EXO-ELEC Ecosystem
------

- **Core Architecture:** [`DESIGN.md`](DESIGN.md) · [`AGENTS.md`](AGENTS.md) · [`SOURCE.md`](SOURCE.md) · [`CHANGELOG.md`](CHANGELOG.md) · [`TASK_LOG.md`](TASK_LOG.md) · [`docs/HANDOFF.md`](docs/HANDOFF.md)
- **Hardware &amp; Pinmux:** [`docs/hardware/BSP-V1.2.md`](docs/hardware/BSP-V1.2.md) · [`docs/hardware/PINS.md`](docs/hardware/PINS.md) · [`docs/hardware/SCHEMATICS.md`](docs/hardware/SCHEMATICS.md)
- **Protocol &amp; HIL Bench:** [`docs/architecture/SYSTEM-ARCHITECTURE.md`](docs/architecture/SYSTEM-ARCHITECTURE.md) · [`docs/architecture/SIMULTANEOUS-ZIGBEE-MATTER.md`](docs/architecture/SIMULTANEOUS-ZIGBEE-MATTER.md) · [`docs/architecture/EFR32-GATEWAY-PROTOCOL.md`](docs/architecture/EFR32-GATEWAY-PROTOCOL.md) · [`docs/architecture/EFR32-TEST-PLATFORM.md`](docs/architecture/EFR32-TEST-PLATFORM.md)
- **Companion Repos:** [`exo-elec/ESP32_HOST`](https://github.com/exo-elec/ESP32_HOST) (`dev/S3H2`) · [`exo-elec/EFR32_Zigbee`](https://github.com/exo-elec/EFR32_Zigbee) (`dev/B520`) · [`exo-elec/C2000_RADAR`](https://github.com/exo-elec/C2000_RADAR)

<a id="bug-reports"></a>

🐞 Bug Reports
------

Open an issue at [exo-elec/ESP32_Router](https://github.com/exo-elec/ESP32_Router/issues) with the commit SHA, `python3 tools/run_checks.py` output, and `python3 -m esp32_host health --json` capture.

<a id="credits"></a>

🙏 Credits
------

Rebased on official Espressif open-source stacks — [`espressif/esp-thread-br`](https://github.com/espressif/esp-thread-br) (`14fee1d`), [`espressif/esp-zigbee-sdk`](https://github.com/espressif/esp-zigbee-sdk) (`v2.1.1`), and [`espressif/esp-idf`](https://github.com/espressif/esp-idf) (`v5.5.5`/`v5.5.6`) — with full provenance preserved in [`SOURCE.md`](SOURCE.md); persistent fault memory, OSI discipline, and host tooling modeled on [`exo-elec/C2000_RADAR`](https://github.com/exo-elec/C2000_RADAR) and [`exo-elec/EFR32_Zigbee`](https://github.com/exo-elec/EFR32_Zigbee).
