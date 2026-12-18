#!/usr/bin/env bash
# Build ESP8266 and ESP32 firmware binaries, LittleFS images, merged single-file
# binaries, and firmware/manifest.json for the browser flasher and CLI downloads.
#
# Usage: ./scripts/build-release.sh [output-dir]
set -euo pipefail
cd "$(dirname "$0")/.."

OUT_DIR="${1:-.tmp/release-firmware}"
mkdir -p "$OUT_DIR"

FQBN_ESP8266="esp8266:esp8266:nodemcuv2:xtal=160,eesz=4M2M,ip=hb2f,vt=flash,mmu=4816H,baud=921600"
FQBN_ESP32="esp32:esp32:esp32:PartitionScheme=custom"

WORK="$(mktemp -d)"
FS_DIR=""
cleanup() {
  rm -rf "$WORK"
  if [ -n "$FS_DIR" ] && [ -d "$FS_DIR" ]; then
    rm -rf "$(dirname "$FS_DIR")"
  fi
}
trap cleanup EXIT

echo "=== Building LittleFS payload ==="
FS_DIR="$(./upload-fs.sh --build | tail -n 1)"

echo "=== Compiling ESP8266 firmware ==="
arduino-cli compile --fqbn "$FQBN_ESP8266" --build-path ".tmp/build/esp8266" --warnings all .
cp ".tmp/build/esp8266/termlet.ino.bin" "$OUT_DIR/esp8266-app.bin"

MKLITTLEFS_8266="$(ls ~/.arduino15/packages/esp8266/tools/mklittlefs/*/mklittlefs | tail -1)"
"$MKLITTLEFS_8266" -c "$FS_DIR" -b 8192 -p 256 -s $((0x1FA000)) "$WORK/esp8266-fs.bin"
gzip -9 -n -c "$WORK/esp8266-fs.bin" > "$OUT_DIR/esp8266-fs.bin.gz"

echo "=== Compiling ESP32 firmware ==="
arduino-cli compile --fqbn "$FQBN_ESP32" --build-path ".tmp/build/esp32" --warnings all .
cp ".tmp/build/esp32/termlet.ino.bootloader.bin" "$OUT_DIR/esp32-bootloader.bin"
cp ".tmp/build/esp32/termlet.ino.partitions.bin" "$OUT_DIR/esp32-partitions.bin"
cp ".tmp/build/esp32/boot_app0.bin" "$OUT_DIR/esp32-boot_app0.bin"
cp ".tmp/build/esp32/termlet.ino.bin" "$OUT_DIR/esp32-app.bin"

MKLITTLEFS_32="$(ls ~/.arduino15/packages/esp32/tools/mklittlefs/*/mklittlefs | tail -1)"
"$MKLITTLEFS_32" -c "$FS_DIR" -b 4096 -p 256 -s $((0x60000)) "$WORK/esp32-fs.bin"
gzip -9 -n -c "$WORK/esp32-fs.bin" > "$OUT_DIR/esp32-fs.bin.gz"

echo "=== Merging single-file binaries and writing manifest.json ==="
VERSION="$(git describe --tags --exact-match 2>/dev/null || echo "v1.0-$(git rev-parse --short HEAD 2>/dev/null || echo dev)")"
BUILD_DATE="$(date -u '+%b %-d')"

python3 - "$OUT_DIR" "$WORK" "$VERSION" "$BUILD_DATE" <<'PY'
import json, pathlib, sys

out_dir = pathlib.Path(sys.argv[1])
work_dir = pathlib.Path(sys.argv[2])
version = sys.argv[3]
build_date = sys.argv[4]

def merge_bins(dest: pathlib.Path, segments: list[tuple[int, pathlib.Path]]) -> None:
    end = max(offset + path.stat().st_size for offset, path in segments)
    buf = bytearray(b"\xff") * end
    for offset, path in segments:
        data = path.read_bytes()
        buf[offset : offset + len(data)] = data
    dest.write_bytes(buf)

def format_size(num_bytes: int) -> str:
    if num_bytes >= 1024 * 1024:
        return f"{num_bytes / (1024 * 1024):.2f} MB"
    return f"{round(num_bytes / 1024)} KB"

merge_bins(
    out_dir / "termlet-esp8266.bin",
    [
        (0x000000, out_dir / "esp8266-app.bin"),
        (0x200000, work_dir / "esp8266-fs.bin"),
    ],
)

merge_bins(
    out_dir / "termlet-esp32.bin",
    [
        (0x001000, out_dir / "esp32-bootloader.bin"),
        (0x008000, out_dir / "esp32-partitions.bin"),
        (0x00E000, out_dir / "esp32-boot_app0.bin"),
        (0x010000, out_dir / "esp32-app.bin"),
        (0x390000, work_dir / "esp32-fs.bin"),
    ],
)

esp8266_dl = (out_dir / "esp8266-app.bin").stat().st_size + (out_dir / "esp8266-fs.bin.gz").stat().st_size
esp32_dl = (
    (out_dir / "esp32-bootloader.bin").stat().st_size
    + (out_dir / "esp32-partitions.bin").stat().st_size
    + (out_dir / "esp32-boot_app0.bin").stat().st_size
    + (out_dir / "esp32-app.bin").stat().st_size
    + (out_dir / "esp32-fs.bin.gz").stat().st_size
)

manifest = {
    "version": version,
    "date": build_date,
    "chips": {
        "esp8266": {
            "name": "ESP8266",
            "price": "$3",
            "board": "Wemos D1 mini, NodeMCU",
            "size": format_size(esp8266_dl),
            "baudrate": 460800,
            "bin": "termlet-esp8266.bin",
            "mergedPath": "firmware/termlet-esp8266.bin",
            "parts": [
                {"address": 0x000000, "path": "firmware/esp8266-app.bin"},
                {"address": 0x200000, "path": "firmware/esp8266-fs.bin.gz", "gzip": True},
            ],
        },
        "esp32": {
            "name": "ESP32",
            "price": "$5",
            "board": "ESP32 DevKit V1",
            "size": format_size(esp32_dl),
            "baudrate": 921600,
            "bin": "termlet-esp32.bin",
            "mergedPath": "firmware/termlet-esp32.bin",
            "parts": [
                {"address": 0x001000, "path": "firmware/esp32-bootloader.bin"},
                {"address": 0x008000, "path": "firmware/esp32-partitions.bin"},
                {"address": 0x00E000, "path": "firmware/esp32-boot_app0.bin"},
                {"address": 0x010000, "path": "firmware/esp32-app.bin"},
                {"address": 0x390000, "path": "firmware/esp32-fs.bin.gz", "gzip": True},
            ],
        },
    },
}

(out_dir / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
print(json.dumps(manifest, indent=2))
PY

ls -lh "$OUT_DIR"
