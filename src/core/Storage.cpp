#include "Storage.h"
#include <string.h>
#if defined(ESP8266)
#include <EEPROM.h>
#elif defined(ESP32)
#include <Preferences.h>
#endif

static_assert(sizeof(Storage::Record) <= 512, "Storage::Record must fit in 512-byte slot");

void Storage::begin() {
  if (initialized_) {
    return;
  }
  initialized_ = true;

  bool loaded = false;
#if defined(ESP8266)
  EEPROM.begin(EEPROM_BYTES);
  EEPROM.get(0, record_);
  loaded = true;
#elif defined(ESP32)
  Preferences preferences;
  if (preferences.begin("termlet", true)) {
    loaded = preferences.getBytes("cfg", &record_, sizeof(record_)) == sizeof(record_);
    preferences.end();
  }
#endif

  const size_t payloadLength = sizeof(Record) - sizeof(record_.crc32);
  const uint32_t expectedCrc =
      computeCrc32(reinterpret_cast<const uint8_t *>(&record_), payloadLength);
  if (!loaded || record_.magic != RECORD_MAGIC || record_.version != RECORD_VERSION ||
      record_.crc32 != expectedCrc) {
    memset(&record_, 0, sizeof(record_));
    record_.magic = RECORD_MAGIC;
    record_.version = RECORD_VERSION;
  }
}

void Storage::save() {
  if (!initialized_) {
    begin();
  }

  record_.magic = RECORD_MAGIC;
  record_.version = RECORD_VERSION;
  const size_t payloadLength = sizeof(Record) - sizeof(record_.crc32);
  record_.crc32 = computeCrc32(reinterpret_cast<const uint8_t *>(&record_), payloadLength);

#if defined(ESP8266)
  EEPROM.put(0, record_);
  EEPROM.commit();
#elif defined(ESP32)
  Preferences preferences;
  if (preferences.begin("termlet", false)) {
    preferences.putBytes("cfg", &record_, sizeof(record_));
    preferences.end();
  }
#endif
}

void Storage::copyText(char *destination, size_t capacity, const String &value) {
  if (capacity == 0) {
    return;
  }
  const size_t copyLength = min(static_cast<size_t>(value.length()), capacity - 1);
  memcpy(destination, value.c_str(), copyLength);
  destination[copyLength] = '\0';
}

uint32_t Storage::computeCrc32(const uint8_t *bytes, size_t length) {
  uint32_t crc = 0xffffffffu;
  for (size_t index = 0; index < length; index++) {
    crc ^= bytes[index];
    for (int bit = 0; bit < 8; bit++) {
      crc = (crc >> 1) ^ (0xedb88320u & static_cast<uint32_t>(-(static_cast<int32_t>(crc & 1u))));
    }
  }
  return ~crc;
}
