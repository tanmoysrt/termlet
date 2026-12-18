#include "WsClient.h"
#include <new>
#include <string.h>

void WsClient::begin(const String &host, uint16_t port, const String &path,
                     const String &authHeader) {
  host_ = host;
  port_ = port;
  path_ = path;
  authHeader_ = authHeader;
  if (!txBatch_) {
    txBatch_.reset(new (std::nothrow) uint8_t[TX_BATCH_CAPACITY]);
  }
  if (!rxBuffer_) {
    rxBuffer_.reset(new (std::nothrow) uint8_t[RX_BUFFER_CAPACITY]);
  }
  configured_ = txBatch_ && rxBuffer_;
  lastAttemptMs_ = 0;
}

void WsClient::loop() {
  if (!configured_) {
    return;
  }

  if (!connected_) {
    if (lastAttemptMs_ != 0 && (millis() - lastAttemptMs_) < RECONNECT_INTERVAL_MS) {
      return;
    }
    lastAttemptMs_ = millis();
    if (connectAndHandshake()) {
      connected_ = true;
      lastRxMs_ = millis();
      lastPingMs_ = millis();
      if (onState_) {
        onState_(true);
      }
    }
    return;
  }

  if (!tls_ || !tls_->connected()) {
    handleDisconnect();
    return;
  }

  pumpIncoming();
  if (connected_) {
    pumpHeartbeat();
  }
}

void WsClient::disconnect() {
  txBatchLength_ = 0;
  if (tls_) {
    tls_->stop();
    tls_.reset();
  }
  if (connected_) {
    connected_ = false;
    if (onState_) {
      onState_(false);
    }
  }
}

bool WsClient::queueBinary(const uint8_t *prefix, size_t prefixLen, const uint8_t *payload,
                           size_t payloadLen) {
  return sendRawFrame(0x02, prefix, prefixLen, payload, payloadLen);
}

bool WsClient::flushBatch() {
  if (txBatchLength_ == 0) {
    return true;
  }
  if (!connected_ || !tls_ || !tls_->connected()) {
    txBatchLength_ = 0;
    return false;
  }

  const size_t written = tls_->write(txBatch_.get(), txBatchLength_);
  const bool ok = written == txBatchLength_;
  txBatchLength_ = 0;
  if (!ok) {
    handleDisconnect();
  }
  return ok;
}

bool WsClient::connectAndHandshake() {
  tls_.reset(new (std::nothrow) Platform::TlsClient());
  if (!tls_) {
    return false;
  }
  const uint32_t maxBlock = Platform::maxFreeBlock();
  const int txBufferSize = maxBlock >= 14000 ? 4096 : maxBlock >= 10000 ? 2048 : 1024;
  Platform::configureTls(*tls_, txBufferSize);
  tls_->setTimeout(IO_TIMEOUT_MS);
  tls_->setNoDelay(true);

  if (!tls_->connect(host_.c_str(), port_)) {
    tls_.reset();
    return false;
  }

  uint8_t nonce[16];
  Platform::fillRandom(nonce, sizeof(nonce));
  const String wsKey = encodeBase64(nonce, sizeof(nonce));

  String request = "GET " + path_ +
                   " HTTP/1.1\r\n"
                   "Host: " +
                   host_ +
                   "\r\n"
                   "Upgrade: websocket\r\n"
                   "Connection: Upgrade\r\n"
                   "Sec-WebSocket-Key: " +
                   wsKey +
                   "\r\n"
                   "Sec-WebSocket-Version: 13\r\n";
  if (!authHeader_.isEmpty()) {
    request += authHeader_ + "\r\n";
  }
  request += "\r\n";

  if (tls_->write(reinterpret_cast<const uint8_t *>(request.c_str()), request.length()) !=
      request.length()) {
    tls_.reset();
    return false;
  }

  String statusLine;
  if (!readHeaderLine(statusLine, IO_TIMEOUT_MS) || statusLine.indexOf(" 101 ") < 0) {
    tls_.reset();
    return false;
  }

  String line;
  for (int count = 0; count < MAX_HEADER_LINES; count++) {
    if (!readHeaderLine(line, IO_TIMEOUT_MS)) {
      tls_.reset();
      return false;
    }
    if (line.isEmpty()) {
      return tls_->connected();
    }
  }
  tls_.reset();
  return false;
}

