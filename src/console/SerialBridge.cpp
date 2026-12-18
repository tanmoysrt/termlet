#include "SerialBridge.h"
#include <new>
#include "../core/Config.h"

static_assert(16 >= Config::PROTOCOL_MARKER_LENGTH,
              "WORK_PREFIX_BYTES must hold a partial protocol marker");

void SerialBridge::begin(unsigned long baudRate, size_t rxBufferSize) {
  rxWork_.reset(new (std::nothrow) uint8_t[WORK_PREFIX_BYTES + READ_CHUNK_SIZE]);
  Serial.setRxBufferSize(rxBufferSize);
  Serial.begin(baudRate);
  Serial.setDebugOutput(false);
}

void SerialBridge::serveLocalTerminals(uint16_t port, ControlHandler onControl,
                                       AuthChecker isSignedIn, OriginChecker isAllowedOrigin) {
  onControl_ = onControl;
  wsServer_.reset(new WebSocketsServer(port));

  static const char *COOKIE_HEADERS[] = {"Cookie"};
  wsServer_->onValidateHttpHeader(
      [isSignedIn, isAllowedOrigin](String headerName, String headerValue) {
        if (headerName.equalsIgnoreCase("Cookie")) {
          return isSignedIn(headerValue);
        }
        if (headerName.equalsIgnoreCase("Origin") && isAllowedOrigin) {
          return isAllowedOrigin(headerValue);
        }
        return true;
      },
      COOKIE_HEADERS, 1);

  wsServer_->onEvent([this](uint8_t clientId, WStype_t eventType, uint8_t *payload, size_t length) {
    handleWebSocketEvent(clientId, eventType, payload, length);
  });

  wsServer_->begin();
  wsServer_->enableHeartbeat(15000, 3000, 2);
}

size_t SerialBridge::readHistory(size_t offset, uint8_t *destination, size_t capacity) const {
  const size_t totalLength = historyWrapped_ ? HISTORY_CAPACITY : historyHead_;
  if (offset >= totalLength) {
    return 0;
  }

  const size_t oldestIndex = historyWrapped_ ? historyHead_ : 0;
  const size_t copyLength = min(capacity, totalLength - offset);
  for (size_t index = 0; index < copyLength; index++) {
    destination[index] = history_[(oldestIndex + offset + index) % HISTORY_CAPACITY];
  }
  return copyLength;
}

void SerialBridge::dropClients() {
  if (wsServer_) {
    wsServer_->disconnect();
  }
}

void SerialBridge::broadcastNotice(const String &text) {
  const auto *bytes = reinterpret_cast<const uint8_t *>(text.c_str());
  const size_t length = text.length();

  if (wsServer_) {
    wsServer_->broadcastBIN(bytes, length);
  }
  if (onOutput_) {
    onOutput_(bytes, length);
  }
}

int SerialBridge::localClientCount() const {
  return wsServer_ ? wsServer_->connectedClients() : 0;
}

void SerialBridge::write(const uint8_t *data, size_t length) {
  Serial.write(data, length);
}

void SerialBridge::loop() {
  if (wsServer_) {
    wsServer_->loop();
  }
  readSerialOutput();
}

void SerialBridge::handleWebSocketEvent(uint8_t clientId, WStype_t eventType, uint8_t *payload, size_t length) {
  if (eventType == WStype_CONNECTED) {
    replayHistoryToClient(clientId);
    sendControlReply(clientId, "");
  } else if (eventType == WStype_BIN) {
    Serial.write(payload, length);
  } else if (eventType == WStype_TEXT) {
    String request;
    request.concat(reinterpret_cast<const char *>(payload), length);
    sendControlReply(clientId, request);
  }
}

void SerialBridge::readSerialOutput() {
  if (!rxWork_) {
    return;
  }
  uint8_t *cleanBuffer = rxWork_.get();
  uint8_t *rawBuffer = cleanBuffer + WORK_PREFIX_BYTES;

  const int initialAvailable = Serial.available();
  updateFlowControl();
  if (initialAvailable <= 0) {
    coalesceStartMs_ = 0;
    if (markerMatched_ > 0 && !insideMessage_ && millis() - lastSerialByteMs_ > ESCAPE_FLUSH_TIMEOUT_MS) {
      const size_t pendingLength = markerMatched_;
      markerMatched_ = 0;
      emitConsoleOutput(reinterpret_cast<const uint8_t *>(Config::PROTOCOL_MARKER), pendingLength);
    }
    return;
  }

  // Coalesce burst arrivals (e.g. htop/btop redraws) for up to 8 ms so frames pack efficiently
  // while keeping interactive typing latency below a single 60 Hz display frame.
  if (static_cast<size_t>(initialAvailable) < COALESCE_TARGET_BYTES) {
    if (coalesceStartMs_ == 0) {
      coalesceStartMs_ = millis();
      return;
    }
    if (millis() - coalesceStartMs_ < COALESCE_WINDOW_MS) {
      return;
    }
  }
  coalesceStartMs_ = 0;

  // Drain up to 4 KB (4 x 1000 B frames) so Tunnel packs the whole burst into one 4 KB TLS write.
  for (int chunk = 0; chunk < MAX_BURST_CHUNKS; chunk++) {
    const int available = Serial.available();
    if (available <= 0) {
      break;
    }
    const size_t bytesRead =
        Serial.readBytes(rawBuffer, min(static_cast<size_t>(available), READ_CHUNK_SIZE));
    if (bytesRead == 0) {
      break;
    }

    lastSerialByteMs_ = millis();
    const size_t cleanLength = stripControlMessages(rawBuffer, bytesRead, cleanBuffer);
    emitConsoleOutput(cleanBuffer, cleanLength);
  }
  updateFlowControl();
}

