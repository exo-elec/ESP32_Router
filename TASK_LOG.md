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
