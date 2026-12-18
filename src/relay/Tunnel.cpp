#include "Tunnel.h"
#include <new>
#include "../core/Json.h"

void Tunnel::start(const String &relayHost, const String &boardToken, const Hooks &hooks) {
  if (started_) {
    return;
  }

  relayHost_ = relayHost;
  boardToken_ = boardToken;
  hooks_ = hooks;
  ioBuffer_.reset(new (std::nothrow) uint8_t[MAX_PAYLOAD_BYTES]);
  if (!ioBuffer_) {
    return;
  }
  started_ = true;
}

void Tunnel::loop(bool networkReady, bool clockSynced) {
  if (!started_) {
    return;
  }

  if (!networkReady || !clockSynced) {
    if (online_) {
      wsClient_.disconnect();
    }
    return;
  }

  if (!wsConfigured_) {
    connectWebSocket();
  }

  wsClient_.loop();
  if (online_) {
    expireStuckHttpStreams();
    pumpHttpResponses();
    dispatchSetupCommands();
    wsClient_.flushBatch();
  }
}

bool Tunnel::isBusy() const {
  if (activeTerminals_ > 0 || hasActiveHttpStreams()) {
    return true;
  }
  return hasHttpActivity_ && (millis() - lastHttpActivityMs_) < HTTP_WAKE_HOLD_MS;
}

void Tunnel::feedOutput(const uint8_t *data, size_t length) {
  if (!online_ || activeTerminals_ == 0 || length == 0) {
    return;
  }

  // Queue into WsClient's 4 KB batch buffer; Tunnel::loop() flushes right after SerialBridge::loop(),
  // allowing up to 4 KB of UART burst data to ride in a single BearSSL TLS record.
  for (uint16_t streamId : terminalIds_) {
    if (streamId != 0) {
      queueBytesChunked(TermBin, streamId, data, length);
    }
  }
}

void Tunnel::connectWebSocket() {
  wsConfigured_ = true;
  wsClient_.onState([this](bool connected) { handleStateChange(connected); });
  wsClient_.onBinary([this](const uint8_t *payload, size_t length) {
    handleBinaryMessage(payload, length);
  });
  wsClient_.begin(relayHost_, 443, "/_board", "Authorization: Bearer " + boardToken_);
}

void Tunnel::handleStateChange(bool connected) {
  if (connected) {
    online_ = true;
    hasHttpActivity_ = true;
    lastHttpActivityMs_ = millis();
    return;
  }

  online_ = false;
  resetSent_ = false;
  dropAllStreams();
}

void Tunnel::handleBinaryMessage(const uint8_t *payload, size_t length) {
  if (length < FRAME_HEADER_BYTES) {
    return;
  }
  const uint8_t type = payload[0];
  const uint16_t streamId = (static_cast<uint16_t>(payload[1]) << 8) | payload[2];
  handleFrame(type, streamId, payload + FRAME_HEADER_BYTES, length - FRAME_HEADER_BYTES);
}

void Tunnel::handleFrame(uint8_t type, uint16_t streamId, const uint8_t *payload, size_t length) {
  HttpStream *httpStream = streamId >= FIRST_HTTP_STREAM_ID ? findHttpStream(streamId) : nullptr;

  switch (type) {
    case HttpOpen:
      openHttpStream(streamId);
      return;
    case Data:
      if (httpStream && !httpStream->responding) {
        appendHttpData(*httpStream, payload, length);
      }
      return;
    case Close:
      if (httpStream) {
        if (!httpStream->responding && httpStream->headerEnd >= 0) {
          dispatchHttpStream(*httpStream);
        } else {
          closeHttpStream(*httpStream, false);
        }
      } else {
        closeTerminalStream(streamId);
      }
      return;
    case TermOpen:
      openTerminalStream(streamId);
      return;
    case TermBin:
      if (isKnownTerminal(streamId) && hooks_.writeInput) {
        hooks_.writeInput(payload, length);
      }
      return;
    case TermText:
      if (isKnownTerminal(streamId)) {
        String text;
        text.concat(reinterpret_cast<const char *>(payload), length);
        sendControlReply(streamId, text);
      }
      return;
    case Control: {
      String text;
      text.concat(reinterpret_cast<const char *>(payload), length);
      handleRelayControl(text);
      return;
    }
  }
}

