#pragma once
#include <Arduino.h>

namespace HttpCookies {

// Extracts the value for an exact cookie name from a raw Cookie header, or returns "".
String extract(const String &cookieHeader, const char *cookieName);

}  // namespace HttpCookies
