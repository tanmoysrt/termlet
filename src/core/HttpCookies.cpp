#include "HttpCookies.h"

namespace HttpCookies {

String extract(const String &cookieHeader, const char *cookieName) {
  const String prefix = String(cookieName) + "=";
  int position = 0;
  const int headerLength = cookieHeader.length();

  while (position < headerLength) {
    while (position < headerLength && (cookieHeader[position] == ' ' || cookieHeader[position] == ';')) {
      position++;
    }

    int segmentEnd = cookieHeader.indexOf(';', position);
    if (segmentEnd < 0) {
      segmentEnd = headerLength;
    }

    if (cookieHeader.substring(position, position + prefix.length()) == prefix) {
      String value = cookieHeader.substring(position + prefix.length(), segmentEnd);
      value.trim();
      return value;
    }

    position = segmentEnd + 1;
  }

  return "";
}

}  // namespace HttpCookies
