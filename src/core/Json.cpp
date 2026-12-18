#include "Json.h"

namespace Json {

String quote(const String &value) {
  String escaped;
  escaped.reserve(value.length() + 2);
  escaped += '"';

  for (char ch : value) {
    if (ch == '"' || ch == '\\') {
      escaped += '\\';
      escaped += ch;
      continue;
    }

    if (static_cast<uint8_t>(ch) < 0x20) {
      char unicodeEscape[7];
      snprintf(unicodeEscape, sizeof(unicodeEscape), "\\u%04x", static_cast<uint8_t>(ch));
      escaped += unicodeEscape;
      continue;
    }

    escaped += ch;
  }

  escaped += '"';
  return escaped;
}

ObjectBuilder::ObjectBuilder() {
  buffer_ = "{";
}

void ObjectBuilder::beginField(const char *key) {
  if (hasField_) {
    buffer_ += ',';
  }
  hasField_ = true;
  buffer_ += '"';
  buffer_ += key;
  buffer_ += "\":";
}

ObjectBuilder &ObjectBuilder::field(const char *key, const String &value) {
  beginField(key);
  buffer_ += quote(value);
  return *this;
}

ObjectBuilder &ObjectBuilder::field(const char *key, const char *value) {
  return field(key, String(value ? value : ""));
}

ObjectBuilder &ObjectBuilder::field(const char *key, int value) {
  beginField(key);
  buffer_ += String(value);
  return *this;
}

ObjectBuilder &ObjectBuilder::field(const char *key, long value) {
  beginField(key);
  buffer_ += String(value);
  return *this;
}

ObjectBuilder &ObjectBuilder::field(const char *key, unsigned long value) {
  beginField(key);
  buffer_ += String(value);
  return *this;
}

ObjectBuilder &ObjectBuilder::field(const char *key, bool value) {
  beginField(key);
  buffer_ += value ? "true" : "false";
  return *this;
}

ObjectBuilder &ObjectBuilder::rawField(const char *key, const String &rawJson) {
  beginField(key);
  buffer_ += rawJson;
  return *this;
}

String ObjectBuilder::build() const {
  return buffer_ + "}";
}

StreamParser::StreamParser(const char *text, size_t length)
    : buffer_(text), length_(length) {}

StreamParser::StreamParser(Client &client, unsigned long timeoutMs, size_t maxBytes)
    : client_(&client), timeoutMs_(timeoutMs), maxBytes_(maxBytes) {}

int StreamParser::readRawByte() {
  if (buffer_) {
    if (offset_ >= length_) {
      return -1;
    }
    return static_cast<uint8_t>(buffer_[offset_++]);
  }

  if (!client_ || bytesRead_ >= maxBytes_) {
    return -1;
  }

  const unsigned long startMs = millis();
  while (millis() - startMs < timeoutMs_) {
    if (client_->available() > 0) {
      const int byte = client_->read();
      if (byte >= 0) {
        bytesRead_++;
        return byte;
      }
    } else if (!client_->connected()) {
      return -1;
    }
    yield();
  }
  return -1;
}

int StreamParser::peek() {
  if (pushedByte_ == -2) {
    pushedByte_ = readRawByte();
  }
  return pushedByte_;
}

int StreamParser::next() {
  const int byte = peek();
  pushedByte_ = -2;
  return byte;
}

void StreamParser::skipWhitespace() {
  for (;;) {
    const int ch = peek();
    if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
      next();
    } else {
      break;
    }
  }
}

bool StreamParser::readString(String &out, size_t maxLength) {
  skipWhitespace();
  if (peek() != '"') {
    return false;
  }
  next();
  out = "";

  for (;;) {
    const int ch = next();
    if (ch < 0) {
      return false;
    }
    if (ch == '"') {
      return true;
    }

    char decoded = static_cast<char>(ch);
    if (ch == '\\') {
      const int escaped = next();
      if (escaped < 0) {
        return false;
      }
      switch (escaped) {
        case '"':
        case '\\':
        case '/':
          decoded = static_cast<char>(escaped);
          break;
        case 'n':
          decoded = '\n';
          break;
        case 'r':
          decoded = '\r';
          break;
        case 't':
          decoded = '\t';
          break;
        case 'b':
          decoded = '\b';
          break;
        case 'f':
          decoded = '\f';
          break;
        case 'u': {
          uint16_t codePoint = 0;
          for (int digit = 0; digit < 4; digit++) {
            const int hex = next();
            if (hex < 0) {
              return false;
            }
            codePoint <<= 4;
            if (hex >= '0' && hex <= '9') {
              codePoint |= static_cast<uint16_t>(hex - '0');
            } else if (hex >= 'a' && hex <= 'f') {
              codePoint |= static_cast<uint16_t>(hex - 'a' + 10);
            } else if (hex >= 'A' && hex <= 'F') {
              codePoint |= static_cast<uint16_t>(hex - 'A' + 10);
            }
          }
          decoded = codePoint < 0x80 ? static_cast<char>(codePoint) : '?';
          break;
        }
        default:
          decoded = static_cast<char>(escaped);
          break;
      }
    }

    if (out.length() < maxLength) {
      out += decoded;
    }
  }
}

