#pragma once
#include <Arduino.h>
#include <functional>

// Holding the BOOT button for 10 s sends termlet back to setup, for when every passkey or the
// password is lost. GPIO 0 is only a strapping pin at power-on, so it is free to read later.
// The board has no LED to show it, so progress goes to the open terminals as text.
class ResetButton {
 public:
  // left: whole seconds still to hold (10..1), 0 when the reset starts, -1 when let go early.
  using Progress = std::function<void(int left)>;

  explicit ResetButton(int pin) : pin_(pin) {}

  void begin(Progress progress) {
    pinMode(pin_, INPUT_PULLUP);
    progress_ = progress;
  }

  // Returns true once, when the button has been held long enough.
  bool held() {
    if (digitalRead(pin_) == HIGH) {
      if (shown_ > 0) progress_(-1);
      down_ = false;
      shown_ = 0;
      return false;
    }
    if (!down_) down_ = true, since_ = millis();
    unsigned long ms = millis() - since_;
    if (ms < SHOW_MS) return false;  // a tap
    int left = ms >= HOLD_MS ? 0 : (HOLD_MS - ms + 999) / 1000;
    if (left != shown_) progress_(shown_ = left);
    return left == 0;
  }

 private:
  static constexpr unsigned long HOLD_MS = 10000;
  static constexpr unsigned long SHOW_MS = 300;
  int pin_;
  Progress progress_;
  bool down_ = false;
  unsigned long since_ = 0;
  int shown_ = 0;  // the last left shown; 0 when nothing is on screen
};
