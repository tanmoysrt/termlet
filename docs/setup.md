# Setup guide

This guide shows you how to flash the board, connect it to Wi-Fi, choose local or remote access, and install the Linux bridge.

## 1. Requirements

- **Board**: 4 MB **ESP8266** (NodeMCU / Wemos D1 Mini) or 4 MB **ESP32** (DevKit with CP2102 or CH340).
- **Build tools**: `arduino-cli` with `esp8266:esp8266` (3.1+) or `esp32:esp32` (4.0+), Node.js (for `wrangler`), and `esptool`.
- **Target**: Linux machine with `systemd` and `python3`.

## 2. Build and flash

Plug the board into your computer over USB, then run:

```bash
# ESP8266 (default): flashes firmware and LittleFS web UI
./flash.sh --all

# ESP32: flashes firmware (with partitions.csv) and LittleFS web UI
./flash.sh --chip esp32 --all
```

Other flags:

- `./flash.sh`: firmware only
- `./flash.sh --fs`: LittleFS web UI, `relay.js`, and `target.sh` only
- `./flash.sh --compile-only`: compile without flashing
- `ESP_PORT=/dev/ttyUSB1 ./flash.sh`: override serial port (defaults to `/dev/ttyUSB0`)

If `termlet-console.service` is already running on the machine you are flashing from, `./flash.sh` stops it before touching the serial port and starts it again afterward.

## 3. Configure the board

1. Plug the flashed board into a USB port on the target Linux machine.
2. Join the **`termlet-1.0`** Wi-Fi hotspot from your phone or laptop and open **`http://192.168.4.1`**.
3. Connect the board to your Wi-Fi network and pick an access mode:
   - **Home network only**: sets a password and serves the console at `http://termlet.local`.
   - **From anywhere**: paste a Cloudflare API token with *Workers Scripts: Edit* permission once. The board deploys its own Cloudflare Worker relay, walks you through adding a passkey, and gives you a private `workers.dev` address. Delete the API token once setup finishes.

## 4. Install the target bridge

Open your console URL and run the one-line installer shown on screen:

```bash
curl -fsSL https://<your-address>/target.sh | sudo bash
```

To install directly from a local clone instead:

```bash
sudo ./target/install.sh
```

The installer sets up:

- `/usr/local/lib/termlet/console`: Python serial-to-PTY bridge
- `termlet-console.service` and `termlet-getty.service`: `systemd` units providing the login prompt
- `termlet.pp`: SELinux policy module (when SELinux is enabled)
- NetworkManager Wake-on-LAN magic-packet support

## Recovery and reset

- Hold **FLASH** (ESP8266) or **BOOT** (ESP32) on the board for **10 seconds** to reset setup. Progress prints in open terminals before the board restarts into `termlet-1.0`. Saved Wi-Fi credentials are kept so you can quickly switch modes or add passkeys again.

## Limits

- The console starts once Linux boots. It does not capture BIOS or bootloader screens.
- Restart and Power off go through the target bridge (`SysRq`) and do not work if the kernel is hard-locked.
- Wake-on-LAN over Wi-Fi wakes the machine from sleep only. Wired Wake-on-LAN also requires enabling it in BIOS.
- When the board draws power from the target USB port, shutting down the target turns off the board. Use an always-on USB port or an external USB power supply if you need Wake-on-LAN from power-off.