void SerialBridge::updateFlowControl() {
  const size_t buffered = static_cast<size_t>(max(Serial.available(), 0));
  if (!flowPaused_ && buffered >= FLOW_PAUSE_BYTES) {
    flowPaused_ = true;
    static constexpr char PAUSE_CMD[] = "\x1b_termlet;pause\x1b\\";
    Serial.write(reinterpret_cast<const uint8_t *>(PAUSE_CMD), sizeof(PAUSE_CMD) - 1);
  } else if (flowPaused_ && buffered <= FLOW_RESUME_BYTES) {
    flowPaused_ = false;
    static constexpr char RESUME_CMD[] = "\x1b_termlet;resume\x1b\\";
    Serial.write(reinterpret_cast<const uint8_t *>(RESUME_CMD), sizeof(RESUME_CMD) - 1);
  }
}

void SerialBridge::emitConsoleOutput(const uint8_t *data, size_t length) {
  if (length == 0) {
    return;
  }

  appendHistory(data, length);
  if (wsServer_) {
    wsServer_->broadcastBIN(data, length);
  }
  if (onOutput_) {
    onOutput_(data, length);
  }
}

size_t SerialBridge::stripControlMessages(const uint8_t *input, size_t length, uint8_t *output) {
  size_t outputLength = 0;

  for (size_t index = 0; index < length; index++) {
    const char ch = static_cast<char>(input[index]);
    if (insideMessage_) {
      consumeMessageByte(ch);
      continue;
    }

    if (ch == Config::PROTOCOL_MARKER[markerMatched_]) {
      markerMatched_++;
      if (markerMatched_ == Config::PROTOCOL_MARKER_LENGTH) {
        insideMessage_ = true;
        markerMatched_ = 0;
        messageBuffer_ = "";
      }
      continue;
    }

    if (markerMatched_ > 0) {
      memcpy(output + outputLength, Config::PROTOCOL_MARKER, markerMatched_);
      outputLength += markerMatched_;
    }

    markerMatched_ = (ch == Config::PROTOCOL_MARKER[0]) ? 1 : 0;
    if (markerMatched_ == 0) {
      output[outputLength++] = static_cast<uint8_t>(ch);
    }
  }

  return outputLength;
}

void SerialBridge::consumeMessageByte(char ch) {
  if (sawEscape_ || ch == '\x1b') {
    const bool reachedEnd = sawEscape_ && ch == '\\';
    sawEscape_ = !sawEscape_ && ch == '\x1b';

    if (reachedEnd) {
      insideMessage_ = false;
      if (onMessage_) {
        onMessage_(messageBuffer_);
      }
    } else if (!sawEscape_) {
      insideMessage_ = false;
    }
    return;
  }

  if (messageBuffer_.length() < MAX_MESSAGE_LENGTH) {
    messageBuffer_ += ch;
  } else {
    insideMessage_ = false;
  }
}

void SerialBridge::sendControlReply(uint8_t clientId, const String &request) {
  if (!onControl_) {
    return;
  }
  String reply = onControl_(request);
  if (!reply.isEmpty()) {
    wsServer_->sendTXT(clientId, reply);
  }
}

void SerialBridge::replayHistoryToClient(uint8_t clientId) {
  if (historyWrapped_) {
    wsServer_->sendBIN(clientId, history_ + historyHead_, HISTORY_CAPACITY - historyHead_);
  }
  if (historyHead_ > 0) {
    wsServer_->sendBIN(clientId, history_, historyHead_);
  }
}

void SerialBridge::appendHistory(const uint8_t *data, size_t length) {
  while (length > 0) {
    const size_t chunk = min(length, HISTORY_CAPACITY - historyHead_);
    memcpy(history_ + historyHead_, data, chunk);
    data += chunk;
    length -= chunk;
    historyHead_ = (historyHead_ + chunk) % HISTORY_CAPACITY;
    if (historyHead_ == 0) {
      historyWrapped_ = true;
    }
  }
}
