#pragma once
#include <Arduino.h>
#include <WebSocketsServer.h>
#include <functional>
#include <memory>
#include "../core/Config.h"

// Bridges the target's UART console to browser terminals and strips in-band control messages
// (ESC _ termlet;... ESC \) from the stream.
class SerialBridge {
 public:
  using ControlHandler = std::function<String(const String &)>;
  using OutputHandler = std::function<void(const uint8_t *, size_t)>;
  using AuthChecker = std::function<bool(const String &)>;
  using OriginChecker = std::function<bool(const String &)>;
  using MessageHandler = std::function<void(const String &)>;

  static constexpr size_t HISTORY_CAPACITY = Config::SERIAL_HISTORY_BYTES;

  void begin(unsigned long baudRate, size_t rxBufferSize = 6144);
  void serveLocalTerminals(uint16_t port, ControlHandler onControl, AuthChecker isSignedIn,
                           OriginChecker isAllowedOrigin);

  void onOutput(OutputHandler handler) { onOutput_ = handler; }
  void onMessage(MessageHandler handler) { onMessage_ = handler; }

  size_t readHistory(size_t offset, uint8_t *destination, size_t capacity) const;
  void dropClients();
  void broadcastNotice(const String &text);

  int localClientCount() const;
  void write(const uint8_t *data, size_t length);
  void loop();

 private:
  static constexpr size_t READ_CHUNK_SIZE = 1000;
  static constexpr size_t WORK_PREFIX_BYTES = 16;
  static constexpr int MAX_BURST_CHUNKS = 4;
  static constexpr size_t FLOW_PAUSE_BYTES = 2048;
  static constexpr size_t FLOW_RESUME_BYTES = 512;
  static constexpr size_t COALESCE_TARGET_BYTES = 512;
  static constexpr unsigned long COALESCE_WINDOW_MS = 8;
  static constexpr size_t MAX_MESSAGE_LENGTH = 128;
  static constexpr unsigned long ESCAPE_FLUSH_TIMEOUT_MS = 30;

  void handleWebSocketEvent(uint8_t clientId, WStype_t eventType, uint8_t *payload, size_t length);
  void readSerialOutput();
  void updateFlowControl();
  void emitConsoleOutput(const uint8_t *data, size_t length);
  size_t stripControlMessages(const uint8_t *input, size_t length, uint8_t *output);
  void consumeMessageByte(char ch);
  void sendControlReply(uint8_t clientId, const String &request);
  void replayHistoryToClient(uint8_t clientId);
  void appendHistory(const uint8_t *data, size_t length);

  std::unique_ptr<WebSocketsServer> wsServer_;
  ControlHandler onControl_;
  OutputHandler onOutput_;
  MessageHandler onMessage_;

  size_t markerMatched_ = 0;
  bool insideMessage_ = false;
  bool sawEscape_ = false;
  bool flowPaused_ = false;
  String messageBuffer_;
  unsigned long lastSerialByteMs_ = 0;
  unsigned long coalesceStartMs_ = 0;

  uint8_t history_[HISTORY_CAPACITY] = {};
  size_t historyHead_ = 0;
  bool historyWrapped_ = false;
  std::unique_ptr<uint8_t[]> rxWork_;
};
