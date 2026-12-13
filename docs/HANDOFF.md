# Hardware Bring-Up & Dual-Chip Flashing Handoff (`ESP32_Router`, `dev/S3H2`)

> **Current Verification Status (2026-12-13, `v0.6.0`):**
> - **Verified on host (`python3 tools/run_checks.py`):** Official V1.2/V1.3 + Sub-Ethernet W5500 schematic audit, pinmux sync (`20` header + `20` `sdkconfig` pins), strict C89 & OSI 7-layer rules (`36` files / `37` includes), V1.2 4 MB & V1.3 8 MB partition budgets, **`9/9` byte-identical files** vs `EFR32_Zigbee`, `ESP32_HOST x.y=0.6` lock, `EFR32_Flutter` (`ExoLife`) `VitalsReading.fromJson()` contract, and **`40/40` mutants killed (`0` survivors)**.
> - **Verified with real ESP-IDF `v5.5.5` cross-compilation (`esp32h2` + `esp32s3`):**
>   - `firmware/rcp_h2/build/esp_ot_rcp.bin` (`0x338c0` B, **80% free**, dedicated 802.15.4 RCP + `D10/D11` LED mirror — zero time-slicing)
>   - `firmware/zigbee_gateway/build/exo_zigbee_gateway.bin` (`0x17ce20` B, **40% free** of 2.5 MB slot; NimBLE Direct BLE Setup `Hub-GW-<MAC4>`, Local LAN Wi-Fi Plugs `Tuya/eWeLink/OpenBeken/Shelly`, AWS IoT Core TLS, NVS-persisted Wi-Fi STA + `wifi-clear`, W5500 `20 MHz`, `rcp_fw.bin` at `0x2a1000`)
>   - `firmware/thread_br/build/exo_thread_br.bin` (`1,315,296` B, **58% free** of 3.0 MB slot — standalone board option)
> - **Verified on physical V1.2 board over USB2 (`COM12`, 2026-12-13, `v0.6.0`):**
>   - Probed `ESP32-S3 rev v0.2` (`MAC 7c:4f:ad:82:f4:90`, 8 MB Quad Flash + 2 MB Quad PSRAM; silicon `device_id="S3-7C4FAD82F490"`).
>   - Flashed `exo_zigbee_gateway.bin` (`v0.6.0`) + `rcp_fw.bin` over **USB2 only** without `--erase` (`upgrades=4`, `boot=#9`); verified **`Hub-GW-F490`** Direct BLE advertising (`ble_adv=true`), zero-DNS mDNS `gw-7c4fad82f490.local` (`_zigbee-gw._tcp`), Tuya v3.4 (`0xFF01`) + eWeLink (`0xFF02`) NVS smart-plug control + Fall Alert edge-rule firing (`fire_count=1`, zero secret leak), `wifi-clear` (`ESP_OK`), `PAN=0x6C4D ch=13`, and **`0.38 s` zero-click `ESP32_HOST v0.6.0` auto-connect** (`0` CRC errors, `0` seq gaps).
> - **Pending next bench steps:** Run live phone BLE pairing from **ExoLife** (`/mnt/c/Wsl/Matter/ExoLife`, `com.exolife.app`, native Android `exolife/ble` GATT bridge) to **`Hub-GW-F490`** (`S3-7C4FAD82F490`) to transfer 2.4 GHz Wi-Fi credentials or plug RJ45 Ethernet, provision real AWS IoT Core PEM certs (`aws-cert`), and join physical `EFR32_Zigbee` (`ExoRemote`) + Tuya/eWeLink retail plugs.

---

## 1. Prerequisites on Build Host

1. Install **ESP-IDF `v5.5.6`** (matching upstream `espressif/esp-thread-br` commit `d0f0846`):
   ```bash
   git clone -b v5.5.6 --recursive https://github.com/espressif/esp-idf.git ~/esp/esp-idf
   cd ~/esp/esp-idf && ./install.sh esp32s3,esp32h2
   source ~/esp/esp-idf/export.sh
   ```
2. Hardware V1.2 preparation:
   - **Disconnect USB cables first**, then seat the **Sub-Ethernet V1.0 (`W5500`)** daughter board squarely onto `J4`.
   - Confirm all 3 switches on the Sub-Ethernet `PMODE` DIP switch (`J5`) are **OFF** (`111` auto-negotiation).
   - Connect an Ethernet cable from the RJ45 port to your LAN switch/router.
   - Plug **USB2** (lower USB-C port near `ESP32-S3-WROOM-1`) into your PC (`usbipd attach --wsl` on Windows WSL2).
   - Optional flash-size check on USB2: `esptool.py --port /dev/ttyACM0 flash_id` (V1.2 `M0N4R2` reports `4MB`; default `--flash-size 4mb`).

