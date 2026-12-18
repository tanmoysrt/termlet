# termlet Architecture

termlet turns an ESP32 board into a USB serial console server with a browser UI. It has four
components:

1. **ESP32 firmware** (`termlet.ino`, `src/`) — owns Wi-Fi, UART0, local HTTP/WebSocket serving,
   Cloudflare Worker deployment, and the outbound relay tunnel.
2. **Browser web UI** (`data/`) — gzipped static assets served from LittleFS using native ES
   modules and vendored `xterm.js` / `qrcode.js`.
3. **Cloudflare Worker relay** (`relay/`) — single-board Durable Object handling passkey
   authentication and multiplexing browser traffic over one outbound WSS connection.
4. **Target serial bridge** (`target/`) — Python daemon on the controlled Linux host bridging the
   USB serial port to a PTY for `agetty`.

---

## Operating Modes

Exactly one ingress path is active at boot, chosen in `termlet.ino`:

| Mode | Active when | HTTP listener | Terminal transport | Auth gate |
|---|---|---|---|---|
| **Setup** | `!settings.isSetupComplete()` | `0.0.0.0:80` + SoftAP (`termlet-1.0`) | None (tunnel only during passkey enrollment) | Exclusive `termlet_setup` claim cookie (5 min idle timeout) |
| **Home** | `setupComplete && Home` | `0.0.0.0:80` + mDNS (`termlet.local`) | Local WebSocket on port `81` | Salted PBKDF2 password + `termlet` RAM session cookie |
| **Anywhere** | `setupComplete && Anywhere` | `127.0.0.1:80` (loopback only) | Outbound WSS tunnel to Cloudflare Relay | WebAuthn passkeys + `__Host-termlet` cookie on Relay |

---

## Firmware Module Layout

```
termlet.ino                      Composition root (setup/loop + BOOT reset display)
src/
  core/
    Config.h                     Pins, ports, baud rate, NVS namespace, protocol markers
    TlsBundle.h                  Embedded Mozilla root CA certificate bundle symbols
    Json.{h,cpp}                 Zero-DOM JSON escaping and ObjectBuilder
    HttpCookies.{h,cpp}          Exact cookie header extraction
    Settings.{h,cpp}             NVS persistence ("termlet" namespace)
    ResetButton.{h,cpp}          10 s BOOT hold detector (GPIO 0)
  network/
    WifiLink.{h,cpp}             Station link, captive-portal SoftAP, mDNS, modem sleep, TX power
    LanScanner.{h,cpp}           Background ARP subnet sweep and Wake-on-LAN UDP broadcast
  console/
    SerialBridge.{h,cpp}         UART0 I/O, 8 KB ring buffer, escape demux, port 81 WS server
    Target.{h,cpp}               Target heartbeat state, NIC list, probe & SysRq commands
  relay/
    CloudflareClient.{h,cpp}     Minimal HTTPS/1.0 client for api.cloudflare.com
    RelayDeployer.{h,cpp}        Async Worker deployment state machine
    Tunnel.{h,cpp}               Outbound WSS tunnel & HTTP/terminal stream multiplexer
  web/
    Auth.{h,cpp}                 PBKDF2-HMAC-SHA256, exponential lockout, RAM session table
    WebUi.{h,cpp}                HTTP routes, security headers, ETag static serving, WS control API
    SetupApi.{h,cpp}             Guided setup state machine and browser claim lock
```

### FreeRTOS Tasks & Concurrency Model

| Task | Entry point | Stack | Responsibilities |
|---|---|---|---|
| `loopTask` | `loop()` | Core default | `WifiLink`, `WebUi`, `SerialBridge`, `SetupApi`, `ResetButton`, `Settings`, `Auth` |
| `tunnel` | `Tunnel::runTask()` | 8 KB | Outbound WSS socket, loopback HTTP stream proxying, remote terminal streaming |
| `deploy` | `RelayDeployer::runDeployment()` | 10 KB | Short-lived Cloudflare REST API calls during setup |
| `lan-scan` | `LanScanner::runSweep()` | 4 KB | Short-lived batched lwIP ARP requests via `tcpip_api_call` |

Cross-task synchronization boundaries:

- **`SerialBridge::historyLock_`**: guards the 8 KB ring buffer read by `Tunnel` (`readHistory`) and written by `loopTask`.
- **`Tunnel::outputBuffer_`**: lock-free FreeRTOS `StreamBufferHandle_t` (4 KB) passing serial output from `loopTask` to `tunnel`.
- **`Target::lock_`**: guards target hostname, NIC list, and heartbeat timestamp shared between `loopTask` and `tunnel`.
- **`Tunnel::setupLock_`**: guards setup enrollment state (`code`, `enrolledPasskey`, `resetConfirmed`).
- **`RelayDeployer::lock_`** and **`LanScanner::lock_`**: guard shared task state polled by `WebUi` / `SetupApi`.
- **`Settings`** and **`Auth`** are mutated only on `loopTask`; `WebUi::handleControlMessage()` only reads `Settings` and calls thread-safe `Target` / static `LanScanner` methods.

