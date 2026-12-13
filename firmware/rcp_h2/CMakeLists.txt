# EXO-ELEC ESP32-H2 Unified 802.15.4 RCP (Zigbee 3.0 + Thread 1.4) + D10/D11 LED Mirror
# Rebased on ESP-IDF v5.5.5 examples/openthread/ot_rcp.
cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(esp_ot_rcp)
