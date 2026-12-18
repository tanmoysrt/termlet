#pragma once
#include <Arduino.h>

// Lightweight JSON serialization helpers that avoid dynamic DOM trees on the ESP32.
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

}  // namespace Json
