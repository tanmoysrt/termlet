#pragma once
#include <Arduino.h>
#include "TlsBundle.h"

#if defined(ESP8266)
#include <ESP8266WebServer.h>
#include <ESP8266WiFi.h>
#include <ESP8266mDNS.h>
#include <WiFiClientSecureBearSSL.h>
#include <bearssl/bearssl_hash.h>
#elif defined(ESP32)
#include <ESPmDNS.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_random.h>
#include <mbedtls/md.h>
#else
#error "Unsupported board: termlet targets ESP8266 and ESP32."
#endif

// Isolates ESP8266 and ESP32 SDK differences behind small inline helpers.
namespace Platform {

#if defined(ESP8266)
using HttpServer = ESP8266WebServer;
using TlsClient = BearSSL::WiFiClientSecure;
#else
using HttpServer = WebServer;
using TlsClient = WiFiClientSecure;
#endif

inline uint32_t randomWord() {
#if defined(ESP8266)
  return ESP.random();
#else
  return esp_random();
#endif
}

inline void fillRandom(uint8_t *destination, size_t length) {
#if defined(ESP8266)
  ESP.random(destination, length);
#else
  esp_fill_random(destination, length);
#endif
}

inline uint32_t maxFreeBlock() {
#if defined(ESP8266)
  return ESP.getMaxFreeBlockSize();
#else
  return ESP.getMaxAllocHeap();
#endif
}

inline int heapFragmentation() {
#if defined(ESP8266)
  return ESP.getHeapFragmentation();
#else
  const uint32_t freeHeap = ESP.getFreeHeap();
  if (freeHeap == 0) {
    return 0;
  }
  const uint32_t maxBlock = ESP.getMaxAllocHeap();
  if (maxBlock >= freeHeap) {
    return 0;
  }
  return static_cast<int>(100u - (maxBlock * 100u) / freeHeap);
#endif
}

inline void configureTls(TlsClient &tls, int txBufferSize) {
#if defined(ESP8266)
  tls.setTrustAnchors(TlsBundle::trustAnchors());
  tls.setBufferSizes(16384, txBufferSize);
#else
  (void)txBufferSize;
  tls.setCACert(TlsBundle::rootCasPem());
#endif
}

inline String describeTlsError(TlsClient &tls) {
  char message[96] = {};
#if defined(ESP8266)
  const int code = tls.getLastSSLError(message, sizeof(message));
#else
  const int code = tls.lastError(message, sizeof(message));
#endif
  if (code != 0 && message[0] != '\0') {
    return String("TLS error: ") + message;
  }
  return "Could not connect to Cloudflare (heap " + String(ESP.getFreeHeap()) + " B)";
}

inline void collectHttpHeaders(HttpServer &server) {
#if defined(ESP8266)
  server.collectHeaders("Cookie", "Origin");
#else
  static const char *HEADERS[] = {"Cookie", "Origin"};
  server.collectHeaders(HEADERS, 2);
#endif
}

inline void hmacSha256(const uint8_t ipad[64], const uint8_t opad[64], const uint8_t *message,
                       size_t length, uint8_t output[32]) {
  uint8_t innerDigest[32];
#if defined(ESP8266)
  br_sha256_context context;
  br_sha256_init(&context);
  br_sha256_update(&context, ipad, 64);
  br_sha256_update(&context, message, length);
  br_sha256_out(&context, innerDigest);

  br_sha256_init(&context);
  br_sha256_update(&context, opad, 64);
  br_sha256_update(&context, innerDigest, sizeof(innerDigest));
  br_sha256_out(&context, output);
#else
  const mbedtls_md_info_t *sha256 = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  mbedtls_md_context_t context;
  mbedtls_md_init(&context);
  mbedtls_md_setup(&context, sha256, 0);

  mbedtls_md_starts(&context);
  mbedtls_md_update(&context, ipad, 64);
  mbedtls_md_update(&context, message, length);
  mbedtls_md_finish(&context, innerDigest);

  mbedtls_md_starts(&context);
  mbedtls_md_update(&context, opad, 64);
  mbedtls_md_update(&context, innerDigest, sizeof(innerDigest));
  mbedtls_md_finish(&context, output);

  mbedtls_md_free(&context);
#endif
}

}  // namespace Platform
