#pragma once
#include <Arduino.h>
#include <Preferences.h>

// Persistent board configuration stored in the "termlet" NVS namespace.
// Mutate only from the main loop task; read-only getters are safe once begin() returns.
class Settings {
 public:
  enum class Mode : uint8_t { Unset, Home, Anywhere };

  void begin();

  const String &wifiSsid() const { return wifiSsid_; }
  const String &wifiPassword() const { return wifiPassword_; }
  Mode mode() const { return mode_; }
  bool isSetupComplete() const { return setupComplete_; }
  bool isAnywhereMode() const { return mode_ == Mode::Anywhere; }
  bool isHomeMode() const { return mode_ == Mode::Home; }

  const String &relayHost() const { return relayHost_; }
  const String &relayToken() const { return relayToken_; }

  // True right after a fresh relay deploy so the relay clears passkeys from any prior setup.
  bool needsRelayReset() const { return needsRelayReset_; }

  // Empty MAC means Wake-on-LAN is disabled.
  const String &wakeMac() const { return wakeMac_; }
  const String &wakeLabel() const { return wakeLabel_; }

  void saveWifi(const String &ssid, const String &password);
  void saveMode(Mode mode);
  void saveRelay(const String &host, const String &token);
  void saveWake(const String &mac, const String &label);
  void markRelayReset();
  void markSetupComplete();

  // Returns the board to guided setup while keeping saved Wi-Fi credentials intact.
  void resetSetup();

 private:
  template <typename Fn>
  void updateNvs(Fn change);

  Preferences preferences_;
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
