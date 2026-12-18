#pragma once
#include <Arduino.h>
#include <NetworkClient.h>
#include <WebSocketsClient.h>
#include <freertos/stream_buffer.h>
#include <atomic>
#include <functional>
#include <mutex>

// Maintains a single outbound WSS connection to the Cloudflare Relay in "From anywhere" mode.
// Runs in its own FreeRTOS task so slow WAN links never stall the local serial console.
//
// Wire framing matches relay/src/frames.js: [type: u8][streamId: u16 big-endian][payload].
// Streams 1..1023 are interactive terminals; streams >= 1024 are tunneled to loopback port 80.
class Tunnel {
 public:
  struct Hooks {
    std::function<String(const String &)> onControl;
    std::function<size_t(size_t, uint8_t *, size_t)> readHistory;
    std::function<void(const uint8_t *, size_t)> writeInput;
  };

  struct SetupState {
    String code;
    unsigned long codeExpiresAtMs = 0;
    String enrolledPasskey;
    bool resetConfirmed = false;
  };

  void start(const String &relayHost, const String &boardToken, const Hooks &hooks);

  void setNetworkReady(bool ready) { networkReady_ = ready; }
  bool isOnline() const { return online_; }
  int activeTerminalCount() const { return activeTerminals_; }

  // Called from the main loop task with new serial output for remote terminals.
  void feedOutput(const uint8_t *data, size_t length);

  void requestRelayReset() { wantReset_ = true; }
  void requestEnrollmentCode() { wantCode_ = true; }
  SetupState setupState();

 private:
  enum FrameType : uint8_t {
    HttpOpen = 1,
    Data = 2,
    Close = 3,
    TermOpen = 4,
    TermBin = 5,
    TermText = 6,
    Control = 7,
  };

  static constexpr uint32_t TASK_STACK_BYTES = 8192;
  static constexpr uint16_t FIRST_HTTP_STREAM_ID = 1024;
  static constexpr int MAX_HTTP_STREAMS = 4;
  static constexpr int MAX_TERMINALS = 4;
  static constexpr size_t FRAME_HEADER_BYTES = 3;
  static constexpr size_t MAX_PAYLOAD_BYTES = 1024;  // Below 1400 so WebSocketsClient avoids extra copies.
  static constexpr size_t OUTPUT_BUFFER_BYTES = 4096;
  static constexpr size_t MAX_TRACKED_HEADERS = 2048;

  struct HttpStream {
    uint16_t streamId = 0;
    NetworkClient client;
    String headerBuffer;
    bool headersComplete = false;
    long remainingBodyBytes = -1;
  };

  void runTask();
  void handleWebSocketEvent(WStype_t eventType, uint8_t *payload, size_t length);
  void handleFrame(uint8_t type, uint16_t streamId, const uint8_t *payload, size_t length);
  void dispatchSetupCommands();
  void handleRelayControl(const String &jsonText);

  void openHttpStream(uint16_t streamId);
  void pumpHttpStreams();
  void closeHttpStream(HttpStream &stream, bool notifyRelay);
  HttpStream *findHttpStream(uint16_t streamId);

  void openTerminalStream(uint16_t streamId);
  void closeTerminalStream(uint16_t streamId);
  bool isKnownTerminal(uint16_t streamId);
  uint16_t *findTerminalSlot(uint16_t streamId);
  void replayHistory(uint16_t streamId);
  void pumpTerminalOutput();
  void sendControlReply(uint16_t streamId, const String &message);

  bool hasActiveStreams();
  void dropAllStreams();
  void sendTextFrame(uint8_t type, uint16_t streamId, const String &text);
  void sendFrame(uint8_t type, uint16_t streamId, size_t payloadLength);

  static bool advanceHttpResponseState(HttpStream &stream, const uint8_t *data, size_t length);
  static long parseContentLength(String headers);

  String relayHost_;
  String boardToken_;
  Hooks hooks_;
  WebSocketsClient wsClient_;
  StreamBufferHandle_t outputBuffer_ = nullptr;

  std::atomic<bool> networkReady_{false};
  std::atomic<bool> online_{false};
  std::atomic<bool> wantReset_{false};
  std::atomic<bool> wantCode_{false};
  std::atomic<int> activeTerminals_{0};
  bool resetSent_ = false;

  std::mutex setupLock_;
  SetupState setupState_;

  HttpStream httpStreams_[MAX_HTTP_STREAMS];
  uint16_t terminalIds_[MAX_TERMINALS] = {};
  uint8_t txBuffer_[FRAME_HEADER_BYTES + MAX_PAYLOAD_BYTES] = {};
};
