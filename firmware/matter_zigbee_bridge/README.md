# `firmware/matter_zigbee_bridge/` — Simultaneous Zigbee 3.0 + Matter Bridge (8 MB Flash)

Rebased on official [`espressif/esp-matter/examples/bridge_apps/zigbee_bridge`](https://github.com/espressif/esp-matter/tree/main/examples/bridge_apps/zigbee_bridge) + our shared `00_common..70_application` strict-C89 OSI stack + unified `firmware/rcp_h2` ESP32-H2 radio.

- **Zigbee 3.0 side (on `ESP32-H2` Spinel RCP):** Dedicated 802.15.4 radio with zero channel-switching latency for `EFR32_Zigbee` + Zigbee Smart Plugs (`0x0006`).
- **Matter 1.4/1.5 side (on `ESP32-S3` over W5500 Ethernet):** Exposes bridged Zigbee devices directly to **Apple Home / Apple TV / Google Home / Home Assistant** on the same LAN fabric.
- **Requires:** `ESP_MATTER_PATH` (`espressif/esp-matter` installed at `~/esp/esp-matter`) and **8 MB Flash** (`partitions_8mb.csv`, verified on our probed V1.2 board `Mfr=0x20 Dev=0x4017`).

See [`docs/architecture/SIMULTANEOUS-ZIGBEE-MATTER.md`](../../docs/architecture/SIMULTANEOUS-ZIGBEE-MATTER.md) for the full architecture and setup steps.
