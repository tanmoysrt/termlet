# termlet

termlet gives you the console of a computer in a web browser. It is an ESP32 board on a USB cable, not a separate computer.

Plug the board into a USB port of the computer that you want to control. This computer is called the target. The board shows the target's login prompt in a browser terminal, at home or from anywhere.

## What it does

- **Terminal in the browser.** You sign in to the target as on a local screen. Several terminals can be open at the same time. A new terminal shows the last 8 KB of output.
- **Two ways to connect.**
  - *Home network only:* open `termlet.local` and sign in with a password.
  - *From anywhere:* open your own `workers.dev` address and sign in with a passkey. The board connects out to a relay on your Cloudflare account. You do not open ports on your router.
- **Target status.** The console shows when the target is online. When it stops answering, a card tells you, with a Connect button.
- **Restart and power off.** The target menu restarts or stops the target. Each action asks for a second tap.
- **Wake-on-LAN.** Pick the target's network card, a device found on your network, or a MAC address. Then the Wake button turns on the target. This is off until you set it.
- **Setup from a phone.** The board starts a Wi-Fi hotspot called `termlet-1.0`. The setup page joins your Wi-Fi network, creates the password or deploys the relay, and adds the first passkey.
- **Reset.** Hold the BOOT button for 10 seconds to start setup again. Progress prints to open terminals before the board restarts.

## How it works

```
browser ── Wi-Fi ──▶ ESP32 ── USB serial ──▶ target: bridge ──▶ login prompt
browser ── HTTPS ──▶ Cloudflare relay ◀── WSS (board connects out) ── ESP32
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

An ESP32 dev board with a USB serial chip (CP2102 or CH340) and 4 MB of flash. The firmware uses about 1.36 MB of the 1.75 MB app slot and 64 KB of RAM. The web files use about 195 KB of the 384 KB file system.

To keep the board cool, the radio sleeps between beacons while no terminal is open. The CPU runs at 160 MHz.

## Build & test

Requirements: `arduino-cli` with the ESP32 core 4.0, Node.js (for `wrangler` and relay tests), Python 3, and `esptool`.

```bash
arduino-cli compile --upload -p /dev/ttyUSB0 .   # firmware, with partitions.csv
./upload-fs.sh                                    # web files, relay.js and target.sh
```

Run unit tests and dry-run builds locally:

```bash
arduino-cli compile .
./upload-fs.sh --build
node --test relay/test/relay.test.js
python3 -m unittest target/test_console.py
```

Stop the bridge on the target (`systemctl stop termlet-console`) before you flash, because it holds the serial port.

## Repository layout

| Path | Contents |
|---|---|
| `termlet.ino` | Composition root: mode selection and main loop |
| `src/core/` | Hardware config, NVS settings, JSON builder, cookies, BOOT reset |
| `src/network/` | Wi-Fi link, captive-portal hotspot, ARP LAN scanner, Wake-on-LAN |
| `src/console/` | UART serial bridge, 8 KB history ring buffer, target heartbeat & SysRq |
| `src/relay/` | Cloudflare REST client, async Worker deployer, outbound WSS tunnel |
| `src/web/` | Password auth, HTTP server, guided setup API |
| `data/` | Browser UI (ES modules, stylesheets, vendored xterm.js & qrcode.js) |
| `relay/` | Cloudflare Worker relay: passkeys, sessions, HTTP/terminal multiplexing |
| `target/` | Linux serial-to-PTY bridge, systemd units, SELinux policy, installer |
| `docs/` | Architecture and protocol reference |
