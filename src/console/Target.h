#pragma once
#include <Arduino.h>
#include <functional>
#include <mutex>

// Tracks the target host connected over USB serial via periodic "hi;NAME;CARDS" heartbeats
// sent by target/console, and sends in-band control commands (ping, sysrq) back to it.
// Thread-safe: accessed from both the main loop task and the Tunnel FreeRTOS task.
class Target {
 public:
  using SerialWriter = std::function<void(const uint8_t *, size_t)>;

  void begin(SerialWriter writer);

  // Processes a stripped in-band message from target/console.
  void handleMessage(const String &message);

  bool isOnline();
  void probe();

  // Sends a sysrq command ("reboot" or "off") when the target is online.
  bool sendSysrq(const char *action);

  // Returns {"name","cards","seen"} where seen is seconds since last heartbeat (-1 if never).
  String toJson();

 private:
  static constexpr unsigned long ONLINE_TIMEOUT_MS = 15000;  // Three missed 5 s heartbeats.
  static constexpr size_t MAX_NAME_LENGTH = 16;
  static constexpr size_t MAX_CARDS_LENGTH = 80;

  void sendCommand(const String &command);
  static bool isValidToken(const String &value, size_t maxLength, bool allowCommas);

  SerialWriter writer_;
  std::mutex lock_;
  String name_;
  String cards_;
  unsigned long lastSeenMs_ = 0;
  bool everSeen_ = false;
};