void Tunnel::dispatchSetupCommands() {
  if (!online_) {
    return;
  }

  if (wantReset_) {
    if (!resetSent_) {
      queueTextFrame(Control, 0, "{\"cmd\":\"reset\"}");
      resetSent_ = true;
    }
    return;
  }

  if (wantCode_) {
    wantCode_ = false;
    queueTextFrame(Control, 0, "{\"cmd\":\"code\"}");
  }
}

void Tunnel::handleRelayControl(const String &jsonText) {
  String event;
  String code;
  String passkeyName;
  long ttlSeconds = 0;

  Json::StreamParser parser(jsonText.c_str(), jsonText.length());
  parser.forEachObjectField([&](const String &key) -> bool {
    if (key == "event") return parser.readString(event, 32);
    if (key == "code") return parser.readString(code, 32);
    if (key == "name") return parser.readString(passkeyName, 64);
    if (key == "ttl") return parser.readNumber(ttlSeconds);
    return false;
  });

  if (!code.isEmpty()) {
    setupState_.code = code;
    setupState_.codeExpiresAtMs = millis() + 1000UL * static_cast<unsigned long>(max(ttlSeconds, 0L));
  } else if (event == "reset") {
    setupState_.resetConfirmed = true;
    wantReset_ = false;
  } else if (event == "enrolled") {
    setupState_.enrolledPasskey = passkeyName.isEmpty() ? "Passkey" : passkeyName;
  }
}

void Tunnel::openHttpStream(uint16_t streamId) {
  hasHttpActivity_ = true;
  lastHttpActivityMs_ = millis();
  HttpStream *slot = findHttpStream(0);
  if (!slot) {
    queueTextFrame(Close, streamId, "busy");
    return;
  }
  closeHttpStream(*slot, false);
  slot->streamId = streamId;
  slot->openedAtMs = millis();
}

void Tunnel::appendHttpData(HttpStream &stream, const uint8_t *payload, size_t length) {
  hasHttpActivity_ = true;
  lastHttpActivityMs_ = millis();
  if (stream.rawRequest.length() + length > MAX_HTTP_REQUEST_BYTES) {
    closeHttpStream(stream, true);
    return;
  }

  stream.rawRequest.concat(reinterpret_cast<const char *>(payload), length);
  if (stream.headerEnd < 0) {
    stream.headerEnd = stream.rawRequest.indexOf("\r\n\r\n");
    if (stream.headerEnd >= 0) {
      const String headers = stream.rawRequest.substring(0, stream.headerEnd);
      const long parsed = parseHeaderLong(headers, "content-length");
      stream.contentLength = parsed > 0 ? parsed : 0;
    }
  }

  if (stream.headerEnd >= 0) {
    const size_t bodyReceived = stream.rawRequest.length() - static_cast<size_t>(stream.headerEnd + 4);
    if (bodyReceived >= static_cast<size_t>(stream.contentLength)) {
      dispatchHttpStream(stream);
    }
  }
}

