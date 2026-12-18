#pragma once
#include <cstddef>
#include <cstdint>

// Mozilla root CA bundle embedded by the ESP32 Arduino core.
extern const uint8_t CA_BUNDLE_START[] asm("_binary_x509_crt_bundle_start");
extern const uint8_t CA_BUNDLE_END[] asm("_binary_x509_crt_bundle_end");

inline size_t caBundleLength() {
  return static_cast<size_t>(CA_BUNDLE_END - CA_BUNDLE_START);
}
