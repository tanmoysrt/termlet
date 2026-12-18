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

}  // namespace Json
