#!/usr/bin/env bash
# Build the web files and write them to the board's LittleFS partition (the spiffs row of
# partitions.csv). Pages, scripts and styles are stored gzipped; the web server sends the .gz.
# relay.js is the Worker that setup deploys to Cloudflare, and target.sh the target's installer
# (target/ in one file, for curl); both are stored as is.
#   ./upload-fs.sh           build and flash
#   ./upload-fs.sh --build   build only, and print the image directory
set -euo pipefail
cd "$(dirname "$0")"

OFFSET=0x390000
SIZE=0x60000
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

flash() {
  local port="${ESP_PORT:-$(esp-port)}"
  local mklittlefs
  mklittlefs=$(ls ~/.arduino15/packages/esp32/tools/mklittlefs/*/mklittlefs | tail -1)
  "$mklittlefs" -c "$OUT/fs" -b 4096 -p 256 -s $((SIZE)) "$OUT/fs.bin"
  esptool --chip esp32 --port "$port" --baud 921600 write-flash "$OFFSET" "$OUT/fs.bin"
}

build
if [ "${1:-}" = "--build" ]; then
  KEEP=1
  echo "$OUT/fs"
else
  flash
fi
