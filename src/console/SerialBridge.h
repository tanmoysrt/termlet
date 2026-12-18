#pragma once
#include <Arduino.h>
#include <WebSocketsServer.h>
#include <functional>
#include <memory>
#include <mutex>

// Bridges the target's UART console to browser terminals and strips in-band control messages
// (ESC _ termlet;... ESC \) from the stream. Retains an 8 KB ring buffer of recent console
// output for newly connected terminals.
//
// Threading: begin(), serve(), loop(), dropClients(), and notice() run on the main loop task.
// readHistory() and write() are safe to call from the Tunnel FreeRTOS task.
class SerialBridge {
 public:
  using ControlHandler = std::function<String(const String &)>;
  using OutputHandler = std::function<void(const uint8_t *, size_t)>;
  using AuthChecker = std::function<bool(const String &)>;
  using MessageHandler = std::function<void(const String &)>;

  static constexpr size_t HISTORY_CAPACITY = 8192;

  void begin(unsigned long baudRate);

  // Serves local WebSocket terminals in Home mode, gated by the Cookie header.
  void serveLocalTerminals(uint16_t port, ControlHandler onControl, AuthChecker isSignedIn);

  void onOutput(OutputHandler handler) { onOutput_ = handler; }
  void onMessage(MessageHandler handler) { onMessage_ = handler; }

  // Copies up to capacity bytes from the ring buffer starting offset bytes after the oldest byte.
  size_t readHistory(size_t offset, uint8_t *destination, size_t capacity);

  void dropClients();

  // Displays a board-generated notice in open terminals without writing to UART or history.
  void broadcastNotice(const String &text);

  int localClientCount() const;
  void write(const uint8_t *data, size_t length);
  void loop();

 private:
  static constexpr size_t SERIAL_RX_BUFFER_SIZE = 4096;
  static constexpr size_t READ_CHUNK_SIZE = 512;
  static constexpr size_t MAX_MESSAGE_LENGTH = 128;
  static constexpr unsigned long ESCAPE_FLUSH_TIMEOUT_MS = 30;

  void handleWebSocketEvent(uint8_t clientId, WStype_t eventType, uint8_t *payload, size_t length);
  void readSerialOutput();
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
  String messageBuffer_;
  unsigned long lastSerialByteMs_ = 0;

  std::mutex historyLock_;
  uint8_t history_[HISTORY_CAPACITY] = {};
  size_t historyHead_ = 0;
  bool historyWrapped_ = false;
};
