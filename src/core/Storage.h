#pragma once
#include <Arduino.h>
#include <stdint.h>

// Fixed-layout EEPROM store for board settings and password credentials.
// Lives in the dedicated ESP8266 EEPROM flash sector (0x3FB000) so it survives LittleFS reflashes.
class Storage {
 public:
  struct Record {
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;

    char wifiSsid[33];
    char wifiPassword[65];
    uint8_t mode;
    uint8_t setupComplete;
    uint8_t needsRelayReset;
    uint8_t hasPassword;

    char relayHost[96];
    char relayToken[65];
    char wakeMac[18];
    char wakeLabel[33];

    uint8_t authSalt[16];
    uint8_t authHash[32];

    uint32_t crc32;
  };

  void begin();
  Record &data() { return record_; }
  const Record &data() const { return record_; }
  void save();

  static void copyText(char *destination, size_t capacity, const String &value);

 private:
  static constexpr uint32_t RECORD_MAGIC = 0x54524D31;  // "TRM1"
  static constexpr uint16_t RECORD_VERSION = 1;
  static constexpr size_t EEPROM_BYTES = 512;

  static uint32_t computeCrc32(const uint8_t *bytes, size_t length);

  Record record_ = {};
  bool initialized_ = false;
};
