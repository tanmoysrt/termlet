<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/logo-dark.svg">
    <img src="docs/logo-light.svg" alt="termlet" width="210">
  </picture>
</p>

<p align="center"><b>A $3 remote Linux console over USB.</b></p>

<p align="center"><a href="https://termlet.tanmoysarkar.me">termlet.tanmoysarkar.me</a> · <a href="docs/setup.md">Setup guide</a> · <a href="#how-it-works">How it works</a> · <a href="#hardware">Hardware</a> · <a href="docs/architecture.md">Architecture</a></p>

<p align="center"><img src="https://img.shields.io/badge/ESP8266-~%243-16A34A?style=flat" alt="ESP8266 ~$3"> <img src="https://img.shields.io/badge/ESP32-~%245-18181B?style=flat" alt="ESP32 ~$5"> <img src="https://img.shields.io/badge/Relay-Cloudflare%20Workers-F38020?logo=cloudflare&logoColor=white" alt="Cloudflare Workers"> <a href="LICENSE"><img src="https://img.shields.io/badge/License-MIT-71717A?style=flat" alt="MIT License"></a></p>

---

**termlet** turns a $3 ESP8266 or $5 ESP32 into a remote console for any Linux machine. Plug the board into a USB port and open a Linux login prompt in your browser over Wi-Fi, even when SSH stops answering.

> [!WARNING]
> termlet is a proof of concept, and an LLM helped write much of the code. Please review it and test it on your own setup first. Bug reports and fixes are welcome.

Use it on your home network with a password, or connect remotely through your own free Cloudflare Worker with passkeys. You do not need an HDMI capture card, a Raspberry Pi, or open router ports.

| | |
|---|---|
| **Browser terminal** | Open a full-screen Linux shell in your browser with multiple tabs and recent output replay. |
| **Home or anywhere** | Stay local at `termlet.local` with a password, or deploy your own free Cloudflare Worker with passkeys. |
| **Wake and rescue** | Send Wake-on-LAN magic packets, check target status, or trigger kernel `SysRq` reboot and power-off. |
| **Phone-friendly setup** | Join the `termlet-1.0` hotspot to pick Wi-Fi, deploy the relay, and add your first passkey. |
| **One unified codebase** | Runs the same features on both a ~$3 ESP8266 and a ~$5 ESP32. |

## How it works

<p align="center">
  <img src="docs/how-it-works.png" alt="termlet architecture: Browser connects over Wi-Fi or Cloudflare Workers to the ESP8266/ESP32 board, which bridges USB serial to a Linux target" width="840">
</p>

A small Python bridge on the Linux target connects the USB serial port to a PTY login prompt (`agetty`). It also carries target status and window resize events over the same serial stream.

## Hardware

| Board | Typical cost | Notes |
|---|---|---|
| **ESP8266** (NodeMCU / Wemos D1 Mini, 4 MB) | ~$3 | Full web UI, Cloudflare passkey relay, Wake-on-LAN, 2 KB scrollback |
| **ESP32** (DevKit CP2102 / CH340, 4 MB) | ~$5 | Same features, dual-core, 8 KB scrollback |

## Quick start

Flash an ESP8266 or ESP32 directly from your browser at **[termlet.tanmoysarkar.me](https://termlet.tanmoysarkar.me/#flash)**, or build from source:

```bash
./flash.sh --all                 # Flash ESP8266 (default)
./flash.sh --chip esp32 --all    # Flash ESP32
```

Then join **`termlet-1.0`** Wi-Fi and follow the guided setup. See [docs/setup.md](docs/setup.md) for flashing, target setup, recovery, and limits, or [docs/architecture.md](docs/architecture.md) for protocol and module internals.

## License

[MIT](LICENSE)
