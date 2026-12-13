#!/usr/bin/env bash
#===================================================================================================
# EXO-ELEC ESP32_Router (dev/S3H2) — Build & Dual-Chip Flash Helper (Hardware V1.2 Default)
#
# Usage:
#   ./tools/build.sh rcp [--port /dev/ttyACM0] [--flash]
#   ./tools/build.sh zigbee [--flash-size 4mb|8mb] [--net eth|wifi] [--port /dev/ttyACM0] [--erase] [--flash|--flash-monitor]
#   ./tools/build.sh thread [--flash-size 4mb|8mb] [--net eth|wifi] [--port /dev/ttyACM0] [--erase] [--flash|--flash-monitor]
#
# Dual-chip flashing on V1.2 (ESP32-S3 + ESP32-H2):
#   - Recommended (1 cable on USB2):
#       1) ./tools/build.sh rcp                                # builds ESP32-H2 ot_rcp image
#       2) ./tools/build.sh zigbee --port /dev/ttyACM0 --erase --flash-monitor
#          (packs ot_rcp into rcp_fw SPIFFS; ESP32-S3 auto-flashes ESP32-H2 on first boot via GPIO7/8!)
#   - Manual 2-port flash (optional recovery):
#       1) Plug USB1 (ESP32-H2): ./tools/build.sh rcp --port /dev/ttyACM0 --flash
#       2) Plug USB2 (ESP32-S3): ./tools/build.sh zigbee --port /dev/ttyACM0 --erase --flash-monitor
#===================================================================================================
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

if [[ $# -lt 1 ]]; then
    echo "Usage: $0 <rcp|zigbee|thread> [--flash-size 4mb|8mb] [--net eth|wifi] [--port DEV] [--erase] [--flash|--flash-monitor]"
    exit 1
fi

MODE="$1"
shift

FLASH_SIZE="4mb"   # Default for confirmed Hardware V1.2 (ESP32-S3-WROOM-1-M0N4R2)
NET_MODE="eth"     # Default for Sub-Ethernet V1.0 W5500 LAN daughter board
PORT=""
DO_ERASE=0
DO_FLASH=0
DO_MONITOR=0

while [[ $# -gt 0 ]]; do
    case "$1" in
        --flash-size) FLASH_SIZE="$2"; shift 2 ;;
        --net)        NET_MODE="$2"; shift 2 ;;
        --port|-p)    PORT="$2"; shift 2 ;;
        --erase)      DO_ERASE=1; shift ;;
        --flash)      DO_FLASH=1; shift ;;
        --flash-monitor) DO_FLASH=1; DO_MONITOR=1; shift ;;
        *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
done

if [[ -z "${IDF_PATH:-}" ]]; then
    echo "ERROR: IDF_PATH is not set. Install ESP-IDF v5.5.6 and run: source ~/esp/esp-idf/export.sh" >&2
    exit 1
fi

if ! command -v idf.py >/dev/null 2>&1; then
    echo "ERROR: idf.py not found in PATH. Run: source \$IDF_PATH/export.sh" >&2
    exit 1
fi

PORT_ARGS=()
if [[ -n "$PORT" ]]; then
    PORT_ARGS=(-p "$PORT")
fi

if [[ "$MODE" == "rcp" ]]; then
    RCP_DIR="$IDF_PATH/examples/openthread/ot_rcp"
    if [[ ! -d "$RCP_DIR" ]]; then
        echo "ERROR: Missing ESP-IDF ot_rcp example at $RCP_DIR" >&2
        exit 1
    fi
    echo "==> Building unified ESP32-H2 ot_rcp (for both Zigbee Gateway & Thread BR)..."
    cd "$RCP_DIR"
    idf.py -DSDKCONFIG_DEFAULTS="$ROOT/firmware/rcp_h2/sdkconfig.defaults.esp32h2" set-target esp32h2
    idf.py -DSDKCONFIG_DEFAULTS="$ROOT/firmware/rcp_h2/sdkconfig.defaults.esp32h2" build
    if [[ "$DO_FLASH" -eq 1 ]]; then
        echo "==> Flashing ESP32-H2 directly via USB1..."
        [[ "$DO_ERASE" -eq 1 ]] && idf.py "${PORT_ARGS[@]}" erase-flash
        idf.py "${PORT_ARGS[@]}" flash
    else
        echo "OK: Built $RCP_DIR/build/ot_rcp.bin (will be auto-packed into ESP32-S3 rcp_fw SPIFFS)"
    fi
    exit 0
fi

case "$MODE" in
    zigbee) PROJ_DIR="$ROOT/firmware/zigbee_gateway" ;;
    thread) PROJ_DIR="$ROOT/firmware/thread_br" ;;
    *) echo "ERROR: Mode must be rcp, zigbee, or thread (got: $MODE)" >&2; exit 2 ;;
esac

RCP_BUILD="$IDF_PATH/examples/openthread/ot_rcp/build"
if [[ ! -d "$RCP_BUILD" ]]; then
    echo "NOTE: $RCP_BUILD not found — building unified ESP32-H2 ot_rcp first..."
    "$0" rcp
fi

DEFAULTS="sdkconfig.defaults"
if [[ "$FLASH_SIZE" == "8mb" ]]; then
    DEFAULTS="$DEFAULTS;sdkconfig.defaults.8mb"
elif [[ "$FLASH_SIZE" != "4mb" ]]; then
    echo "ERROR: --flash-size must be 4mb or 8mb" >&2
    exit 2
fi

if [[ "$NET_MODE" == "wifi" ]]; then
    DEFAULTS="$DEFAULTS;sdkconfig.defaults.wifi"
elif [[ "$NET_MODE" != "eth" ]]; then
    echo "ERROR: --net must be eth or wifi" >&2
    exit 2
fi

echo "==> Building $MODE (flash=$FLASH_SIZE, net=$NET_MODE, defaults=$DEFAULTS) in $PROJ_DIR"
cd "$PROJ_DIR"
idf.py -DSDKCONFIG_DEFAULTS="$DEFAULTS" set-target esp32s3
idf.py -DSDKCONFIG_DEFAULTS="$DEFAULTS" build

if [[ "$DO_FLASH" -eq 1 ]]; then
    echo "==> Flashing ESP32-S3 (with bundled ESP32-H2 ot_rcp auto-update) via USB2..."
    [[ "$DO_ERASE" -eq 1 ]] && idf.py "${PORT_ARGS[@]}" erase-flash
    if [[ "$DO_MONITOR" -eq 1 ]]; then
        idf.py "${PORT_ARGS[@]}" flash monitor
    else
        idf.py "${PORT_ARGS[@]}" flash
    fi
fi
