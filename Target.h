#pragma once
#include <Arduino.h>
#include <functional>
#include <mutex>
#include "Json.h"

// The computer on the other end of the serial cable. Its bridge (target/console) says
// "hi;NAME;CARDS" every few seconds, so termlet knows it is up and which network cards it
// has. Messages ride in the serial stream as ESC _ termlet;... ESC \ (SerialBridge strips them).
// Read from the loop task and the tunnel task, so state sits behind a lock.
class Target {
 public:
  using Write = std::function<void(const uint8_t *, size_t)>;

  void begin(Write write) { write_ = write; }

  // A message from the bridge, without its ESC _ termlet; and ESC \.
  void message(const String &msg) {
    if (!msg.startsWith("hi;")) return;
    int split = msg.indexOf(';', 3);
    String name = msg.substring(3, split < 0 ? msg.length() : split);
    String cards = split < 0 ? "" : msg.substring(split + 1);
    if (!valid(name, 16, false) || !valid(cards, 80, true)) return;
    std::lock_guard<std::mutex> hold(lock_);
    name_ = name;
    cards_ = cards;
    seen_ = millis();
    ever_ = true;
  }

  bool online() {
    std::lock_guard<std::mutex> hold(lock_);
    return ever_ && millis() - seen_ < ONLINE_MS;
  }

  // Ask the bridge to say hi now.
  void probe() { send("ping"); }

  // what: "reboot" or "off". The bridge syncs and remounts read-only first.
  bool sysrq(const char *what) {
    if (!online()) return false;
    send(String("sysrq;") + what);
    return true;
  }

  // {"name","cards","seen"}: seen is seconds since the last hi, or -1 if it never said hi.
  String json() {
    std::lock_guard<std::mutex> hold(lock_);
    long seen = ever_ ? (long)((millis() - seen_) / 1000) : -1;
    return "{\"name\":" + Json::str(name_) + ",\"cards\":" + Json::str(cards_) + ",\"seen\":" + String(seen) + "}";
  }

 private:
  static constexpr unsigned long ONLINE_MS = 15000;  // three missed hellos

  Write write_;
  std::mutex lock_;
  String name_, cards_;
  unsigned long seen_ = 0;
  bool ever_ = false;

  void send(const String &msg) {
    if (!write_) return;
    String out = "\x1b_termlet;" + msg + "\x1b\\";
    write_((const uint8_t *)out.c_str(), out.length());
  }

  // Lowercase letters, digits and dashes; cards also have commas.
  static bool valid(const String &s, size_t max, bool cards) {
    if (s.length() > max || (!cards && s.isEmpty())) return false;
    for (char c : s)
      if (!isdigit(c) && !(c >= 'a' && c <= 'z') && c != '-' && !(cards && c == ',')) return false;
    return true;
  }
};
