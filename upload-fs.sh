#!/usr/bin/env bash
# Build the web files and write them to the board's LittleFS partition.
#   ./upload-fs.sh [--chip esp8266|esp32] [--build]
set -euo pipefail
cd "$(dirname "$0")"

CHIP="${CHIP:-esp8266}"
BUILD_ONLY=0

while [ $# -gt 0 ]; do
  case "$1" in
    --chip)
      CHIP="${2:?missing chip name (esp8266 or esp32)}"
      shift 2
      ;;
    --build)
      BUILD_ONLY=1
      shift
      ;;
    *)
      echo "Usage: $0 [--chip esp8266|esp32] [--build]" >&2
      exit 2
      ;;
  esac
done

OUT=$(mktemp -d)
trap '[ "${KEEP:-}" ] || rm -rf "$OUT"' EXIT

build() {
  mkdir -p "$OUT/fs"
  cp -r data/. "$OUT/fs/"
  find "$OUT/fs" -path "$OUT/fs/vendor" -prune -o -type f \( -name '*.html' -o -name '*.css' -o -name '*.js' -o -name '*.svg' \) -print0 | xargs -0 gzip -9 -n
  (cd relay && npx --yes wrangler deploy --dry-run --minify --outdir "$OUT/relay" >/dev/null)
  cp "$OUT/relay/index.js" "$OUT/fs/relay.js"
  target/make-installer.sh >"$OUT/fs/target.sh"
  git rev-parse --short HEAD 2>/dev/null | tr -d '\n' >"$OUT/fs/version" || true
  date +-%s >>"$OUT/fs/version"
  du -ab "$OUT/fs" | sort -n | tail -n 20
}

flash_esp8266() {
  local port="${ESP_PORT:-/dev/ttyUSB0}"
  local mklittlefs esptool_py
  mklittlefs=$(ls ~/.arduino15/packages/esp8266/tools/mklittlefs/*/mklittlefs | tail -1)
  esptool_py=$(ls ~/.arduino15/packages/esp8266/hardware/esp8266/*/tools/esptool/esptool.py | tail -1)
  "$mklittlefs" -c "$OUT/fs" -b 8192 -p 256 -s $((0x1FA000)) "$OUT/fs.bin"
  python3 "$esptool_py" --chip esp8266 --port "$port" --baud 460800 write_flash 0x200000 "$OUT/fs.bin"
}

flash_esp32() {
  local port="${ESP_PORT:-/dev/ttyUSB0}"
  local mklittlefs
  mklittlefs=$(ls ~/.arduino15/packages/esp32/tools/mklittlefs/*/mklittlefs | tail -1)
  "$mklittlefs" -c "$OUT/fs" -b 4096 -p 256 -s $((0x60000)) "$OUT/fs.bin"
  esptool --chip esp32 --port "$port" --baud 921600 write-flash 0x390000 "$OUT/fs.bin"
}

build
if [ "$BUILD_ONLY" = "1" ]; then
  KEEP=1
  echo "$OUT/fs"
else
  case "$CHIP" in
    esp8266) flash_esp8266 ;;
    esp32) flash_esp32 ;;
    *)
      echo "Unsupported chip: $CHIP (expected esp8266 or esp32)" >&2
      exit 2
      ;;
  esac
fi
