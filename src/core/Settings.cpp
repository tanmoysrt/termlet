#include "Settings.h"
#include <string.h>

Settings::Settings(Storage &storage) : storage_(storage) {}

void Settings::begin() {
  storage_.begin();
  const Storage::Record &record = storage_.data();

  wifiSsid_ = record.wifiSsid;
  wifiPassword_ = record.wifiPassword;
  mode_ = static_cast<Mode>(record.mode <= static_cast<uint8_t>(Mode::Anywhere) ? record.mode : 0);
  setupComplete_ = record.setupComplete != 0;
  relayHost_ = record.relayHost;
  relayToken_ = record.relayToken;
  needsRelayReset_ = record.needsRelayReset != 0;
  wakeMac_ = record.wakeMac;
  wakeLabel_ = record.wakeLabel;
}

void Settings::saveWifi(const String &ssid, const String &password) {
  wifiSsid_ = ssid;
  wifiPassword_ = password;
  Storage::copyText(storage_.data().wifiSsid, sizeof(storage_.data().wifiSsid), wifiSsid_);
  Storage::copyText(storage_.data().wifiPassword, sizeof(storage_.data().wifiPassword), wifiPassword_);
  storage_.save();
}

void Settings::saveMode(Mode mode) {
  mode_ = mode;
  storage_.data().mode = static_cast<uint8_t>(mode_);
  storage_.save();
}

void Settings::saveRelay(const String &host, const String &token) {
  relayHost_ = host;
  relayToken_ = token;
  needsRelayReset_ = true;

  Storage::copyText(storage_.data().relayHost, sizeof(storage_.data().relayHost), relayHost_);
  Storage::copyText(storage_.data().relayToken, sizeof(storage_.data().relayToken), relayToken_);
  storage_.data().needsRelayReset = 1;
  storage_.save();
}

void Settings::saveWake(const String &mac, const String &label) {
  wakeMac_ = mac;
  wakeLabel_ = label;
  Storage::copyText(storage_.data().wakeMac, sizeof(storage_.data().wakeMac), wakeMac_);
  Storage::copyText(storage_.data().wakeLabel, sizeof(storage_.data().wakeLabel), wakeLabel_);
  storage_.save();
}

void Settings::markRelayReset() {
  needsRelayReset_ = false;
  storage_.data().needsRelayReset = 0;
  storage_.save();
}

void Settings::markSetupComplete() {
  setupComplete_ = true;
  storage_.data().setupComplete = 1;
  storage_.save();
}

void Settings::resetSetup() {
  mode_ = Mode::Unset;
  setupComplete_ = false;
  relayHost_ = "";
  relayToken_ = "";
  needsRelayReset_ = false;

  Storage::Record &record = storage_.data();
  record.mode = 0;
  record.setupComplete = 0;
  record.needsRelayReset = 0;
  record.hasPassword = 0;
  record.relayHost[0] = '\0';
  record.relayToken[0] = '\0';
  memset(record.authSalt, 0, sizeof(record.authSalt));
  memset(record.authHash, 0, sizeof(record.authHash));
  storage_.save();
}