bool StreamParser::readBool(bool &out) {
  skipWhitespace();
  const int first = peek();
  if (first == 't') {
    const char expected[] = "true";
    for (int index = 0; index < 4; index++) {
      if (next() != expected[index]) {
        return false;
      }
    }
    out = true;
    return true;
  }
  if (first == 'f') {
    const char expected[] = "false";
    for (int index = 0; index < 5; index++) {
      if (next() != expected[index]) {
        return false;
      }
    }
    out = false;
    return true;
  }
  return false;
}

bool StreamParser::readNumber(long &out) {
  skipWhitespace();
  String digits;
  bool started = false;
  bool seenDecimal = false;

  for (;;) {
    const int ch = peek();
    const bool isPart = (ch >= '0' && ch <= '9') || (!started && ch == '-') ||
                        ch == '.' || ch == 'e' || ch == 'E' || ch == '+';
    if (!isPart) {
      break;
    }
    started = true;
    next();
    if (ch == '.' || ch == 'e' || ch == 'E') {
      seenDecimal = true;
    }
    if (!seenDecimal && digits.length() < 16) {
      digits += static_cast<char>(ch);
    }
  }

  if (!started) {
    return false;
  }
  out = digits.toInt();
  return true;
}

bool StreamParser::skipStringLiteral() {
  if (next() != '"') {
    return false;
  }
  for (;;) {
    const int ch = next();
    if (ch < 0) {
      return false;
    }
    if (ch == '"') {
      return true;
    }
    if (ch == '\\' && next() < 0) {
      return false;
    }
  }
}

bool StreamParser::skipValue() {
  skipWhitespace();
  const int first = peek();
  if (first < 0) {
    return false;
  }
  if (first == '"') {
    return skipStringLiteral();
  }
  if (first == '{' || first == '[') {
    int depth = 0;
    do {
      const int ch = peek();
      if (ch < 0) {
        return false;
      }
      if (ch == '"') {
        if (!skipStringLiteral()) {
          return false;
        }
        continue;
      }
      next();
      if (ch == '{' || ch == '[') {
        depth++;
      } else if (ch == '}' || ch == ']') {
        depth--;
      }
    } while (depth > 0);
    return true;
  }

  // Primitive: true, false, null, or number.
  while (true) {
    const int ch = peek();
    if (ch < 0 || ch == ',' || ch == '}' || ch == ']' || ch == ' ' || ch == '\t' ||
        ch == '\r' || ch == '\n') {
      break;
    }
    next();
  }
  return true;
}

bool StreamParser::forEachObjectField(std::function<bool(const String &key)> onField) {
  skipWhitespace();
  if (peek() != '{') {
    return false;
  }
  next();

  skipWhitespace();
  if (peek() == '}') {
    next();
    return true;
  }

  for (;;) {
    String key;
    if (!readString(key, 64)) {
      return false;
    }
    skipWhitespace();
    if (next() != ':') {
      return false;
    }
    skipWhitespace();

    if (!onField(key)) {
      if (!skipValue()) {
        return false;
      }
    }

    skipWhitespace();
    const int sep = next();
    if (sep == '}') {
      return true;
    }
    if (sep != ',') {
      return false;
    }
  }
}

bool StreamParser::forEachArrayElement(std::function<bool()> onElement) {
  skipWhitespace();
  if (peek() != '[') {
    return false;
  }
  next();

  skipWhitespace();
  if (peek() == ']') {
    next();
    return true;
  }

  for (;;) {
    skipWhitespace();
    if (!onElement()) {
      if (!skipValue()) {
        return false;
      }
    }

    skipWhitespace();
    const int sep = next();
    if (sep == ']') {
      return true;
    }
    if (sep != ',') {
      return false;
    }
  }
}

}  // namespace Json