void Tunnel::dispatchHttpStream(HttpStream &stream) {
  const uint16_t streamId = stream.streamId;
  const String headers = stream.rawRequest.substring(0, stream.headerEnd);
  const String body = stream.rawRequest.substring(stream.headerEnd + 4);
  stream.rawRequest = String();
  stream.responding = true;

  const int firstLineEnd = headers.indexOf("\r\n");
  const String requestLine = firstLineEnd < 0 ? headers : headers.substring(0, firstLineEnd);
  const int firstSpace = requestLine.indexOf(' ');
  const int secondSpace = firstSpace < 0 ? -1 : requestLine.indexOf(' ', firstSpace + 1);
  if (firstSpace <= 0 || secondSpace <= firstSpace || !hooks_.onHttp) {
    closeHttpStream(stream, true);
    return;
  }

  const String method = requestLine.substring(0, firstSpace);
  const String target = requestLine.substring(firstSpace + 1, secondSpace);
  const int queryIndex = target.indexOf('?');
  const String path = queryIndex < 0 ? target : target.substring(0, queryIndex);
  const String query = queryIndex < 0 ? "" : target.substring(queryIndex + 1);
  const String ifNoneMatch = parseHeaderValue(headers, "if-none-match");

  HttpResponse response = hooks_.onHttp(method, path, query, ifNoneMatch, body);
  if (response.file && response.head.length() < MAX_PAYLOAD_BYTES) {
    const size_t headLength = response.head.length();
    memcpy(ioBuffer_.get(), response.head.c_str(), headLength);
    const size_t bodyRoom = MAX_PAYLOAD_BYTES - headLength;
    const size_t firstBodyBytes = response.file.read(ioBuffer_.get() + headLength, bodyRoom);
    queueFrame(Data, streamId, ioBuffer_.get(), headLength + firstBodyBytes);
    if (firstBodyBytes < bodyRoom || !response.file.available()) {
      response.file.close();
      closeHttpStream(stream, true);
    } else {
      stream.responseFile = response.file;
    }
    return;
  }

  if (!response.head.isEmpty()) {
    queueBytesChunked(Data, streamId, reinterpret_cast<const uint8_t *>(response.head.c_str()),
                      response.head.length());
  }

  if (response.file) {
    stream.responseFile = response.file;
  } else {
    closeHttpStream(stream, true);
  }
}

void Tunnel::pumpHttpResponses() {
  if (!online_) {
    return;
  }

  // Queue up to 4 chunks (~4 KB) into WsClient's batch buffer so BearSSL writes them in 1 RTT.
  for (int burst = 0; burst < HTTP_CHUNKS_PER_TICK && online_; burst++) {
    bool sentAny = false;
    for (auto &stream : httpStreams_) {
      if (stream.streamId == 0 || !stream.responding || !stream.responseFile) {
        continue;
      }

      const size_t bytesRead = stream.responseFile.read(ioBuffer_.get(), MAX_PAYLOAD_BYTES);
      if (bytesRead > 0) {
        hasHttpActivity_ = true;
        lastHttpActivityMs_ = millis();
        queueFrame(Data, stream.streamId, ioBuffer_.get(), bytesRead);
        sentAny = true;
      }
      if (bytesRead < MAX_PAYLOAD_BYTES || !stream.responseFile.available()) {
        closeHttpStream(stream, true);
      }
    }
    if (!sentAny) {
      break;
    }
  }
}

void Tunnel::expireStuckHttpStreams() {
  const unsigned long now = millis();
  for (auto &stream : httpStreams_) {
    if (stream.streamId != 0 && (now - stream.openedAtMs) > HTTP_STREAM_TIMEOUT_MS) {
      closeHttpStream(stream, true);
    }
  }
}

void Tunnel::closeHttpStream(HttpStream &stream, bool notifyRelay) {
  const uint16_t streamId = stream.streamId;
  if (stream.responseFile) {
    stream.responseFile.close();
  }
  stream.streamId = 0;
  stream.rawRequest = String();
  stream.headerEnd = -1;
  stream.contentLength = 0;
  stream.openedAtMs = 0;
  stream.responding = false;

  if (notifyRelay && streamId != 0) {
    queueFrame(Close, streamId, nullptr, 0);
  }
}

Tunnel::HttpStream *Tunnel::findHttpStream(uint16_t streamId) {
  for (auto &stream : httpStreams_) {
    if (stream.streamId == streamId) {
      return &stream;
    }
  }
  return nullptr;
}

