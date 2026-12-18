#include "ResetButton.h"

ResetButton::ResetButton(int pin) : pin_(pin) {}

void ResetButton::begin(ProgressCallback onProgress) {
  pinMode(pin_, INPUT_PULLUP);
  onProgress_ = onProgress;
}

bool ResetButton::pollHeld() {
  if (digitalRead(pin_) == HIGH) {
    if (lastReportedSeconds_ > 0 && onProgress_) {
      onProgress_(-1);
    }
    pressed_ = false;
    lastReportedSeconds_ = 0;
    return false;
  }

  if (!pressed_) {
    pressed_ = true;
    pressedAtMs_ = millis();
  }

  const unsigned long heldMs = millis() - pressedAtMs_;
  if (heldMs < TAP_DEBOUNCE_MS) {
    return false;
  }

  const int secondsRemaining =
      heldMs >= HOLD_DURATION_MS ? 0 : static_cast<int>((HOLD_DURATION_MS - heldMs + 999) / 1000);

  if (secondsRemaining != lastReportedSeconds_) {
    lastReportedSeconds_ = secondsRemaining;
    if (onProgress_) {
      onProgress_(secondsRemaining);
    }
  }

  return secondsRemaining == 0;
}
