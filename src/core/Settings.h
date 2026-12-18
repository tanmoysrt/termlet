#pragma once
#include <Arduino.h>
#include "Storage.h"

// Persistent board configuration backed by Storage (EEPROM).
class Settings {
 public:
  enum class Mode : uint8_t { Unset, Home, Anywhere };

  explicit Settings(Storage &storage);

  void begin();

  const String &wifiSsid() const { return wifiSsid_; }
  const String &wifiPassword() const { return wifiPassword_; }
  Mode mode() const { return mode_; }
  bool isSetupComplete() const { return setupComplete_; }
  bool isAnywhereMode() const { return mode_ == Mode::Anywhere; }
  bool isHomeMode() const { return mode_ == Mode::Home; }

  const String &relayHost() const { return relayHost_; }
  const String &relayToken() const { return relayToken_; }
  bool needsRelayReset() const { return needsRelayReset_; }

  const String &wakeMac() const { return wakeMac_; }
  const String &wakeLabel() const { return wakeLabel_; }

  void saveWifi(const String &ssid, const String &password);
  void saveMode(Mode mode);
  void saveRelay(const String &host, const String &token);
  void saveWake(const String &mac, const String &label);
  void markRelayReset();
  void markSetupComplete();
  void resetSetup();

 private:
  Storage &storage_;
  String wifiSsid_;
  String wifiPassword_;
  Mode mode_ = Mode::Unset;
  bool setupComplete_ = false;
  String relayHost_;
  String relayToken_;
  bool needsRelayReset_ = false;
  String wakeMac_;
  String wakeLabel_;
};