bool Tunnel::hasActiveHttpStreams() const {
  for (const auto &stream : httpStreams_) {
    if (stream.streamId != 0) {
      return true;
    }
  }
  return false;
}

void Tunnel::openTerminalStream(uint16_t streamId) {
  uint16_t *slot = findTerminalSlot(0);
  if (!slot) {
    queueTextFrame(Close, streamId, "Too many terminals");
    return;
  }

  *slot = streamId;
  activeTerminals_++;
  replayHistory(streamId);
  sendControlReply(streamId, "");
}

void Tunnel::closeTerminalStream(uint16_t streamId) {
  if (streamId == 0) {
    return;
  }

  uint16_t *slot = findTerminalSlot(streamId);
  if (!slot) {
    return;
  }

  *slot = 0;
  activeTerminals_--;
}

bool Tunnel::isKnownTerminal(uint16_t streamId) {
  return streamId != 0 && findTerminalSlot(streamId) != nullptr;
}

uint16_t *Tunnel::findTerminalSlot(uint16_t streamId) {
  for (auto &id : terminalIds_) {
    if (id == streamId) {
      return &id;
    }
  }
  return nullptr;
}

void Tunnel::replayHistory(uint16_t streamId) {
  if (!hooks_.readHistory) {
    return;
  }

  size_t bytesRead = 0;
  for (size_t offset = 0;
       (bytesRead = hooks_.readHistory(offset, ioBuffer_.get(), MAX_PAYLOAD_BYTES)) > 0;
       offset += bytesRead) {
    queueFrame(TermBin, streamId, ioBuffer_.get(), bytesRead);
  }
}

void Tunnel::sendControlReply(uint16_t streamId, const String &message) {
  if (!hooks_.onControl) {
    return;
  }
  const String reply = hooks_.onControl(message);
  if (!reply.isEmpty()) {
    queueTextFrame(TermText, streamId, reply);
  }
}

void Tunnel::dropAllStreams() {
  for (auto &stream : httpStreams_) {
    closeHttpStream(stream, false);
  }
  for (auto &id : terminalIds_) {
    id = 0;
  }
  activeTerminals_ = 0;
}

void Tunnel::queueBytesChunked(uint8_t type, uint16_t streamId, const uint8_t *data, size_t length) {
  size_t offset = 0;
  while (offset < length) {
    const size_t chunk = min(length - offset, MAX_PAYLOAD_BYTES);
    queueFrame(type, streamId, data + offset, chunk);
    offset += chunk;
  }
}

void Tunnel::queueTextFrame(uint8_t type, uint16_t streamId, const String &text) {
  const size_t copyLength = min(static_cast<size_t>(text.length()), MAX_PAYLOAD_BYTES);
  queueFrame(type, streamId, reinterpret_cast<const uint8_t *>(text.c_str()), copyLength);
}

void Tunnel::queueFrame(uint8_t type, uint16_t streamId, const uint8_t *payload,
                        size_t payloadLength) {
  const uint8_t header[FRAME_HEADER_BYTES] = {
      type,
      static_cast<uint8_t>(streamId >> 8),
      static_cast<uint8_t>(streamId & 0xff),
  };
  wsClient_.queueBinary(header, FRAME_HEADER_BYTES, payload, payloadLength);
}

long Tunnel::parseHeaderLong(const String &headers, const char *lowerName) {
  const String value = parseHeaderValue(headers, lowerName);
  return value.isEmpty() ? -1 : value.toInt();
}

String Tunnel::parseHeaderValue(const String &headers, const char *lowerName) {
  String lowered = headers;
  lowered.toLowerCase();
  const String needle = "\r\n" + String(lowerName) + ":";
  const int index = lowered.indexOf(needle);
  if (index < 0) {
    return "";
  }

  const int valueStart = index + needle.length();
  const int lineEnd = headers.indexOf("\r\n", valueStart);
  String value = lineEnd < 0 ? headers.substring(valueStart) : headers.substring(valueStart, lineEnd);
  value.trim();
  return value;
}
