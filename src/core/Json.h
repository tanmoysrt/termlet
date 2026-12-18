#pragma once
#include <Arduino.h>
#include <Client.h>
#include <functional>

// Lightweight JSON serialization and zero-DOM streaming parser for the ESP8266.
namespace Json {

String quote(const String &value);

class ObjectBuilder {
 public:
  ObjectBuilder();

  ObjectBuilder &field(const char *key, const String &value);
  ObjectBuilder &field(const char *key, const char *value);
  ObjectBuilder &field(const char *key, int value);
  ObjectBuilder &field(const char *key, long value);
  ObjectBuilder &field(const char *key, unsigned long value);
  ObjectBuilder &field(const char *key, bool value);
  ObjectBuilder &rawField(const char *key, const String &rawJson);

  String build() const;

 private:
  void beginField(const char *key);

  String buffer_;
  bool hasField_ = false;
};

// Streaming JSON parser that consumes directly from a Stream or memory buffer without
// building a DOM tree in RAM. Callbacks return true if they consumed the current value,
// or false to let the parser skip it automatically.
class StreamParser {
 public:
  StreamParser(const char *text, size_t length);
  StreamParser(Client &client, unsigned long timeoutMs, size_t maxBytes = 65536);

  int peek();
  int next();
  void skipWhitespace();

  bool readString(String &out, size_t maxLength = 256);
  bool readBool(bool &out);
  bool readNumber(long &out);
  bool skipValue();

  bool forEachObjectField(std::function<bool(const String &key)> onField);
  bool forEachArrayElement(std::function<bool()> onElement);

 private:
  int readRawByte();
  bool skipStringLiteral();

  Client *client_ = nullptr;
  const char *buffer_ = nullptr;
  size_t length_ = 0;
  size_t offset_ = 0;
  unsigned long timeoutMs_ = 0;
  size_t maxBytes_ = 0;
  size_t bytesRead_ = 0;
  int pushedByte_ = -2;  // -2 = empty, -1 = EOF, 0..255 = peeked byte
};

}  // namespace Json
