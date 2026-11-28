#pragma once
#include <Arduino.h>

// Holding the BOOT button for 10 s sends tiny-kvm back to setup, for when every passkey or the
// password is lost. GPIO 0 is only a strapping pin at power-on, so it is free to read later.
class ResetButton {
 public:
  ResetButton(int pin, int ledPin) : pin_(pin), led_(ledPin) {}

  void begin() { pinMode(pin_, INPUT_PULLUP); }

  // Returns true once, when the button has been held long enough.
  bool held() {
    if (digitalRead(pin_) == HIGH) {
      since_ = 0;
      return false;
    }
    if (!since_) since_ = millis() | 1;
    digitalWrite(led_, (millis() / 60) % 2);  // flicker while held
    return millis() - since_ >= HOLD_MS;
  }

 private:
  static constexpr unsigned long HOLD_MS = 10000;
  int pin_, led_;
  unsigned long since_ = 0;
};
