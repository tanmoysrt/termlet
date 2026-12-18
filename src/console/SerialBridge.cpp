#include "SerialBridge.h"
#include "../core/Config.h"

void SerialBridge::begin(unsigned long baudRate) {
  Serial.setRxBufferSize(SERIAL_RX_BUFFER_SIZE);
  Serial.begin(baudRate);
}

void SerialBridge::serveLocalTerminals(uint16_t port, ControlHandler onControl, AuthChecker isSignedIn) {
  onControl_ = onControl;
  wsServer_.reset(new WebSocketsServer(port));

  static const char *COOKIE_HEADERS[] = {"Cookie"};
  wsServer_->onValidateHttpHeader(
      [isSignedIn](String headerName, String headerValue) {
        return !headerName.equalsIgnoreCase("Cookie") || isSignedIn(headerValue);
      },
      COOKIE_HEADERS, 1);

  wsServer_->onEvent([this](uint8_t clientId, WStype_t eventType, uint8_t *payload, size_t length) {
    handleWebSocketEvent(clientId, eventType, payload, length);
  });

  wsServer_->begin();
  wsServer_->enableHeartbeat(15000, 3000, 2);
}

size_t SerialBridge::readHistory(size_t offset, uint8_t *destination, size_t capacity) {
  std::lock_guard<std::mutex> guard(historyLock_);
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
    sendControlReply(clientId, String(reinterpret_cast<const char *>(payload), length));
  }
}

void SerialBridge::readSerialOutput() {
  uint8_t rawBuffer[READ_CHUNK_SIZE];
  uint8_t cleanBuffer[READ_CHUNK_SIZE + Config::PROTOCOL_MARKER_LENGTH];

  const size_t bytesRead = Serial.read(rawBuffer, min(static_cast<size_t>(Serial.available()), sizeof(rawBuffer)));
  if (bytesRead == 0) {
    // A lone ESC or partial marker with no follow-up bytes belongs to normal terminal output.
    if (markerMatched_ > 0 && !insideMessage_ && millis() - lastSerialByteMs_ > ESCAPE_FLUSH_TIMEOUT_MS) {
      const size_t pendingLength = markerMatched_;
      markerMatched_ = 0;
      emitConsoleOutput(reinterpret_cast<const uint8_t *>(Config::PROTOCOL_MARKER), pendingLength);
    }
    return;
  }

  lastSerialByteMs_ = millis();
  const size_t cleanLength = stripControlMessages(rawBuffer, bytesRead, cleanBuffer);
  emitConsoleOutput(cleanBuffer, cleanLength);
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
  std::lock_guard<std::mutex> guard(historyLock_);
  if (historyWrapped_) {
    wsServer_->sendBIN(clientId, history_ + historyHead_, HISTORY_CAPACITY - historyHead_);
  }
  if (historyHead_ > 0) {
    wsServer_->sendBIN(clientId, history_, historyHead_);
  }
}

void SerialBridge::appendHistory(const uint8_t *data, size_t length) {
  std::lock_guard<std::mutex> guard(historyLock_);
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
