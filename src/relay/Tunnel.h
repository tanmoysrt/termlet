#pragma once
#include <Arduino.h>
#include <FS.h>
#include <functional>
#include <memory>
#include "WsClient.h"

// Maintains a single outbound WSS connection to the Cloudflare Relay in "From anywhere" mode.
// Uses WsClient (4 KB BearSSL TX + multi-frame batching) so static files and terminal bursts
// transfer up to 4 KB per WAN RTT instead of 512 B.
//
// Wire framing matches relay/src/frames.js: [type: u8][streamId: u16 big-endian][payload].
class Tunnel {
 public:
  struct HttpResponse {
    String head;
    File file;
  };

  using HttpDispatcher = std::function<HttpResponse(const String &method, const String &path,
                                                    const String &query, const String &ifNoneMatch,
                                                    const String &body)>;

  struct Hooks {
    std::function<String(const String &)> onControl;
    std::function<size_t(size_t, uint8_t *, size_t)> readHistory;
    std::function<void(const uint8_t *, size_t)> writeInput;
    HttpDispatcher onHttp;
  };

  struct SetupState {
    String code;
    unsigned long codeExpiresAtMs = 0;
    String enrolledPasskey;
    bool resetConfirmed = false;
  };

  void start(const String &relayHost, const String &boardToken, const Hooks &hooks);
  void loop(bool networkReady, bool clockSynced);

  bool isOnline() const { return online_; }
  int activeTerminalCount() const { return activeTerminals_; }
  bool isBusy() const;

  void feedOutput(const uint8_t *data, size_t length);

  void requestRelayReset() { wantReset_ = true; }
  void requestEnrollmentCode() { wantCode_ = true; }
  SetupState setupState() const { return setupState_; }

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

  static constexpr uint16_t FIRST_HTTP_STREAM_ID = 1024;
  static constexpr int MAX_HTTP_STREAMS = 4;
  static constexpr int MAX_TERMINALS = 4;
  static constexpr int HTTP_CHUNKS_PER_TICK = 4;
  static constexpr size_t FRAME_HEADER_BYTES = 3;
  static constexpr size_t MAX_PAYLOAD_BYTES = 1000;  // 4 frames (4044 B) fit in one 4096 B TLS record.
  static constexpr size_t MAX_HTTP_REQUEST_BYTES = 2048;
  static constexpr unsigned long HTTP_STREAM_TIMEOUT_MS = 25000;
  static constexpr unsigned long HTTP_WAKE_HOLD_MS = 15000;

  struct HttpStream {
    uint16_t streamId = 0;
    String rawRequest;
    int headerEnd = -1;
    long contentLength = 0;
    unsigned long openedAtMs = 0;
    File responseFile;
    bool responding = false;
  };

  void connectWebSocket();
  void handleStateChange(bool connected);
  void handleBinaryMessage(const uint8_t *payload, size_t length);
  void handleFrame(uint8_t type, uint16_t streamId, const uint8_t *payload, size_t length);
  void dispatchSetupCommands();
  void handleRelayControl(const String &jsonText);

  void openHttpStream(uint16_t streamId);
  void appendHttpData(HttpStream &stream, const uint8_t *payload, size_t length);
  void dispatchHttpStream(HttpStream &stream);
  void pumpHttpResponses();
  void expireStuckHttpStreams();
  void closeHttpStream(HttpStream &stream, bool notifyRelay);
  HttpStream *findHttpStream(uint16_t streamId);
  bool hasActiveHttpStreams() const;

  void openTerminalStream(uint16_t streamId);
  void closeTerminalStream(uint16_t streamId);
  bool isKnownTerminal(uint16_t streamId);
  uint16_t *findTerminalSlot(uint16_t streamId);
  void replayHistory(uint16_t streamId);
  void sendControlReply(uint16_t streamId, const String &message);

  void dropAllStreams();
  void queueBytesChunked(uint8_t type, uint16_t streamId, const uint8_t *data, size_t length);
  void queueTextFrame(uint8_t type, uint16_t streamId, const String &text);
  void queueFrame(uint8_t type, uint16_t streamId, const uint8_t *payload, size_t payloadLength);

  static long parseHeaderLong(const String &headers, const char *lowerName);
  static String parseHeaderValue(const String &headers, const char *lowerName);

  String relayHost_;
  String boardToken_;
  Hooks hooks_;
  WsClient wsClient_;

  bool started_ = false;
  bool wsConfigured_ = false;
  bool online_ = false;
  bool wantReset_ = false;
  bool wantCode_ = false;
  bool resetSent_ = false;
  bool hasHttpActivity_ = false;
  int activeTerminals_ = 0;
  unsigned long lastHttpActivityMs_ = 0;

  SetupState setupState_;
  HttpStream httpStreams_[MAX_HTTP_STREAMS];
  uint16_t terminalIds_[MAX_TERMINALS] = {};
  std::unique_ptr<uint8_t[]> ioBuffer_;
};
