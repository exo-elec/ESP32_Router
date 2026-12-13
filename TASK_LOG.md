# Task Log (`ESP32_Router`, `dev/S3H2`)

## 2026-12-13 — Project Bootstrap, Schematic Audit, Proven Dual-Stack Architecture & Host Gate (`v0.1.0`)

- **Fork & branch setup:** Cloned `exo-elec/ESP32_Router` (clean fork of `espressif/esp-thread-br` `main` @ `14fee1d`, ESP-IDF `v5.5.6`), added `upstream` remote, kept `main` untouched, and created MCU-named branch **`dev/S3H2`**.
- **Official hardware verification:** Verified target board from `TexasInstruments/matter` `matter-v1.5-ti/examples/thread-br-app/esp32` (`ESP Thread Border Router / Zigbee Gateway V1.2`, `ESP32-S3-WROOM-1-M0N4R2` + `ESP32-H2-MINI-1`) plus Espressif `Sub-Ethernet` W5500 daughter board. Downloaded and visually audited both official Espressif schematics:
  - `esp_thread_br_zigbee_gw_schematics_v1.3.pdf` (SHA-256 `cc72cc90ec0bc5ec33b1e1ad0e1be64ce083752985f8c34489d7b7c8bd0e0069`)
  - `esp_thread_br_zigbee_gw_sub_ethernet_schematiccs_v1.0.pdf` (SHA-256 `7cc457dc40aa4e1e7f1115f0a071904e765d2cbe7dce570d6b53f587886b6e2d`)
- **Upstream baseline alignment:** Verified exact APIs from `espressif/esp-zigbee-sdk` `v2.1.1` (`1c634c9`), `espressif/esp-thread-br` (`14fee1d`), and `espressif/esp-idf` `v5.5.6` (`880a203`), confirming one unified ESP32-H2 `ot_rcp` image (`CONFIG_OPENTHREAD_NCP_VENDOR_HOOK=y`) serves both Phase 1 Zigbee 3.0 Gateway and Phase 2 OpenThread Border Router.
- **Software deliverables:** Implemented strict-C89 `00_common..70_application/`, ESP-IDF projects `firmware/{ot_rcp_h2,exo_zigbee_gateway,exo_thread_br}/`, full design docs, and automated verification gate `tools/run_checks.py` + `.github/workflows/ci.yml`.
- **Evidence boundary:** Host compile, pinmux, layer, partition/config, cross-repo golden, `EFR32_Flutter` JSON contract, and mutation tests verified on Linux host. Physical ESP32-S3/H2 + W5500 + EFR32MG26 bench bring-up and real `idf.py build` remain pending hardware connection (see `docs/HANDOFF.md`).