UART0 is wired directly to the target's console. Firmware code must never write debug logs to `Serial`.

---

## Wire Protocols

### 1. Serial In-Band Control Framing (ESP32 <-> Target)

Control frames share the UART stream with normal terminal bytes using APC escape sequences:

```
ESC _ termlet ; <command> [; <arg> ...] ESC \
```

| Direction | Frame | Meaning |
|---|---|---|
| Target -> Board | `hi;<hostname>;<cards>` | Sent every 5 s (and on `ping`). `<cards>` is up to 4 comma-separated `wired-<12hex>` / `wifi-<12hex>` entries. |
| Board -> Target | `ping` | Request an immediate `hi` heartbeat. |
| Board -> Target | `resize;<rows>;<cols>` | Update PTY window size via `TIOCSWINSZ`. |
| Board -> Target | `sysrq;reboot` / `sysrq;off` | Write `s`, `u`, `b`/`o` to `/proc/sysrq-trigger` (1 s apart). |

Both endpoints strip valid frames from console output and hold partial marker prefixes briefly
(30 ms on ESP32, 50 ms on target) before flushing lone `ESC` bytes as normal terminal traffic.
`target/console` rewrites any PTY output containing `\x1b_termlet;` to `\x1b_termlex;` so target
programs cannot spoof board heartbeats.

### 2. Relay Multiplexing Protocol (Cloudflare Relay <-> ESP32)

All traffic on `/_board` uses binary WebSocket frames (`relay/src/frames.js` & `src/relay/Tunnel.cpp`):

```
Byte 0        Byte 1..2 (big-endian)    Byte 3..N (<= 1024 B)
+-----------+-------------------------+-----------------------+
| FrameType | Stream ID (uint16)      | Payload               |
+-----------+-------------------------+-----------------------+
```

- **Stream IDs**: `0` = control JSON, `1..1023` = browser terminals, `1024..65535` = HTTP/1.1 streams.
- **Frame types**: `1=HTTP_OPEN`, `2=DATA`, `3=CLOSE`, `4=TERM_OPEN`, `5=TERM_BIN`, `6=TERM_TEXT`, `7=CONTROL`.
- **Early HTTP close**: ESP32 `WebServer` keeps TCP connections open for up to 5 s after answering. Both `Tunnel` and `HttpResponseReader` parse `Content-Length` and close the stream as soon as the final body byte arrives.

### 3. Browser Terminal WebSocket Protocol

- **Binary frames**: raw terminal I/O (UTF-8 keystrokes / VT100 output).
- **Text frames**: browser sends `""` (initial sync), `"p<seq>"` (latency ping), `"c"` (probe target), `"r"` (restart), `"o"` (power off), or `"w"` (Wake-on-LAN). The board replies with a JSON status snapshot containing `n`, `mode`, `ssid`, `ip`, `host`, `rssi`, `up`, `heap`, `minHeap`, `target`, `wol`, and optional `act`/`ok`.

---

## Security Model

- **Setup mode**: The first browser requesting `GET /api/setup` receives an `HttpOnly; SameSite=Strict` claim cookie (`termlet_setup`). Other browsers see `"busy"` until 5 idle minutes elapse. The Cloudflare API token is held in RAM only and cleared as soon as deployment finishes or is cancelled.
- **Home mode**: Passwords are stored as PBKDF2-HMAC-SHA256 (10,000 iterations, 16-byte random salt) in NVS. Five failed attempts trigger exponential lockout (30 s doubling up to 1 hour). Sessions live in an 8-slot RAM ring buffer; rebooting invalidates all sessions.
- **Anywhere mode**: The ESP32 binds its HTTP server to `127.0.0.1` only. All internet traffic terminates at the Cloudflare Worker, which enforces WebAuthn passkeys (ES256/RS256 with required user verification) and `__Host-termlet` cookies (SHA-256 hashed in Durable Object storage). Only `/_board` (constant-time Bearer token check), `/_auth/*` (Origin-checked and IP rate-limited), and `/target.sh` bypass browser session checks.
- **Recovery**: Holding `BOOT` (GPIO 0) for 10 s clears mode, relay, and password keys from NVS while preserving Wi-Fi credentials, then restarts into setup.
