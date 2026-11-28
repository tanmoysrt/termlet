#pragma once
#include <WebSocketsServer.h>
#include <functional>
#include <memory>
#include <mutex>

// The target's serial console. It keeps the last HISTORY_SIZE bytes of output for new
// terminals. Messages from the target's bridge (ESC _ termlet;... ESC \) are taken out of the
// stream and passed to onMessage. In home network mode it also serves terminals on a WebSocket port: binary frames
// are terminal data, text frames are control messages for the page. The relay's terminals
// (Tunnel.h) use onOutput, readHistory and write from their own task.
class SerialBridge {
 public:
  using Control = std::function<String(const String &)>;
  using Output = std::function<void(const uint8_t *, size_t)>;
  using Check = std::function<bool(const String &)>;
  using Message = std::function<void(const String &)>;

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

  void onMessage(Message message) { message_ = message; }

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

  // A line from termlet itself: to the open terminals only, not to the target or the history.
  void notice(const String &text) {
    if (ws_) ws_->broadcastBIN((const uint8_t *)text.c_str(), text.length());
    if (output_) output_((const uint8_t *)text.c_str(), text.length());
  }

  // Terminals open on port 81.
  int clients() { return ws_ ? ws_->connectedClients() : 0; }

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
  Message message_;
  // The message filter: how much of MARK matched, and the message being read.
  static constexpr const char *MARK = "\x1b_termlet;";
  static constexpr size_t MARK_LEN = 11, MESSAGE_MAX = 128;
  size_t marked_ = 0;
  bool inMessage_ = false, escaped_ = false;
  String msg_;
  unsigned long lastByte_ = 0;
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
    uint8_t buf[512], out[512 + MARK_LEN];
    size_t n = Serial.read(buf, min((size_t)Serial.available(), sizeof(buf)));
    if (n == 0) {
      // A lone ESC (or the start of MARK) that nothing followed: it was output after all.
      if (marked_ && !inMessage_ && millis() - lastByte_ > 30) emit((const uint8_t *)MARK, marked_), marked_ = 0;
      return;
    }
    lastByte_ = millis();
    emit(out, filter(buf, n, out));
  }

  void emit(const uint8_t *data, size_t n) {
    if (n == 0) return;
    remember(data, n);
    if (ws_) ws_->broadcastBIN(data, n);
    if (output_) output_(data, n);
  }

  // Copies console output from in to out, without the bridge's messages. Returns its length.
  size_t filter(const uint8_t *in, size_t n, uint8_t *out) {
    size_t len = 0;
    for (size_t i = 0; i < n; i++) {
      char c = in[i];
      if (inMessage_) {
        readMessage(c);
        continue;
      }
      if (c == MARK[marked_]) {
        if (++marked_ == MARK_LEN) inMessage_ = true, marked_ = 0, msg_ = "";
        continue;
      }
      memcpy(out + len, MARK, marked_);  // a false start: it was output
      len += marked_;
      marked_ = c == MARK[0];
      if (!marked_) out[len++] = c;
    }
    return len;
  }

  void readMessage(char c) {
    if (escaped_ || c == '\x1b') {
      bool end = escaped_ && c == '\\';
      escaped_ = !escaped_ && c == '\x1b';
      if (end) {
        inMessage_ = false;
        if (message_) message_(msg_);
      } else if (!escaped_) {
        inMessage_ = false;  // not ESC \: drop the broken message
      }
      return;
    }
    if (msg_.length() < MESSAGE_MAX) msg_ += c;
    else inMessage_ = false;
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
