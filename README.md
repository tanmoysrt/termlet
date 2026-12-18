# termlet

termlet gives you the console of a computer in a web browser. It runs on a ~$3 ESP8266 or ~$5 ESP32 board on a USB cable, not a separate computer.

Plug the board into a USB port of the computer that you want to control. This computer is called the target. The board shows the target's login prompt in a browser terminal, at home or from anywhere.

## What it does

- **Terminal in the browser.** You sign in to the target as on a local screen. Several terminals can be open at the same time. A new terminal shows the last 2 KB (ESP8266) or 8 KB (ESP32) of output.
- **Two ways to connect.**
  - *Home network only:* open `termlet.local` and sign in with a password.
  - *From anywhere:* open your own `workers.dev` address and sign in with a passkey. The board connects out to a relay on your Cloudflare account. You do not open ports on your router.
- **Target status.** The console shows when the target is online. When it stops answering, a card tells you, with a Connect button.
- **Restart and power off.** The target menu restarts or stops the target. Each action asks for a second tap.
- **Wake-on-LAN.** Pick the target's network card, a device found on your network, or a MAC address. Then the Wake button turns on the target. This is off until you set it.
- **Setup from a phone.** The board starts a Wi-Fi hotspot called `termlet-1.0`. The setup page joins your Wi-Fi network, creates the password or deploys the relay, and adds the first passkey.
- **Reset.** Hold the FLASH (ESP8266) or BOOT (ESP32) button for 10 seconds to start setup again. Progress prints to open terminals before the board restarts.

## How it works

```
browser ── Wi-Fi ──▶ ESP8266 / ESP32 ── USB serial ──▶ target: bridge ──▶ login prompt
browser ── HTTPS ──▶ Cloudflare relay ◀── WSS (board connects out) ── ESP8266 / ESP32
```

1. On the target, a small bridge program owns the USB serial port. It gives a login prompt to the board.
2. The board sends the serial output to each open terminal and sends your keys back.
3. Status and commands go in the same serial stream as hidden escape sequences. The bridge reports the target's name and network cards every 5 seconds. The board sends terminal sizes and restart commands.
4. In "From anywhere" mode, the board keeps one connection open to the relay. The relay is a Cloudflare Worker with one Durable Object. It holds the passkeys and passes the web page and the terminals to the board.

The board deploys the relay itself during setup. It needs a Cloudflare API token with the Workers Scripts edit permission once. Delete the token after setup.

For module boundaries, FreeRTOS tasks, wire protocols, and security internals, see [docs/architecture.md](docs/architecture.md).

## Set up

1. Flash the firmware and the web files (see [Build](#build)).
2. Plug the board into the target.
3. Join the `termlet-1.0` hotspot and follow the setup page.
4. On the target, run the installer that the console shows:

   ```bash
   curl -fsSL https://<your address>/target.sh | sudo bash
   ```

   The installer adds the bridge, the login prompt service and an SELinux module. It also turns on Wake-on-LAN in NetworkManager. To install from this folder instead, run `sudo ./target/install.sh`.

## Limits

- The console starts when Linux starts. You cannot see the BIOS or the boot menu.
- Restart and Power off go through the bridge. They do not work when the target is frozen.
- Wake-on-LAN over Wi-Fi wakes the target from sleep only. Wired Wake-on-LAN also needs the BIOS setting.
- The board gets its power from the target's USB port. When the target is off, the board is off too, unless it has a separate power supply.
- The device list for Wake-on-LAN shows IP and MAC addresses, not device names.

## Hardware

One firmware codebase supports both 4 MB boards:

- **ESP8266** (NodeMCU / Wemos D1 Mini, 4 MB flash, 160 MHz): ~505 KB flash (48%), ~39 KB static RAM (48%), 4M2M LittleFS (~203 KB used).
- **ESP32** (DevKit CP2102 / CH340, 4 MB flash): custom partition table (`partitions.csv`), 8 KB scrollback buffer, LittleFS (~203 KB used).

To keep the board cool, the radio sleeps between beacons while no terminal or HTTP transfer is active.

## Build

Requirements: `arduino-cli` with `esp8266:esp8266` (3.1+) and/or `esp32:esp32` (4.0+), Node.js (for `wrangler`), and `esptool`.

```bash
./flash.sh --all                 # ESP8266 (default): firmware + LittleFS
./flash.sh --chip esp32 --all    # ESP32: firmware (partitions.csv) + LittleFS
```

`./flash.sh` automatically pauses and restarts `termlet-console.service` if it is running on the same machine, and also supports `--fs` and `--compile-only`.

## Repository layout

| Path | Contents |
|---|---|
| `termlet.ino` | Composition root: mode selection and main loop |
| `src/core/` | Hardware config, ESP8266/ESP32 `Platform.h` adapter, persistent storage, streaming JSON, cookies, reset button |
| `src/network/` | Wi-Fi link, captive-portal hotspot, cooperative ARP LAN scanner, Wake-on-LAN |
| `src/console/` | UART serial bridge, history ring buffer, lossless flow control, target heartbeat & SysRq |
| `src/relay/` | Cloudflare REST client, cooperative Worker deployer, batched WSS client & tunnel |
| `src/web/` | Password auth (PBKDF2), HTTP server & in-process tunnel dispatch, guided setup API |
| `data/` | Browser UI (ES modules, stylesheets, vendored xterm.js & qrcode.js) |
| `relay/` | Cloudflare Worker relay: passkeys, sessions, HTTP/terminal multiplexing |
| `target/` | Linux serial-to-PTY bridge, systemd units, SELinux policy, installer |
| `docs/` | Architecture and protocol reference |
