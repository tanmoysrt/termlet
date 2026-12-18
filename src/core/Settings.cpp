#include "Settings.h"
#include "Config.h"

void Settings::begin() {
  preferences_.begin(Config::NVS_NAMESPACE, true);
  wifiSsid_ = preferences_.getString("ssid", "");
  wifiPassword_ = preferences_.getString("pass", "");
  mode_ = static_cast<Mode>(preferences_.getUChar("mode", 0));
  setupComplete_ = preferences_.getBool("done", false);
  relayHost_ = preferences_.getString("relay_host", "");
  relayToken_ = preferences_.getString("relay_token", "");
  needsRelayReset_ = preferences_.getBool("relay_new", false);
  wakeMac_ = preferences_.getString("wol_mac", "");
  wakeLabel_ = preferences_.getString("wol_label", "");
  preferences_.end();
}

void Settings::saveWifi(const String &ssid, const String &password) {
  updateNvs([&] {
    wifiSsid_ = ssid;
    wifiPassword_ = password;
    preferences_.putString("ssid", wifiSsid_);
    preferences_.putString("pass", wifiPassword_);
  });
}

void Settings::saveMode(Mode mode) {
  updateNvs([&] {
    mode_ = mode;
    preferences_.putUChar("mode", static_cast<uint8_t>(mode_));
  });
}

void Settings::saveRelay(const String &host, const String &token) {
  updateNvs([&] {
    relayHost_ = host;
    relayToken_ = token;
    needsRelayReset_ = true;
    preferences_.putString("relay_host", relayHost_);
    preferences_.putString("relay_token", relayToken_);
    preferences_.putBool("relay_new", true);
  });
}

void Settings::saveWake(const String &mac, const String &label) {
  updateNvs([&] {
    wakeMac_ = mac;
    wakeLabel_ = label;
    preferences_.putString("wol_mac", wakeMac_);
    preferences_.putString("wol_label", wakeLabel_);
  });
}

void Settings::markRelayReset() {
  updateNvs([&] {
    needsRelayReset_ = false;
    preferences_.putBool("relay_new", false);
  });
}

void Settings::markSetupComplete() {
  updateNvs([&] {
    setupComplete_ = true;
    preferences_.putBool("done", true);
  });
}

void Settings::resetSetup() {
  static constexpr const char *RESET_KEYS[] = {
      "mode", "done", "relay_host", "relay_token", "relay_new", "salt", "hash",
  };

  updateNvs([&] {
    for (const char *key : RESET_KEYS) {
      preferences_.remove(key);
    }
  });
}

template <typename Fn>
void Settings::updateNvs(Fn change) {
  preferences_.begin(Config::NVS_NAMESPACE, false);
  change();
  preferences_.end();
}
