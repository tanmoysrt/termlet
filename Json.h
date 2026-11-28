#pragma once
#include <Arduino.h>

namespace Json {

// A JSON string literal, with quotes, backslashes and control characters escaped.
inline String str(const String &s) {
  String out = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    if ((uint8_t)c < 0x20) {
      char esc[7];
      snprintf(esc, sizeof(esc), "\\u%04x", c);
      out += esc;
      continue;
    }
    out += c;
  }
  return out + "\"";
}

}  // namespace Json
