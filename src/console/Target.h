#pragma once
#include <Arduino.h>
#include <functional>

// Tracks the target host connected over USB serial via periodic "hi;NAME;CARDS" heartbeats
// sent by target/console, and sends in-band control commands (ping, sysrq) back to it.
class Target {
 public:
  using SerialWriter = std::function<void(const uint8_t *, size_t)>;

  void begin(SerialWriter writer);
  void handleMessage(const String &message);

  bool isOnline() const;
  void probe();
  bool sendSysrq(const char *action);
  String toJson() const;

 private:
  static constexpr unsigned long ONLINE_TIMEOUT_MS = 15000;
  static constexpr size_t MAX_NAME_LENGTH = 16;
  static constexpr size_t MAX_CARDS_LENGTH = 80;

  void sendCommand(const String &command);
  static bool isValidToken(const String &value, size_t maxLength, bool allowCommas);

  SerialWriter writer_;
  String name_;
  String cards_;
  unsigned long lastSeenMs_ = 0;
  bool everSeen_ = false;
};
