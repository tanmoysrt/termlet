#include "Tunnel.h"
#include <cJSON.h>
#include "../core/Config.h"
#include "../core/TlsBundle.h"

void Tunnel::start(const String &relayHost, const String &boardToken, const Hooks &hooks) {
  if (outputBuffer_) {
    return;
  }

  relayHost_ = relayHost;
  boardToken_ = boardToken;
  hooks_ = hooks;
  outputBuffer_ = xStreamBufferCreate(OUTPUT_BUFFER_BYTES, 1);

  xTaskCreate(
      [](void *context) { static_cast<Tunnel *>(context)->runTask(); },
      "tunnel", TASK_STACK_BYTES, this, 1, nullptr);
}

void Tunnel::feedOutput(const uint8_t *data, size_t length) {
  if (outputBuffer_ && activeTerminals_ > 0) {
    xStreamBufferSend(outputBuffer_, data, length, 0);
  }
}

Tunnel::SetupState Tunnel::setupState() {
  std::lock_guard<std::mutex> guard(setupLock_);
  return setupState_;
}

void Tunnel::runTask() {
  wsClient_.onEvent([this](WStype_t eventType, uint8_t *payload, size_t length) {
    handleWebSocketEvent(eventType, payload, length);
  });
  wsClient_.setExtraHeaders(("Authorization: Bearer " + boardToken_).c_str());
  wsClient_.beginSslWithBundle(relayHost_.c_str(), 443, "/_board",
                               CA_BUNDLE_START, caBundleLength(), "");
  wsClient_.setReconnectInterval(10000);
  wsClient_.enableHeartbeat(15000, 5000, 2);

  for (;;) {
    if (networkReady_) {
      wsClient_.loop();
      pumpHttpStreams();
      pumpTerminalOutput();
      dispatchSetupCommands();
    } else if (online_) {
      wsClient_.disconnect();
    }

    vTaskDelay(pdMS_TO_TICKS(hasActiveStreams() ? 2 : 20));
  }
}

void Tunnel::handleWebSocketEvent(WStype_t eventType, uint8_t *payload, size_t length) {
  if (eventType == WStype_CONNECTED) {
    online_ = true;
    return;
  }

  if (eventType == WStype_DISCONNECTED) {
    online_ = false;
    resetSent_ = false;
    dropAllStreams();
    return;
  }

  if (eventType == WStype_BIN && length >= FRAME_HEADER_BYTES) {
    const uint8_t type = payload[0];
    const uint16_t streamId = (static_cast<uint16_t>(payload[1]) << 8) | payload[2];
    handleFrame(type, streamId, payload + FRAME_HEADER_BYTES, length - FRAME_HEADER_BYTES);
  }
}

void Tunnel::handleFrame(uint8_t type, uint16_t streamId, const uint8_t *payload, size_t length) {
  HttpStream *httpStream = streamId >= FIRST_HTTP_STREAM_ID ? findHttpStream(streamId) : nullptr;

  switch (type) {
    case HttpOpen:
      openHttpStream(streamId);
      return;
    case Data:
      if (httpStream) {
        httpStream->client.write(payload, length);
      }
      return;
    case Close:
      if (httpStream) {
        closeHttpStream(*httpStream, false);
      } else {
        closeTerminalStream(streamId);
      }
      return;
    case TermOpen:
      openTerminalStream(streamId);
      return;
    case TermBin:
      if (isKnownTerminal(streamId)) {
        hooks_.writeInput(payload, length);
      }
      return;
    case TermText:
      if (isKnownTerminal(streamId)) {
        sendControlReply(streamId, String(reinterpret_cast<const char *>(payload), length));
      }
      return;
    case Control:
      handleRelayControl(String(reinterpret_cast<const char *>(payload), length));
      return;
  }
}

void Tunnel::dispatchSetupCommands() {
  if (!online_) {
    return;
  }

  if (wantReset_) {
    if (!resetSent_) {
      sendTextFrame(Control, 0, "{\"cmd\":\"reset\"}");
      resetSent_ = true;
    }
    return;
  }

  if (wantCode_.exchange(false)) {
    sendTextFrame(Control, 0, "{\"cmd\":\"code\"}");
  }
}

void Tunnel::handleRelayControl(const String &jsonText) {
  cJSON *message = cJSON_Parse(jsonText.c_str());
  if (!message) {
    return;
  }

  const char *event = cJSON_GetStringValue(cJSON_GetObjectItem(message, "event"));
  const char *code = cJSON_GetStringValue(cJSON_GetObjectItem(message, "code"));
  cJSON *ttlItem = cJSON_GetObjectItem(message, "ttl");

  {
    std::lock_guard<std::mutex> guard(setupLock_);
    if (code) {
      const unsigned long ttlSeconds =
          cJSON_IsNumber(ttlItem) ? static_cast<unsigned long>(ttlItem->valuedouble) : 0;
      setupState_.code = code;
      setupState_.codeExpiresAtMs = millis() + 1000UL * ttlSeconds;
    } else if (event && strcmp(event, "reset") == 0) {
      setupState_.resetConfirmed = true;
      wantReset_ = false;
    } else if (event && strcmp(event, "enrolled") == 0) {
      const char *passkeyName = cJSON_GetStringValue(cJSON_GetObjectItem(message, "name"));
      setupState_.enrolledPasskey = passkeyName ? passkeyName : "Passkey";
    }
  }

  cJSON_Delete(message);
}