void WsClient::pumpIncoming() {
  while (connected_ && tls_ && tls_->available() >= 2) {
    uint8_t header[2];
    if (!readExact(header, 2, 2000)) {
      handleDisconnect();
      return;
    }

    const uint8_t opcode = header[0] & 0x0f;
    const bool masked = (header[1] & 0x80) != 0;
    uint64_t payloadLen = header[1] & 0x7f;

    if (payloadLen == 126) {
      uint8_t ext[2];
      if (!readExact(ext, 2, 2000)) {
        handleDisconnect();
        return;
      }
      payloadLen = (static_cast<uint64_t>(ext[0]) << 8) | ext[1];
    } else if (payloadLen == 127) {
      uint8_t ext[8];
      if (!readExact(ext, 8, 2000)) {
        handleDisconnect();
        return;
      }
      payloadLen = 0;
      for (int i = 0; i < 8; i++) {
        payloadLen = (payloadLen << 8) | ext[i];
      }
    }

    uint8_t maskKey[4] = {};
    if (masked && !readExact(maskKey, 4, 2000)) {
      handleDisconnect();
      return;
    }

    lastRxMs_ = millis();

    if (payloadLen > RX_BUFFER_CAPACITY) {
      // Drain oversized frames cleanly without blowing RAM.
      uint8_t sink[128];
      uint64_t remaining = payloadLen;
      while (remaining > 0) {
        const size_t chunk = static_cast<size_t>(min<uint64_t>(remaining, sizeof(sink)));
        if (!readExact(sink, chunk, 3000)) {
          handleDisconnect();
          return;
        }
        remaining -= chunk;
      }
      continue;
    }

    const size_t len = static_cast<size_t>(payloadLen);
    if (len > 0 && !readExact(rxBuffer_.get(), len, 5000)) {
      handleDisconnect();
      return;
    }
    if (masked) {
      for (size_t i = 0; i < len; i++) {
        rxBuffer_[i] ^= maskKey[i & 3];
      }
    }

    if (opcode == 0x02) {
      if (onBinary_) {
        onBinary_(rxBuffer_.get(), len);
      }
    } else {
      handleControlFrame(opcode, rxBuffer_.get(), len);
    }
  }
}

bool WsClient::readExact(uint8_t *dest, size_t length, unsigned long timeoutMs) {
  size_t got = 0;
  const unsigned long startMs = millis();
  while (got < length) {
    const int avail = tls_->available();
    if (avail > 0) {
      const int n = tls_->read(dest + got, min(static_cast<size_t>(avail), length - got));
      if (n > 0) {
        got += static_cast<size_t>(n);
        continue;
      }
    }
    if (!tls_->connected() && tls_->available() <= 0) {
      return false;
    }
    if (millis() - startMs > timeoutMs) {
      return false;
    }
    yield();
  }
  return true;
}

bool WsClient::readHeaderLine(String &out, unsigned long timeoutMs) {
  out = "";
  const unsigned long startMs = millis();
  while (millis() - startMs < timeoutMs) {
    if (tls_->available() > 0) {
      const int ch = tls_->read();
      if (ch < 0) {
        continue;
      }
      if (ch == '\n') {
        if (out.endsWith("\r")) {
          out.remove(out.length() - 1);
        }
        return true;
      }
      if (out.length() < MAX_HEADER_LINE_BYTES) {
        out += static_cast<char>(ch);
      }
      continue;
    }
    if (!tls_->connected()) {
      return false;
    }
    yield();
  }
  return false;
}

