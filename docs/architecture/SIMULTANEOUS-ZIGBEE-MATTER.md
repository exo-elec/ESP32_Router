# Simultaneous Zigbee 3.0 + Matter 1.4/1.5 Architecture (`ESP32_Router`)

## 1. How to Run Zigbee AND Matter Simultaneously on One ESP32-S3 + ESP32-H2 Board

Your physical **V1.2 board** has an **ESP32-S3 (8 MB Flash + 2 MB PSRAM)**, an **ESP32-H2 (single 802.15.4 radio)**, and a **Wiznet W5500 10/100 Ethernet LAN port**. Because `ESP32-H2` has one physical 2.4 GHz 802.15.4 transceiver, there are two completely different ways to combine Zigbee and Matter:

| Approach | How It Works | Radio Contention / Latency | Apple TV / HomeKit / Google Home | Production Verdict |
|---|---|---|---|---|
| **A. Locked Zero-Time-Slicing Architecture: Matter-over-Ethernet / Matter-over-Wi-Fi + Dedicated Zigbee 3.0 + Direct BLE Setup + AWS IoT (`firmware/matter_zigbee_bridge/` & `firmware/zigbee_gateway/` v0.6.0)** | `ESP32-H2` runs **100% dedicated Zigbee 3.0** (talking to `EFR32_Zigbee` + Smart Plugs — **zero time-slicing**). `ESP32-S3` simultaneously handles **W5500 RJ45 Ethernet** + optional **NVS-persisted Wi-Fi STA** (provisioned over BLE), **Matter-over-Ethernet / Matter-over-Wi-Fi**, **Direct BLE 5.0 Setup (`Hub-GW-<MAC4>`)**, **AWS IoT Core TLS**, **Local LAN Wi-Fi Smart Plugs** (`Tuya/eWeLink/OpenBeken/Shelly`), and `WS /vitals :8765`! | **ZERO radio time-slicing loss** — 60 GHz radar vitals & fall alerts arrive at full speed with zero channel switching. | **YES — Native Matter 1.4/1.5 Bridged Devices** appear directly in Apple Home, Google Home, Alexa, and Home Assistant on the same Ethernet/Wi-Fi LAN as Apple TV! | **LOCKED PRODUCTION STANDARD** |
| **B. Single-Radio Multiprotocol TDM (Zigbee + Thread on 1 H2)** | Time-slices one `ESP32-H2` radio between Zigbee and OpenThread (`esp_radio_spinel` indices `0` & `1`). | **High risk (deprecated by Home Assistant MultiPAN too)** — requires locking both Zigbee & Thread to the **exact same channel**; if an Apple TV Thread fabric picks a different channel, fast channel-switching drops sleepy/fast radar frames and adds jitter. | Works only when channels match; constrained RAM/latency. | Experimental only — avoid for medical/fall-alert radar |

---

## 2. Simultaneous Zigbee + Matter Bridge Dataflow

```mermaid
flowchart LR
    subgraph ZB["IEEE 802.15.4 Zigbee 3.0 Mesh (Dedicated — Zero Channel Switching)"]
        EFR["EFR32_Zigbee<br/>60 GHz Radar<br/>EP1..6 + IAS + 0xFC00"]
        PLUG["Zigbee Smart Plugs<br/>On/Off 0x0006"]
    end

    subgraph GW["ESP32_Router (V1.2 · 8 MB Flash + 2 MB PSRAM + W5500 LAN)"]
        H2["ESP32-H2-MINI-1<br/>firmware/rcp_h2 (ot_rcp)<br/>Dedicated 802.15.4 + D10/D11 LEDs"]
        subgraph S3["ESP32-S3 Simultaneous Dual Stack"]
            ZBC["Zigbee 3.0 Coordinator<br/>Mesh Registry + RF RTT + Local Rules"]
            MAT["esp-matter Bridge (Matter 1.4/1.5)<br/>EP2: Occupancy 0x0107 + Boolean 0x0045<br/>EP3..N: Bridged On/Off Plugs 0x010A"]
            WS["WS /vitals :8765 + mDNS _zigbee-gw._tcp<br/>Full 0xFC00 HRV/Posture/Co-Sleepers"]
            ZBC --> MAT
            ZBC --> WS
            MAT --> ZBC
        end
        H2 <-- "UART1 460800 Spinel" --> ZBC
    end

    subgraph LAN["W5500 10/100 Ethernet LAN (IPv4 + IPv6)"]
        ATV["Apple TV 4K / HomePod / Google Home<br/>Native Matter Controller (+ Thread BR)"]
        FLUTTER["EFR32_Flutter App<br/>Zero-Conf _zigbee-gw._tcp"]
    end

    EFR <--> H2
    PLUG <--> H2
    MAT <-- "Matter over IPv6/W5500" --> ATV
    WS <-- "WS + REST :8765" --> FLUTTER
```

---

## 3. Matter Endpoint Mapping for Zigbee Devices

| Zigbee Device (`zb_mesh_registry`) | Bridged Matter Device Type | Matter Clusters Mapped |
|---|---|---|
| Gateway Root | Root Node (`0x0016`) + Aggregator (`0x000E`) | Basic Info, Commissioning, Ethernet Network Diagnostics, Bridged Device Basic Info |
| `EFR32_Zigbee` (Radar) | Occupancy Sensor (`0x0107`) + Contact/Safety (`0x0015`) | Occupancy Sensing (`0x0406` ← EP1), Boolean State (`0x0045` ← EP5 IAS Fall/Bed-Exit) |
| Zigbee Smart Plug | On/Off Plug-in Unit (`0x010A`) | On/Off (`0x0006` ↔ ZCL `0x0006` bidirectional) |

*Rich medical/radar telemetry (HR, RR, HRV RMSSD/SDNN, 4D posture, 2D `(tx, ty)`, 4 co-sleepers, PMV) continues streaming simultaneously over `WS /vitals :8765` to `EFR32_Flutter` and USB2 `host_frame` to `ESP32_HOST`, since standard Matter 1.4 clusters do not yet define 60 GHz vitals/sleep-stage primitives.*

---

## 4. Building `firmware/matter_zigbee_bridge/`

`firmware/matter_zigbee_bridge/` requires Espressif's C++ [`espressif/esp-matter`](https://github.com/espressif/esp-matter) SDK (~6 GB with ConnectedHomeIP submodules) alongside ESP-IDF `v5.5.x`:

```bash
# 1. One-time install of espressif/esp-matter (reuses ~/esp/esp-idf):
git clone --depth 1 https://github.com/espressif/esp-matter.git ~/esp/esp-matter
cd ~/esp/esp-matter && git submodule update --init --depth 1 && ./install.sh

# 2. Build unified ESP32-H2 RCP first (same binary used by zigbee_gateway & thread_br!):
source ~/esp/esp-idf/export.sh
./tools/build.sh rcp

# 3. Build & flash Simultaneous Zigbee + Matter Bridge (requires 8 MB Flash — verified on our V1.2 board!):
source ~/esp/esp-matter/export.sh
cd firmware/matter_zigbee_bridge
idf.py set-target esp32s3 && idf.py build
```
