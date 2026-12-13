# ESP32_Router — Phase 2: OpenThread 1.4 Border Router (V1.2 4 MB + W5500 Ethernet default)
# Rebased verbatim on forked espressif/esp-thread-br (14fee1d, ESP-IDF v5.5.6).
cmake_minimum_required(VERSION 3.16)

set(EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/../../components"
)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(exo_thread_br)