void WsClient::handleControlFrame(uint8_t opcode, const uint8_t *payload, size_t length) {
  if (opcode == 0x08) {
    handleDisconnect();
  } else if (opcode == 0x09) {
    sendRawFrame(0x0a, nullptr, 0, payload, min(length, static_cast<size_t>(125)));
    flushBatch();
  }
  // Pong (0x0a) already updated lastRxMs_.
}

bool WsClient::sendRawFrame(uint8_t opcode, const uint8_t *prefix, size_t prefixLen,
                            const uint8_t *payload, size_t payloadLen) {
  if (!connected_) {
    return false;
  }

  const size_t totalPayload = prefixLen + payloadLen;
  const size_t headerLen = (totalPayload < 126 ? 2 : 4) + 4;  // +4 client mask key
  const size_t frameLen = headerLen + totalPayload;
  if (frameLen > TX_BATCH_CAPACITY) {
    return false;
  }

  if (txBatchLength_ + frameLen > TX_BATCH_CAPACITY) {
    if (!flushBatch()) {
      return false;
    }
  }

  uint8_t *out = txBatch_.get() + txBatchLength_;
  size_t pos = 0;
  out[pos++] = 0x80 | (opcode & 0x0f);
  if (totalPayload < 126) {
    out[pos++] = 0x80 | static_cast<uint8_t>(totalPayload);
  } else {
    out[pos++] = 0x80 | 126;
    out[pos++] = static_cast<uint8_t>((totalPayload >> 8) & 0xff);
    out[pos++] = static_cast<uint8_t>(totalPayload & 0xff);
  }

  const uint32_t maskWord = Platform::randomWord();
  const uint8_t mask[4] = {
      static_cast<uint8_t>(maskWord & 0xff),
      static_cast<uint8_t>((maskWord >> 8) & 0xff),
      static_cast<uint8_t>((maskWord >> 16) & 0xff),
      static_cast<uint8_t>((maskWord >> 24) & 0xff),
  };
  memcpy(out + pos, mask, 4);
  pos += 4;

  size_t maskIndex = 0;
  for (size_t i = 0; i < prefixLen; i++) {
    out[pos++] = prefix[i] ^ mask[maskIndex++ & 3];
  }
  for (size_t i = 0; i < payloadLen; i++) {
    out[pos++] = payload[i] ^ mask[maskIndex++ & 3];
  }

  txBatchLength_ += frameLen;
  return true;
}

void WsClient::handleDisconnect() {
  txBatchLength_ = 0;
  if (tls_) {
    tls_->stop();
    tls_.reset();
  }
  if (connected_) {
    connected_ = false;
    lastAttemptMs_ = millis();
    if (onState_) {
      onState_(false);
    }
  }
}

void WsClient::pumpHeartbeat() {
  const unsigned long now = millis();
  if (now - lastRxMs_ > HEARTBEAT_TIMEOUT_MS) {
    handleDisconnect();
    return;
  }
  if (now - lastPingMs_ >= HEARTBEAT_INTERVAL_MS) {
    lastPingMs_ = now;
    sendRawFrame(0x09, nullptr, 0, nullptr, 0);
  }
}

String WsClient::encodeBase64(const uint8_t *bytes, size_t length) {
  static constexpr char TABLE[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  String out;
  out.reserve(((length + 2) / 3) * 4);
  for (size_t i = 0; i < length; i += 3) {
    const uint32_t v = (static_cast<uint32_t>(bytes[i]) << 16) |
                       (i + 1 < length ? static_cast<uint32_t>(bytes[i + 1]) << 8 : 0) |
                       (i + 2 < length ? static_cast<uint32_t>(bytes[i + 2]) : 0);
    out += TABLE[(v >> 18) & 0x3f];
    out += TABLE[(v >> 12) & 0x3f];
    out += (i + 1 < length) ? TABLE[(v >> 6) & 0x3f] : '=';
    out += (i + 2 < length) ? TABLE[v & 0x3f] : '=';
  }
  return out;
}