---

## 2. How to Flash Both Chips (`ESP32-H2` + `ESP32-S3`)

Your V1.2 board has **two independent SoCs** (`ESP32-S3` host + `ESP32-H2` 802.15.4 RCP) with **two native USB-Serial-JTAG Type-C ports** (`USB1` -> H2, `USB2` -> S3). Both ports are Schottky OR-ed to 5 V so plugging one or both is safe.

### Method 1 (Recommended — 1 USB-C Cable on **USB2** Only, Automatic Dual-Chip Flash)

Because `ESP32-S3` controls `ESP32-H2` `RESET` (`GPIO7`), `BOOT` (`GPIO8`), and `UART0` (`GPIO17/18`), `CONFIG_AUTO_UPDATE_RCP=y` packs the `ESP32-H2` `ot_rcp` binary into the ESP32-S3 `rcp_fw` SPIFFS partition and **ESP32-S3 flashes ESP32-H2 automatically on first boot**:

```bash
# Step 1 — Build the unified ESP32-H2 ot_rcp binary once (NO cable needed on USB1):
./tools/build.sh rcp

# Step 2 — With ONE cable on USB2, build & flash Phase 1 Zigbee 3.0 Gateway (V1.2 4 MB + W5500):
./tools/build.sh zigbee --port /dev/ttyACM0 --erase --flash-monitor
```

> **Switching to Phase 2 OpenThread Border Router (`firmware/thread_br`):** Uses the exact same `ot_rcp` image already built in Step 1! Just run:
> ```bash
> ./tools/build.sh thread --port /dev/ttyACM0 --erase --flash-monitor
> ```
> Always include `--erase` when switching between Zigbee and Thread so old NVS network credentials are wiped cleanly.

### Method 2 (Direct 2-Port Manual Flash — Optional Recovery / Standalone H2 Verification)

Use this if you ever want to flash `ESP32-H2` directly or verify `USB1` independently:

```bash
# 1. Plug USB1 (upper USB-C port near ESP32-H2-MINI-1) and flash ESP32-H2 directly:
./tools/build.sh rcp --port /dev/ttyACM0 --flash

# 2. Move cable to USB2 (lower USB-C port near ESP32-S3-WROOM-1) and flash ESP32-S3:
./tools/build.sh zigbee --port /dev/ttyACM0 --erase --flash-monitor
```

*Manual download button fallback (rarely needed because USB-Serial-JTAG auto-resets):*
- **ESP32-H2 (USB1):** Hold `BOOT1 (SW1)` → tap `RESET1 (SW2)` → release `BOOT1`.
- **ESP32-S3 (USB2):** Hold `BOOT2 (SW4)` → tap `RESET2 (SW3)` → release `BOOT2`.

---

## 3. Expected Boot Milestones & EFR32 Bench Verification

1. **ESP32-S3 boot log on `USB2` (`115200` USB-Serial-JTAG):**
   - `EXO_ZB_GW: EXO-ELEC dev/S3H2 fw=0.1.0 hw=V1.2 bsp_check=0x00`
   - `ZIGBEE_RCP` / `RCP_UPDATE`: checks ESP32-H2 RCP version; if blank/older, flashes ESP32-H2 via `GPIO7/8/17/18` and reboots automatically.
   - `W5500` Ethernet link UP + IPv4 DHCP address printed.
   - `EXO_ZB_GW: Formed network: PAN=0x... ch=13 short=0x0000`
   - `EXO_WS: Listening on port 8765 (WS /vitals + REST /api/v1/*)`
2. **Pair `EFR32_Zigbee` & run the 7-gate test harness:**
   - In the `exo-gw>` console (or `curl -X POST http://<ip>:8765/api/v1/permit-join`): run `test-start rf` then `permit-join 180`.
   - Trigger network steering on `EFR32_Zigbee` (`PB00` or fresh boot).
   - Connect `EFR32_Flutter` to `ws://<ip>:8765/vitals` and verify live HR/RR/Sleep Stage and Room Zone ACKs.
   - Fetch `curl http://<ip>:8765/api/v1/test/report` (or run `test-report` in console) and log results in [`TASK_LOG.md`](../TASK_LOG.md).
3. **Optional wired HIL mode (+3 wires on J4):**
   - Wire `J4 Pin 24 (GPIO43 TX)` → `EFR32 PB03`, `J4 Pin 23 (GPIO44 RX)` ← `EFR32 PB02`, `GND` ↔ `GND` (disconnect EFR32's `CH343P` USB first to avoid TX contention).
   - Run `test-start hil`, `efr-ping`, `efr-version`, and `test-report`.
