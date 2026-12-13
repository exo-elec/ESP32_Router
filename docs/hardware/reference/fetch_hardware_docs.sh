#!/usr/bin/env bash
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

download_and_verify() {
    local url="$1"
    local file="$2"
    local sha="$3"
    echo "Fetching $file..."
    curl -fsSL -o "$DIR/$file" "$url"
    printf "%s  %s\n" "$sha" "$DIR/$file" | sha256sum -c -
}

download_and_verify \
    "https://dl.espressif.com/dl/schematics/esp_thread_br_zigbee_gw_schematics_v1.3.pdf" \
    "esp_thread_br_zigbee_gw_schematics_v1.3.pdf" \
    "cc72cc90ec0bc5ec33b1e1ad0e1be64ce083752985f8c34489d7b7c8bd0e0069"

download_and_verify \
    "https://dl.espressif.com/dl/schematics/esp_thread_br_zigbee_gw_sub_ethernet_schematiccs_v1.0.pdf" \
    "esp_thread_br_zigbee_gw_sub_ethernet_v1.0.pdf" \
    "7cc457dc40aa4e1e7f1115f0a071904e765d2cbe7dce570d6b53f587886b6e2d"

download_and_verify \
    "https://www.espressif.com/sites/default/files/documentation/esp32-s3-wroom-1_wroom-1u_datasheet_en.pdf" \
    "esp32-s3-wroom-1_datasheet_en.pdf" \
    "27d71971da07c280c6068d08c74720d1a25b8f20cf8494dc1765bdd28d40d435"

download_and_verify \
    "https://www.espressif.com/sites/default/files/documentation/esp32-h2-mini-1_mini-1u_datasheet_en.pdf" \
    "esp32-h2-mini-1_datasheet_en.pdf" \
    "33f21dd6428aa34814616caea8af18805372deac724fb99c984aa34d1bca7965"

download_and_verify \
    "https://www.espressif.com/sites/default/files/documentation/esp32-s3_datasheet_en.pdf" \
    "esp32-s3_datasheet_en.pdf" \
    "2d5a7cb7fd559d8d972bd88db32669c0196d23f22d7afaafb0f63d099b589a3f"

download_and_verify \
    "https://www.espressif.com/sites/default/files/documentation/esp32-h2_datasheet_en.pdf" \
    "esp32-h2_datasheet_en.pdf" \
    "c93da18527f397cdd2553c072a37f13bb8fba91950bd1cebc18a1be3361b8c9a"

download_and_verify \
    "https://docs.wiznet.io/img/products/w5500/W5500_ds_v110e.pdf" \
    "W5500_datasheet_v1.1.0.pdf" \
    "7b826b808084ccd986bcc22904c00a07a508ef42fb93d079fe7150a4c4f1a63d"

download_and_verify \
    "https://dl.espressif.com/dl/schematics/ESP-Thread%20BR&Zigbee%20GW_V1.zip" \
    "ESP-Thread_BR_Zigbee_GW_V1_CAD.zip" \
    "7d19a3db5e5a0c7d164ebd320b64d540de9e4950b640b2391abe976a6f0bd8f4"

download_and_verify \
    "https://dl.espressif.com/dl/schematics/ESP-Thread%20BR&Zigbee%20GW_Sub_Ethernet_V1.zip" \
    "ESP-Thread_BR_Zigbee_GW_Sub_Ethernet_V1_CAD.zip" \
    "b3e24448cfb6e88838ecc68f71a108dbd195049593ec397d620f65e35cdb643b"

echo "All 9 official Espressif & Wiznet hardware documents verified in $DIR"
