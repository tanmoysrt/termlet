#include "Target.h"
#include "../core/Config.h"
#include "../core/Json.h"

void Target::begin(SerialWriter writer) {
  writer_ = writer;
}

void Target::handleMessage(const String &message) {
  if (!message.startsWith("hi;")) {
    return;
  }

  const int splitIndex = message.indexOf(';', 3);
  const String name = message.substring(3, splitIndex < 0 ? message.length() : splitIndex);
  const String cards = splitIndex < 0 ? "" : message.substring(splitIndex + 1);

  if (!isValidToken(name, MAX_NAME_LENGTH, false) || !isValidToken(cards, MAX_CARDS_LENGTH, true)) {
    return;
  }

  std::lock_guard<std::mutex> guard(lock_);
  name_ = name;
  cards_ = cards;
  lastSeenMs_ = millis();
  everSeen_ = true;
}

bool Target::isOnline() {
  std::lock_guard<std::mutex> guard(lock_);
  return everSeen_ && (millis() - lastSeenMs_) < ONLINE_TIMEOUT_MS;
}

void Target::probe() {
  sendCommand("ping");
}

bool Target::sendSysrq(const char *action) {
  if (!isOnline()) {
    return false;
  }
  sendCommand(String("sysrq;") + action);
  return true;
}

String Target::toJson() {
  std::lock_guard<std::mutex> guard(lock_);
  const long secondsAgo = everSeen_ ? static_cast<long>((millis() - lastSeenMs_) / 1000) : -1;

  return Json::ObjectBuilder()
      .field("name", name_)
      .field("cards", cards_)
      .field("seen", secondsAgo)
      .build();
}

void Target::sendCommand(const String &command) {
  if (!writer_) {
    return;
  }

  const String framed = String(Config::PROTOCOL_MARKER) + command + Config::PROTOCOL_END;
  writer_(reinterpret_cast<const uint8_t *>(framed.c_str()), framed.length());
}

bool Target::isValidToken(const String &value, size_t maxLength, bool allowCommas) {
  if (value.length() > maxLength || (!allowCommas && value.isEmpty())) {
    return false;
  }

  for (char ch : value) {
    const bool isLower = ch >= 'a' && ch <= 'z';
    const bool isDigit = ch >= '0' && ch <= '9';
    if (!isLower && !isDigit && ch != '-' && !(allowCommas && ch == ',')) {
      return false;
    }
  }
  return true;
}
