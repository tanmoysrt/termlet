#pragma once
#include <Arduino.h>
#include <NetworkClient.h>
#include <Preferences.h>
#include <WebSocketsClient.h>
#include <freertos/stream_buffer.h>
#include <atomic>
#include <functional>
#include <memory>

#if __has_include("remote_secret.h")
#include "remote_secret.h"  // RELAY_HOST and RELAY_TOKEN, written by relay/board-config.sh; not in git
#endif

// The Mozilla CA bundle from the core, to check the relay's certificate.
extern const uint8_t CA_BUNDLE_START[] asm("_binary_x509_crt_bundle_start");
extern const uint8_t CA_BUNDLE_END[] asm("_binary_x509_crt_bundle_end");

// Remote access through the Cloudflare relay in relay/. The board keeps one outbound wss
// connection, and browser requests arrive on it as streams. HTTP streams are piped to this
// board's own web server over loopback. Terminal streams are attached to the serial console.
// It runs in its own task, so a slow or broken internet link never stalls the local console.
// Frames are [type u8][stream u16 big endian][payload], as in relay/src/frames.js.
class Tunnel {
 public:
  struct Hooks {
    std::function<String(const String &)> control;     // reply to a page's control message
    std::function<bool(const String &)> signedIn;      // check a Cookie header
    std::function<size_t(uint8_t *, size_t)> history;  // copy the console history, return its length
    std::function<void(const uint8_t *, size_t)> input;  // keys for the target
  };

  void begin(const Hooks &hooks) {
    hooks_ = hooks;
    loadConfig();
    if (host_.isEmpty() || token_.isEmpty()) return;
    output_ = xStreamBufferCreate(OUTPUT_BUFFER, 1);
    xTaskCreate([](void *self) { static_cast<Tunnel *>(self)->run(); }, "tunnel", 10240, this, 1, nullptr);
  }

  // From the loop task: connect only on Wi-Fi with the setup hotspot down.
  void setReady(bool ready) { ready_ = ready; }

  // From the loop task: console output for the remote terminals.
  void feed(const uint8_t *data, size_t len) {
    if (output_ && terminals_ > 0) xStreamBufferSend(output_, data, len, 0);
  }

  bool online() const { return online_; }

 private:
  enum : uint8_t { HTTP_OPEN = 1, DATA, CLOSE, TERM_OPEN, TERM_BIN, TERM_TEXT };
  static constexpr uint16_t FIRST_HTTP_STREAM = 1024;
  static constexpr int MAX_HTTP = 4;
  static constexpr int MAX_TERMINALS = 4;
  static constexpr size_t CHUNK = 1024;  // payload per frame; under 1400 the library masks a copy
  static constexpr size_t OUTPUT_BUFFER = 4096;
  static constexpr size_t HISTORY = 8192;
  static constexpr unsigned long RETRY_MS = 10000;

  struct HttpStream {
    uint16_t id = 0;
    NetworkClient client;
    String head;
    bool headDone = false;
    long left = -1;  // body bytes still to come; -1 when unknown
  };

  Hooks hooks_;
  String host_, token_;
  WebSocketsClient ws_;
  StreamBufferHandle_t output_ = nullptr;
  std::atomic<bool> ready_{false}, online_{false};
  std::atomic<int> terminals_{0};
  HttpStream http_[MAX_HTTP];
  uint16_t terms_[MAX_TERMINALS] = {0};
  uint8_t tx_[3 + CHUNK];

  void run() {
    ws_.onEvent([this](WStype_t type, uint8_t *data, size_t len) { onEvent(type, data, len); });
    ws_.setExtraHeaders(("Authorization: Bearer " + token_).c_str());
    ws_.beginSslWithBundle(host_.c_str(), 443, "/_board", CA_BUNDLE_START, CA_BUNDLE_END - CA_BUNDLE_START, "");
    ws_.setReconnectInterval(RETRY_MS);
    ws_.enableHeartbeat(15000, 5000, 2);
    for (;;) {
      if (ready_) {
        ws_.loop();
        pumpHttp();
        pumpOutput();
      } else if (online_) {
        ws_.disconnect();
      }
      vTaskDelay(pdMS_TO_TICKS(2));
    }
  }

  void onEvent(WStype_t type, uint8_t *data, size_t len) {
    if (type == WStype_CONNECTED) online_ = true;
    if (type == WStype_DISCONNECTED) {
      online_ = false;
      dropAll();
    }
    if (type == WStype_BIN && len >= 3) frame(data[0], (data[1] << 8) | data[2], data + 3, len - 3);
  }

  void frame(uint8_t type, uint16_t id, const uint8_t *data, size_t len) {
    HttpStream *s = id >= FIRST_HTTP_STREAM ? findHttp(id) : nullptr;
    switch (type) {
      case HTTP_OPEN: return openHttp(id);
      case DATA: if (s) s->client.write(data, len); return;
      case CLOSE: return s ? closeHttp(*s, false) : closeTerminal(id);
      case TERM_OPEN: return openTerminal(id, String((const char *)data, len));
      case TERM_BIN: if (isTerminal(id)) hooks_.input(data, len); return;
      case TERM_TEXT: if (isTerminal(id)) reply(id, String((const char *)data, len)); return;
    }
  }

