#pragma once
#include <Arduino.h>
#include <functional>

// Detects a 10-second hold on the BOOT button (GPIO 0) to return the board to setup mode.
// GPIO 0 is only sampled as a strapping pin at power-on, so it is safe to read as an input
// after boot. Progress is delivered to open terminals as text.
class ResetButton {
 public:
  // secondsRemaining: 10..1 while held, 0 when reset triggers, -1 if released early.
  using ProgressCallback = std::function<void(int secondsRemaining)>;

  explicit ResetButton(int pin);

  void begin(ProgressCallback onProgress);

  // Polls the button state and returns true once the hold duration is reached.
  bool pollHeld();

 private:
  static constexpr unsigned long HOLD_DURATION_MS = 10000;
  static constexpr unsigned long TAP_DEBOUNCE_MS = 300;

  int pin_;
  ProgressCallback onProgress_;
  bool pressed_ = false;
  unsigned long pressedAtMs_ = 0;
  int lastReportedSeconds_ = 0;
};
