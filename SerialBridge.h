#pragma once
#include <WebSocketsServer.h>
#include <functional>

// Serial <-> WebSocket. New clients first get the last HISTORY_SIZE bytes of output.
// Binary frames are terminal data. Text frames are control messages for the page.
class SerialBridge {
 public:
  using Control = std::function<String(const String &)>;

  explicit SerialBridge(uint16_t port) : ws_(port) {}

  void onControl(Control control) { control_ = control; }

  // Clients must send a Cookie header that passes this check.
  void requireCookie(std::function<bool(const String &)> valid) {
    static const char *HEADERS[] = {"Cookie"};
    ws_.onValidateHttpHeader([valid](String name, String value) { return !name.equalsIgnoreCase("Cookie") || valid(value); },
                             HEADERS, 1);
  }

  // While disabled, clients are dropped and new ones refused.
  void setEnabled(bool on) {
    if (on == enabled_) return;
    enabled_ = on;
    if (!on) ws_.disconnect();
  }

  void begin(unsigned long baud) {
    Serial.setRxBufferSize(4096);
    Serial.begin(baud);
    ws_.onEvent([this](uint8_t client, WStype_t type, uint8_t *data, size_t len) {
      if (!enabled_) {
        if (type != WStype_DISCONNECTED) ws_.disconnect(client);
        return;
      }
      if (type == WStype_CONNECTED) {
        sendHistory(client);
        reply(client, "");
      }
      if (type == WStype_BIN) Serial.write(data, len);
      if (type == WStype_TEXT) reply(client, String((const char *)data, len));
    });
    ws_.begin();
    ws_.enableHeartbeat(15000, 3000, 2);
  }

  void loop() {
    ws_.loop();
    pumpSerial();
  }

 private:
  static const size_t HISTORY_SIZE = 8192;

  WebSocketsServer ws_;
  Control control_;
  bool enabled_ = true;
  uint8_t history_[HISTORY_SIZE];
  size_t head_ = 0;
  bool wrapped_ = false;

  void pumpSerial() {
    uint8_t buf[512];
    size_t n = Serial.read(buf, min((size_t)Serial.available(), sizeof(buf)));
    if (n == 0) return;
    remember(buf, n);
    ws_.broadcastBIN(buf, n);
  }

  void reply(uint8_t client, const String &msg) {
    if (!control_) return;
    String out = control_(msg);
    if (!out.isEmpty()) ws_.sendTXT(client, out);
  }

  void sendHistory(uint8_t client) {
    if (wrapped_) ws_.sendBIN(client, history_ + head_, HISTORY_SIZE - head_);
    if (head_ > 0) ws_.sendBIN(client, history_, head_);
  }

  void remember(const uint8_t *data, size_t len) {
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