  // HTTP: one loopback connection to port 80 for each stream.
  void openHttp(uint16_t id) {
    HttpStream *s = findHttp(0);
    if (!s || !s->client.connect(IPAddress(127, 0, 0, 1), 80, 1000)) return sendText(CLOSE, id, "busy");
    s->id = id;
  }

  void pumpHttp() {
    for (auto &s : http_) {
      if (!s.id) continue;
      int ready = s.client.available();
      if (ready > 0) {
        int n = s.client.read(tx_ + 3, min((size_t)ready, CHUNK));
        if (n <= 0) continue;
        send(DATA, s.id, n);
        if (complete(s, tx_ + 3, n)) closeHttp(s, true);
      } else if (!s.client.connected()) {
        closeHttp(s, true);
      }
    }
  }

  // The web server keeps a connection open for up to 5 s after it answers, and serves no one
  // else meanwhile. So end the stream as soon as Content-Length bytes of body have come.
  static bool complete(HttpStream &s, const uint8_t *data, size_t len) {
    size_t i = 0;
    while (!s.headDone && i < len) {
      s.head += (char)data[i++];
      s.headDone = s.head.endsWith("\r\n\r\n");
      if (s.head.length() > 2048) s.headDone = true;  // too long to track: wait for the close
    }
    if (!s.headDone) return false;
    if (s.head.length()) {
      s.left = contentLength(s.head);
      s.head = "";
    }
    if (s.left < 0) return false;
    s.left -= len - i;
    return s.left <= 0;
  }

  static long contentLength(String head) {
    head.toLowerCase();
    int at = head.indexOf("\r\ncontent-length:");
    return at < 0 ? -1 : head.substring(at + 17).toInt();
  }

  void closeHttp(HttpStream &s, bool tellRelay) {
    s.client.stop();
    if (tellRelay) send(CLOSE, s.id, 0);
    s = HttpStream();
  }

  HttpStream *findHttp(uint16_t id) {
    for (auto &s : http_)
      if (s.id == id) return &s;
    return nullptr;
  }

  // Terminals: the same checks as the local WebSocket on port 81.
  void openTerminal(uint16_t id, const String &cookie) {
    if (!hooks_.signedIn(cookie)) return sendText(CLOSE, id, "Sign in first");
    uint16_t *slot = findTerminal(0);
    if (!slot) return sendText(CLOSE, id, "Too many terminals");
    *slot = id;
    terminals_++;
    sendHistory(id);
    reply(id, "");
  }

  void closeTerminal(uint16_t id) {
    uint16_t *slot = findTerminal(id);
    if (!slot || !id) return;
    *slot = 0;
    terminals_--;
  }

  bool isTerminal(uint16_t id) { return id && findTerminal(id); }

  uint16_t *findTerminal(uint16_t id) {
    for (auto &t : terms_)
      if (t == id) return &t;
    return nullptr;
  }

  void sendHistory(uint16_t id) {
    std::unique_ptr<uint8_t[]> buf(new (std::nothrow) uint8_t[HISTORY]);
    if (!buf) return;
    size_t len = hooks_.history(buf.get(), HISTORY);
    for (size_t at = 0; at < len; at += CHUNK) {
      size_t n = min(CHUNK, len - at);
      memcpy(tx_ + 3, buf.get() + at, n);
      send(TERM_BIN, id, n);
    }
  }

  void pumpOutput() {
    if (!terminals_) return;
    size_t n = xStreamBufferReceive(output_, tx_ + 3, CHUNK, 0);
    if (!n) return;
    for (uint16_t id : terms_)
      if (id) send(TERM_BIN, id, n);
  }

  void reply(uint16_t id, const String &msg) {
    String out = hooks_.control(msg);
    if (!out.isEmpty()) sendText(TERM_TEXT, id, out);
  }

  // The board is off the relay: every stream is gone.
  void dropAll() {
    for (auto &s : http_)
      if (s.id) closeHttp(s, false);
    for (auto &t : terms_) t = 0;
    terminals_ = 0;
  }

  void sendText(uint8_t type, uint16_t id, const String &text) {
    size_t n = min((size_t)text.length(), CHUNK);
    memcpy(tx_ + 3, text.c_str(), n);
    send(type, id, n);
  }

  // Sends tx_ with len payload bytes already at tx_ + 3.
  void send(uint8_t type, uint16_t id, size_t len) {
    tx_[0] = type;
    tx_[1] = id >> 8;
    tx_[2] = id & 0xff;
    ws_.sendBIN(tx_, len + 3);
  }

  // Saved settings win over the build-time defaults.
  void loadConfig() {
    Preferences prefs;
    prefs.begin("tiny-kvm", true);
    host_ = prefs.getString("relay_host", "");
    token_ = prefs.getString("relay_token", "");
    prefs.end();
#if defined(RELAY_HOST) && defined(RELAY_TOKEN)
    if (host_.isEmpty()) host_ = RELAY_HOST;
    if (token_.isEmpty()) token_ = RELAY_TOKEN;
#endif
  }
};
