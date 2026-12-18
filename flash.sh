#!/usr/bin/env bash
# Compile and flash termlet firmware (and optionally LittleFS) for ESP8266 or ESP32,
# safely pausing termlet-console.service while the serial port is in use.
#
# Usage:
#   ./flash.sh [--chip esp8266|esp32] [--fs | --all | --compile-only]
set -euo pipefail
cd "$(dirname "$0")"

CHIP="${CHIP:-esp8266}"
PORT="${ESP_PORT:-/dev/ttyUSB0}"
MODE="fw"

while [ $# -gt 0 ]; do
  case "$1" in
    --chip)
      CHIP="${2:?missing chip name (esp8266 or esp32)}"
      shift 2
      ;;
    --fs)
      MODE="fs"
      shift
      ;;
    --all)
      MODE="all"
      shift
      ;;
    --compile-only)
      MODE="compile"
      shift
      ;;
    *)
      echo "Usage: $0 [--chip esp8266|esp32] [--fs | --all | --compile-only]" >&2
      exit 2
      ;;
  esac
done

case "$CHIP" in
  esp8266)
    FQBN="esp8266:esp8266:nodemcuv2:xtal=160,eesz=4M2M,ip=hb2f,vt=flash,mmu=4816H,baud=921600"
    ;;
  esp32)
    FQBN="esp32:esp32:esp32:PartitionScheme=custom"
    ;;
  *)
    echo "Unsupported chip: $CHIP (expected esp8266 or esp32)" >&2
    exit 2
    ;;
esac

BUILD_DIR=".tmp/build/$CHIP"

if [ "$MODE" = "compile" ]; then
  arduino-cli compile --fqbn "$FQBN" --build-path "$BUILD_DIR" --warnings all .
  exit 0
fi

WAS_ACTIVE=0
if [ "$(systemctl is-active termlet-console.service 2>/dev/null || true)" = "active" ]; then
  WAS_ACTIVE=1
fi

restore_bridge() {
  if [ "$WAS_ACTIVE" = "1" ]; then
    sudo -n systemctl start termlet-console.service || sudo systemctl start termlet-console.service
  fi
}

if [ "$WAS_ACTIVE" = "1" ]; then
  sudo -n systemctl stop termlet-console.service || sudo systemctl stop termlet-console.service
  trap restore_bridge EXIT
fi

case "$MODE" in
  fw)
    arduino-cli compile --fqbn "$FQBN" --build-path "$BUILD_DIR" --warnings all --upload -p "$PORT" .
    ;;
  fs)
    ESP_PORT="$PORT" ./upload-fs.sh --chip "$CHIP"
    ;;
  all)
    arduino-cli compile --fqbn "$FQBN" --build-path "$BUILD_DIR" --warnings all --upload -p "$PORT" .
    ESP_PORT="$PORT" ./upload-fs.sh --chip "$CHIP"
    ;;
esac
