#pragma once
#include <Arduino.h>
#include <functional>
#include <memory>
#include "../core/Platform.h"

// Lightweight RFC 6455 WSS client built directly on Platform::TlsClient.
// Batches outgoing frames into a single 4 KB tls.write() so BearSSL on ESP8266 incurs
// 1 WAN RTT per 4 KB instead of 1 RTT per 512 B, and keeps ESP32 equally lean.
class WsClient {
 public:
  using BinaryHandler = std::function<void(const uint8_t *, size_t)>;
  using StateHandler = std::function<void(bool connected)>;

  static constexpr size_t TX_BATCH_CAPACITY = 4096;
  static constexpr size_t RX_BUFFER_CAPACITY = 1536;

  void begin(const String &host, uint16_t port, const String &path, const String &authHeader);
  void onBinary(BinaryHandler handler) { onBinary_ = handler; }
  void onState(StateHandler handler) { onState_ = handler; }

  void loop();
  void disconnect();
  bool isConnected() const { return connected_; }

  // Appends a binary frame into the outgoing batch buffer, flushing automatically if full.
  bool queueBinary(const uint8_t *prefix, size_t prefixLen, const uint8_t *payload, size_t payloadLen);
  bool flushBatch();

 private:
  static constexpr unsigned long RECONNECT_INTERVAL_MS = 5000;
  static constexpr unsigned long HEARTBEAT_INTERVAL_MS = 15000;
  static constexpr unsigned long HEARTBEAT_TIMEOUT_MS = 35000;
  static constexpr unsigned long IO_TIMEOUT_MS = 10000;
  static constexpr size_t MAX_HEADER_LINE_BYTES = 512;
  static constexpr int MAX_HEADER_LINES = 64;

  bool connectAndHandshake();
  void pumpIncoming();
  bool readExact(uint8_t *dest, size_t length, unsigned long timeoutMs);
  bool readHeaderLine(String &out, unsigned long timeoutMs);
  void handleControlFrame(uint8_t opcode, const uint8_t *payload, size_t length);
  bool sendRawFrame(uint8_t opcode, const uint8_t *prefix, size_t prefixLen,
                    const uint8_t *payload, size_t payloadLen);
  void handleDisconnect();
  void pumpHeartbeat();

  static String encodeBase64(const uint8_t *bytes, size_t length);

  String host_;
  uint16_t port_ = 443;
  String path_;
  String authHeader_;

  BinaryHandler onBinary_;
  StateHandler onState_;

  std::unique_ptr<Platform::TlsClient> tls_;
  std::unique_ptr<uint8_t[]> txBatch_;
  std::unique_ptr<uint8_t[]> rxBuffer_;
  size_t txBatchLength_ = 0;

  bool configured_ = false;
  bool connected_ = false;
  unsigned long lastAttemptMs_ = 0;
  unsigned long lastRxMs_ = 0;
  unsigned long lastPingMs_ = 0;
};
