# Local Wi-Fi Smart Switches & Plugs, AWS IoT Cloud & Direct BLE Setup (`v0.6.0`)

This document describes the clean-room, cloud-free local LAN smart-plug controller, unique silicon hardware identity for AWS IoT Core, zero-DNS inside-room discovery, and Direct BLE 5.0 Setup GATT introduced in `ESP32_Router v0.6.0` (with zero vendor SDK/app dependencies and zero `exo` prefix on new code/CLI).

---

## 1. Locked Radio Architecture (Zero Time-Slicing)

| Radio / Physical Interface | Chip | Dedicated Role (No Time-Slicing) |
|---|---|---|
| **W5500 RJ45 Ethernet** (SPI2 `20 MHz`, primary backbone) | `ESP32-S3` | Local WS/REST (`:8765`), Zero-DNS mDNS, **Matter-over-Ethernet**, **AWS IoT Core TLS (`:8883`/`:443`)**, Local LAN Wi-Fi smart plug control |
| **Optional 2.4 GHz Wi-Fi STA** (provisioned over BLE & persisted in NVS) | `ESP32-S3` | Fallback / Matter-over-Wi-Fi LAN backbone when RJ45 is not connected (`wifi <ssid> [pass]`, `wifi-clear`) |
| **Bluetooth 5.0 LE Peripheral** (`Hub-GW-<MAC4>`) | `ESP32-S3` | Direct phone onboarding GATT (`e5000001-5333-4832-a5a5-487562536574`): read silicon `device_id` + IP/mDNS, push Wi-Fi credentials to NVS, set AWS endpoint, open Zigbee Permit Join, scan/add LAN plugs |
| **IEEE 802.15.4 Radio (100% Dedicated)** | `ESP32-H2` | **Zigbee 3.0 Coordinator** (`EFR32_Zigbee` 60 GHz radar, Zigbee switches/plugs/repeaters) — **never time-sliced with Thread** |

> For pure OpenThread Border Router deployments on a separate board, `firmware/thread_br/` remains intact using the identical `firmware/rcp_h2/` RCP image.

---

## 2. Cloud-Free Multi-Brand Wi-Fi Smart Switch & Plug Compatibility

Targeted directly at dual-SKU retail Wi-Fi smart plugs (e.g., Thai 10 A / 16 A Universal / Round / Flat pin 2.4 GHz plugs sold as **Tuya / Smart Life** or **eWeLink** with no gateway required), plus open-firmware and Shelly plugs:

| Protocol (`lan_plug_proto.h`) | Transport & Port | Local Control Method | Zero Vendor App? |
|---|---|---|---|
| **Tuya Local (`tuya`)** | TCP `:6668`, UDP `:6666/:6667` scan | `55AA` (v3.3 AES-128-ECB, v3.4 HMAC-SHA256) & `6699` (v3.5 AES-128-GCM) DPS `"1"` On/Off using hardware `mbedtls` | Yes once 16-byte `localKey` is paired (or flash OpenBeken via `tuya-cloudcutter`) |
| **eWeLink / Sonoff LAN (`ewelink`)** | HTTP `:8081` (`/zeroconf/switch`), mDNS `_ewelink._tcp` | DIY mode plaintext JSON & LAN v2 AES-128-CBC (`MD5(apiKey)` + Base64 IV) | Yes (zero eWeLink cloud required) |
| **OpenBeken / Tasmota (`openbeken` / `tasmota`)** | HTTP `:80` (`/cm?cmnd=Power%20On|Off|Toggle`) | Direct local HTTP JSON | 100% open local firmware |
| **Shelly Gen2 / Gen3 / Gen4 (`shelly`)** | HTTP `:80` (`/rpc/Switch.Set`), mDNS `_shelly._tcp` | Direct local JSON-RPC | 100% local + Matter on Gen3/4 |
| **Zigbee 3.0 Plugs (`0x0006`)** | `ESP32-H2` 802.15.4 mesh | Direct ZCL On/Off cluster (`0x0001..0xFEFF`) | 100% local, zero Wi-Fi/cloud |

### Unified Virtual Addressing for Local Edge Rules
- Zigbee 3.0 plugs occupy real IEEE/short addresses `0x0001..0xFEFF`.
- Configured LAN Wi-Fi plugs (up to `8` slots, persisted in CRC-32 NVS `lan_plugs` namespace) receive deterministic virtual short addresses **`0xFF01..0xFF08`**.
- `edge_rules` (`70_application/75_core/edge_rules.c`) dispatches `< 20 ms` safety/sleep triggers (e.g., `FALL_ALERT → 0xFF01 PLUG_ON`) seamlessly across **both** Zigbee 3.0 and Wi-Fi LAN plugs with zero cloud round-trip.
- Secrets (`localKey`, `apiKey`) are **never** emitted in CLI, REST, USB2 TLV, or BLE JSON (`"has_key": true` boolean only).

---

## 3. Unique Hardware Identity, Zero-DNS Inside Room & AWS IoT Core Outside Home

- **Unique Silicon Device ID (`40_transport/aws_iot_proto.c`):** Derived directly from the factory-burned `ESP32-S3` eFuse base MAC (`S3-7C4FAD82F490` on our V1.2 board). Used as:
  1. **AWS IoT Core Thing Name & MQTT Client ID** (`S3-XXXXXXXXXXXX`)
  2. **Inside-Room Zero-DNS mDNS hostname** (`gw-7c4fad82f490.local`, advertising `_zigbee-gw._tcp` & `_http._tcp` with TXT `id`, `fw`, `xy`, `ws=/vitals`) — **no external web DNS needed inside the home**!
  3. **Direct BLE Setup advertisement name** (`Hub-GW-F490`).
- **Hybrid Auto-Switch in ExoLife App (`GatewayHubService`):**
  - Inside room (same WLAN/Ethernet): probes `gw-<mac12>.local:8765` (or cached LAN IP) directly over zero-DNS LAN (< 10 ms).
  - Outside home (4G/5G/away Wi-Fi): automatically fails over to **AWS IoT Core** (`$aws/things/<device_id>/shadow/update` & `gw/<device_id>/cmd`) using the hub's unique `device_id`.

---

## 4. Direct BLE 5.0 Setup GATT Contract (`40_transport/ble_setup_proto.h`)

- **Advertisement:** `Hub-GW-<MAC4>` (e.g., `Hub-GW-F490`), NimBLE peripheral-only (`CONFIG_BT_NIMBLE_ROLE_PERIPHERAL=y`).
- **Service UUID:** `e5000001-5333-4832-a5a5-487562536574`
  - `e5000002-...` (**INFO**, Read): JSON `{device_id, adv_name, mdns_host, fw, lan_ip, ws_port, eth, wifi, aws, ble_adv, zb_pan, zb_ch}`
  - `e5000003-...` (**CMD**, Write): pipe-delimited ASCII commands:
    - `wifi|<ssid>|<pass>` → connects STA & persists to NVS flash (auto-reconnects on reboot)
    - `aws|<endpoint>|<port>|<0|1>` → saves AWS IoT endpoint & enables/disables MQTT TLS
    - `permit-join|<seconds>` → opens Zigbee 3.0 join window on `ESP32-H2`
    - `lan-scan` → runs non-blocking UDP + mDNS LAN smart-plug scan
    - `lan-plug-add|<proto>|<ip>|<port>|<ep>|<ver>|<name>|<dev_id>|<key>` → stores LAN plug in NVS
    - `status` → triggers immediate STATUS notification
  - `e5000004-...` (**STATUS**, Notify): pushes updated INFO JSON whenever IP, AWS, or setup state changes.
