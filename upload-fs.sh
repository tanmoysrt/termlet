#!/usr/bin/env bash
# Write data/ to the board's LittleFS partition (default ESP32 partition table).
set -euo pipefail
cd "$(dirname "$0")"

OFFSET=0x290000
SIZE=0x160000
PORT="${ESP_PORT:-$(esp-port)}"
MKLITTLEFS=$(ls ~/.arduino15/packages/esp32/tools/mklittlefs/*/mklittlefs | tail -1)
IMAGE=$(mktemp --suffix=.bin)
trap 'rm -f "$IMAGE"' EXIT

"$MKLITTLEFS" -c data -b 4096 -p 256 -s $((SIZE)) "$IMAGE"
esptool --chip esp32 --port "$PORT" --baud 921600 write-flash "$OFFSET" "$IMAGE"
