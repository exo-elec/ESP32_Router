# ESP32_Router — Phase 1: EFR32 Zigbee 3.0 Gateway & HIL Test Platform (V1.2 4 MB + W5500 default)
# Rebased on official espressif/esp-zigbee-sdk v2.1.1 (1c634c9) & ESP-IDF v5.5.6.
cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

set(COMPONENTS main)

project(exo_zigbee_gateway)