void Tunnel::openHttpStream(uint16_t streamId) {
  HttpStream *slot = findHttpStream(0);
  if (!slot || !slot->client.connect(IPAddress(127, 0, 0, 1), Config::HTTP_PORT, 1000)) {
    sendTextFrame(Close, streamId, "busy");
    return;
  }
  slot->streamId = streamId;
}

void Tunnel::pumpHttpStreams() {
  for (auto &stream : httpStreams_) {
    if (stream.streamId == 0) {
      continue;
    }

    const int available = stream.client.available();
    if (available > 0) {
      const int bytesRead = stream.client.read(
          txBuffer_ + FRAME_HEADER_BYTES, min(static_cast<size_t>(available), MAX_PAYLOAD_BYTES));
      if (bytesRead <= 0) {
        continue;
      }

      sendFrame(Data, stream.streamId, static_cast<size_t>(bytesRead));
      if (advanceHttpResponseState(stream, txBuffer_ + FRAME_HEADER_BYTES, static_cast<size_t>(bytesRead))) {
        closeHttpStream(stream, true);
      }
    } else if (!stream.client.connected()) {
      closeHttpStream(stream, true);
    }
  }
}

// ESP32 WebServer holds connections open up to 5 s after responding and blocks other clients
// meanwhile, so close the loopback socket immediately once Content-Length body bytes arrive.
bool Tunnel::advanceHttpResponseState(HttpStream &stream, const uint8_t *data, size_t length) {
  size_t offset = 0;
  while (!stream.headersComplete && offset < length) {
    stream.headerBuffer += static_cast<char>(data[offset++]);
    if (stream.headerBuffer.endsWith("\r\n\r\n") ||
        stream.headerBuffer.length() > MAX_TRACKED_HEADERS) {
      stream.headersComplete = true;
    }
  }

  if (!stream.headersComplete) {
    return false;
  }

  if (!stream.headerBuffer.isEmpty()) {
    stream.remainingBodyBytes = parseContentLength(stream.headerBuffer);
    stream.headerBuffer = "";
  }

  if (stream.remainingBodyBytes < 0) {
    return false;
  }

  stream.remainingBodyBytes -= static_cast<long>(length - offset);
  return stream.remainingBodyBytes <= 0;
}

long Tunnel::parseContentLength(String headers) {
  headers.toLowerCase();
  const int index = headers.indexOf("\r\ncontent-length:");
  return index < 0 ? -1 : headers.substring(index + 17).toInt();
}

void Tunnel::closeHttpStream(HttpStream &stream, bool notifyRelay) {
  stream.client.stop();
  if (notifyRelay) {
    sendFrame(Close, stream.streamId, 0);
  }
  stream = HttpStream();
}

Tunnel::HttpStream *Tunnel::findHttpStream(uint16_t streamId) {
  for (auto &stream : httpStreams_) {
    if (stream.streamId == streamId) {
      return &stream;
    }
  }
  return nullptr;
}

void Tunnel::openTerminalStream(uint16_t streamId) {
  uint16_t *slot = findTerminalSlot(0);
  if (!slot) {
    sendTextFrame(Close, streamId, "Too many terminals");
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
  size_t bytesRead = 0;
  for (size_t offset = 0;
       (bytesRead = hooks_.readHistory(offset, txBuffer_ + FRAME_HEADER_BYTES, MAX_PAYLOAD_BYTES)) > 0;
       offset += bytesRead) {
    sendFrame(TermBin, streamId, bytesRead);
  }
}

void Tunnel::pumpTerminalOutput() {
  if (activeTerminals_ == 0) {
    return;
  }

  const size_t bytesRead =
      xStreamBufferReceive(outputBuffer_, txBuffer_ + FRAME_HEADER_BYTES, MAX_PAYLOAD_BYTES, 0);
  if (bytesRead == 0) {
    return;
  }

  for (uint16_t streamId : terminalIds_) {
    if (streamId != 0) {
      sendFrame(TermBin, streamId, bytesRead);
    }
  }
}

void Tunnel::sendControlReply(uint16_t streamId, const String &message) {
  const String reply = hooks_.onControl(message);
  if (!reply.isEmpty()) {
    sendTextFrame(TermText, streamId, reply);
  }
}

bool Tunnel::hasActiveStreams() {
  if (activeTerminals_ > 0) {
    return true;
  }
  for (const auto &stream : httpStreams_) {
    if (stream.streamId != 0) {
      return true;
    }
  }
  return false;
}

void Tunnel::dropAllStreams() {
  for (auto &stream : httpStreams_) {
    if (stream.streamId != 0) {
      closeHttpStream(stream, false);
    }
  }
  for (auto &id : terminalIds_) {
    id = 0;
  }
  activeTerminals_ = 0;
}

void Tunnel::sendTextFrame(uint8_t type, uint16_t streamId, const String &text) {
  const size_t copyLength = min(static_cast<size_t>(text.length()), MAX_PAYLOAD_BYTES);
  memcpy(txBuffer_ + FRAME_HEADER_BYTES, text.c_str(), copyLength);
  sendFrame(type, streamId, copyLength);
}

void Tunnel::sendFrame(uint8_t type, uint16_t streamId, size_t payloadLength) {
  txBuffer_[0] = type;
  txBuffer_[1] = static_cast<uint8_t>(streamId >> 8);
  txBuffer_[2] = static_cast<uint8_t>(streamId & 0xff);
  wsClient_.sendBIN(txBuffer_, payloadLength + FRAME_HEADER_BYTES);
}
