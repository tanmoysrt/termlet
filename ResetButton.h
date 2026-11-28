#pragma once
#include <Arduino.h>

// Holding the BOOT button for 10 s sends termlet back to setup, for when every passkey or the
// password is lost. GPIO 0 is only a strapping pin at power-on, so it is free to read later.
class ResetButton {
 public:
  ResetButton(int pin, int ledPin) : pin_(pin), led_(ledPin) {}

  void begin() { pinMode(pin_, INPUT_PULLUP); }

  // Returns true once, when the button has been held long enough, after three slow blinks.
  bool held() {
    if (digitalRead(pin_) == HIGH) {
      down_ = false;
      return false;
    }
    if (!down_) down_ = true, since_ = millis();
    if (!holding()) return false;
    digitalWrite(led_, (millis() / 60) % 2);  // flicker while held
    if (millis() - since_ < HOLD_MS) return false;
    confirm();
    return true;
  }

  // Held past a tap: the LED is ours, not the Wi-Fi status.
  bool holding() const { return down_ && millis() - since_ >= SHOW_MS; }

 private:
  static constexpr unsigned long HOLD_MS = 10000;
  static constexpr unsigned long SHOW_MS = 300;
  int pin_, led_;
  bool down_ = false;
  unsigned long since_ = 0;

  // The board restarts right after, so blocking here is fine.
  void confirm() {
    for (int i = 0; i < 3; i++) {
      digitalWrite(led_, HIGH);
      delay(400);
      digitalWrite(led_, LOW);
      delay(250);
    }
  }
};
