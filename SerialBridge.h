#pragma once
#include <WebSocketsServer.h>
#include <functional>
#include <memory>
#include <mutex>

// The target's serial console. It keeps the last HISTORY_SIZE bytes of output for new
// terminals. In home network mode it also serves terminals on a WebSocket port: binary frames
// are terminal data, text frames are control messages for the page. The relay's terminals
// (Tunnel.h) use onOutput, readHistory and write from their own task.
class SerialBridge {
 public:
  using Control = std::function<String(const String &)>;
  using Output = std::function<void(const uint8_t *, size_t)>;
  using Check = std::function<bool(const String &)>;

  static constexpr size_t HISTORY_SIZE = 8192;

  void begin(unsigned long baud) {
    Serial.setRxBufferSize(4096);
    Serial.begin(baud);
  }

  // Terminals on a local WebSocket port. Clients must send a Cookie header that passes signedIn.
  void serve(uint16_t port, Control control, Check signedIn) {
    control_ = control;
    ws_.reset(new WebSocketsServer(port));
    static const char *HEADERS[] = {"Cookie"};
    ws_->onValidateHttpHeader([signedIn](String name, String value) { return !name.equalsIgnoreCase("Cookie") || signedIn(value); },
                              HEADERS, 1);
    ws_->onEvent([this](uint8_t client, WStype_t type, uint8_t *data, size_t len) { onEvent(client, type, data, len); });
    ws_->begin();
    ws_->enableHeartbeat(15000, 3000, 2);
  }

  // Called with every chunk of console output.
  void onOutput(Output output) { output_ = output; }

  // Copies up to cap bytes of the history, starting `from` bytes after its oldest byte.
  size_t readHistory(size_t from, uint8_t *out, size_t cap) {
    std::lock_guard<std::mutex> hold(historyLock_);
    size_t len = wrapped_ ? HISTORY_SIZE : head_;
    if (from >= len) return 0;
    size_t start = wrapped_ ? head_ : 0, n = min(cap, len - from);
    for (size_t i = 0; i < n; i++) out[i] = history_[(start + from + i) % HISTORY_SIZE];
    return n;
  }

  // Every session ended: close the local terminals.
  void dropClients() {
    if (ws_) ws_->disconnect();
  }

  // Keys for the target.
  void write(const uint8_t *data, size_t len) { Serial.write(data, len); }

  void loop() {
    if (ws_) ws_->loop();
    pumpSerial();
  }

 private:
  std::unique_ptr<WebSocketsServer> ws_;
  Control control_;
  Output output_;
  std::mutex historyLock_;
  uint8_t history_[HISTORY_SIZE];
  size_t head_ = 0;
  bool wrapped_ = false;

  void onEvent(uint8_t client, WStype_t type, uint8_t *data, size_t len) {
    if (type == WStype_CONNECTED) {
      sendHistory(client);
      reply(client, "");
    }
    if (type == WStype_BIN) Serial.write(data, len);
    if (type == WStype_TEXT) reply(client, String((const char *)data, len));
  }

  void pumpSerial() {
    uint8_t buf[512];
    size_t n = Serial.read(buf, min((size_t)Serial.available(), sizeof(buf)));
    if (n == 0) return;
    remember(buf, n);
    if (ws_) ws_->broadcastBIN(buf, n);
    if (output_) output_(buf, n);
  }

  void reply(uint8_t client, const String &msg) {
    String out = control_(msg);
    if (!out.isEmpty()) ws_->sendTXT(client, out);
  }

  void sendHistory(uint8_t client) {
    if (wrapped_) ws_->sendBIN(client, history_ + head_, HISTORY_SIZE - head_);
    if (head_ > 0) ws_->sendBIN(client, history_, head_);
  }

  void remember(const uint8_t *data, size_t len) {
    std::lock_guard<std::mutex> hold(historyLock_);
    while (len > 0) {
      size_t chunk = min(len, HISTORY_SIZE - head_);
      memcpy(history_ + head_, data, chunk);
      data += chunk;
      len -= chunk;
      head_ = (head_ + chunk) % HISTORY_SIZE;
      if (head_ == 0) wrapped_ = true;
    }
  }
};
