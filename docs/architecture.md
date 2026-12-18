# termlet Architecture

termlet turns an ESP8266 or ESP32 board into a USB serial console server with a browser UI. It has
four components:

1. **ESP8266 / ESP32 firmware** (`termlet.ino`, `src/`) — owns Wi-Fi, UART0, local HTTP/WebSocket
   serving, Cloudflare Worker deployment, and the outbound relay tunnel.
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
| **Anywhere** | `setupComplete && Anywhere` | In-process dispatch via `WebUi::prepareTunnelHttp()` (no port 80 listener) | Outbound WSS tunnel to Cloudflare Relay | WebAuthn passkeys + `__Host-termlet` cookie on Relay |

---

## Firmware Module Layout

```
termlet.ino                      Composition root (setup/loop + reset button display)
src/
  core/
    Config.h                     Per-chip pins, buffer sizes, ports, baud rate, protocol markers
    Platform.h                   ESP8266 / ESP32 SDK adapter (HTTP, TLS, SHA-256, RNG, heap)
    TlsBundle.{h,cpp}            Cloudflare root CA bundle (BearSSL X509List / PEM)
    Json.{h,cpp}                 Zero-DOM JSON escaping, ObjectBuilder, and StreamParser
    HttpCookies.{h,cpp}          Exact cookie header extraction
    Storage.{h,cpp}              CRC32-checked 512 B store (EEPROM on ESP8266, NVS on ESP32)
    Settings.{h,cpp}             Typed board configuration backed by Storage
    ResetButton.{h,cpp}          10 s FLASH/BOOT hold detector (GPIO 0)
  network/
    WifiLink.{h,cpp}             Station link, captive-portal SoftAP, mDNS, NTP, sleep, TX power
    LanScanner.{h,cpp}           Cooperative ARP subnet sweep and Wake-on-LAN UDP broadcast
  console/
    SerialBridge.{h,cpp}         UART0 I/O, ring buffer, escape demux, flow control, port 81 WS
    Target.{h,cpp}               Target heartbeat state, NIC list, probe & SysRq commands
  relay/
    CloudflareClient.{h,cpp}     Streaming HTTPS/1.0 client for api.cloudflare.com
    RelayDeployer.{h,cpp}        Cooperative Worker deployment state machine
    WsClient.{h,cpp}             RFC 6455 WSS client with 4 KB multi-frame batching
    Tunnel.{h,cpp}               Outbound WSS tunnel & HTTP/terminal stream multiplexer
  web/
    Auth.{h,cpp}                 PBKDF2-HMAC-SHA256, exponential lockout, RAM session table
    WebUi.{h,cpp}                HTTP routes, security headers, ETag static serving, WS control API
    SetupApi.{h,cpp}             Guided setup state machine and browser claim lock
```

### Cooperative Execution Model

All modules run cooperatively from `loop()` so the same single-threaded code fits comfortably in
ESP8266's 80 KB DRAM and runs with zero lock contention on ESP32:

- **`SerialBridge`** drains up to 4 KB bursts per tick with an 8 ms coalesce window and sends
  in-band `pause`/`resume` flow control to `target/console` when the UART RX buffer fills.
- **`WsClient`** batches outgoing frames into 4 KB TLS writes so BearSSL on ESP8266 pays one WAN
  RTT per 4 KB instead of per 512 B.
- **`Tunnel`** multiplexes up to 4 concurrent HTTP responses incrementally from LittleFS alongside
  live terminal streams, with a 25 s timeout for stalled streams.
- **`RelayDeployer`** and **`LanScanner`** advance one step/batch per tick so HTTP and terminal I/O
  stay responsive.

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
- **Streaming HTTP responses**: `Tunnel` dispatches HTTP requests in-process via `WebUi::prepareTunnelHttp()`, packing the response headers and initial LittleFS chunk into the first frame and streaming remaining bytes in 4 KB bursts.

### 3. Browser Terminal WebSocket Protocol

- **Binary frames**: raw terminal I/O (UTF-8 keystrokes / VT100 output).
- **Text frames**: browser sends `""` (initial sync), `"p<seq>"` (latency ping), `"c"` (probe target), `"r"` (restart), `"o"` (power off), or `"w"` (Wake-on-LAN). The board replies with a JSON status snapshot containing `n`, `mode`, `ssid`, `ip`, `host`, `rssi`, `up`, `heap`, `minHeap`, `target`, `wol`, and optional `act`/`ok`.

---

## Security Model

- **Setup mode**: The first browser requesting `GET /api/setup` receives an `HttpOnly; SameSite=Strict` claim cookie (`termlet_setup`). Other browsers see `"busy"` until 5 idle minutes elapse. The Cloudflare API token is held in RAM only and cleared as soon as deployment finishes or is cancelled.
- **Home mode**: Passwords are stored as PBKDF2-HMAC-SHA256 (10,000 iterations, 16-byte random salt) in persistent storage (EEPROM on ESP8266, NVS on ESP32). Five failed attempts trigger exponential lockout (30 s doubling up to 1 hour). Sessions live in an 8-slot RAM ring buffer; rebooting invalidates all sessions.
- **Anywhere mode**: The board skips binding a local HTTP server and dispatches tunneled requests in-process. All internet traffic terminates at the Cloudflare Worker, which enforces WebAuthn passkeys (ES256/RS256 with required user verification) and `__Host-termlet` cookies (SHA-256 hashed in Durable Object storage). Only `/_board` (constant-time Bearer token check), `/_auth/*` (Origin-checked and IP rate-limited), and `/target.sh` bypass browser session checks.
- **Recovery**: Holding `FLASH` / `BOOT` (GPIO 0) for 10 s clears mode, relay, and password fields from storage while preserving Wi-Fi credentials, then restarts into setup.
