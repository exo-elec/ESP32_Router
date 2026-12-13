# Simultaneous Zigbee 3.0 Coordinator (ESP32-H2 RCP) + Matter Bridge (ESP32-S3 over W5500 Ethernet)
# Rebased on official espressif/esp-matter/examples/zigbee_bridge (requires ESP_MATTER_PATH + 8 MB Flash).
cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED ENV{ESP_MATTER_PATH})
    message(FATAL_ERROR "Set ESP_MATTER_PATH (source ~/esp/esp-matter/export.sh) to build matter_zigbee_bridge. "
                        "See docs/architecture/SIMULTANEOUS-ZIGBEE-MATTER.md.")
endif()

set(ESP_MATTER_PATH $ENV{ESP_MATTER_PATH})
set(EXTRA_COMPONENT_DIRS
    "${ESP_MATTER_PATH}/components"
    "${ESP_MATTER_PATH}/connectedhomeip/connectedhomeip/config/esp32/components"
)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(matter_zigbee_bridge)
