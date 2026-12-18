#pragma once
#include <Arduino.h>
#if defined(ESP8266)
#include <WiFiClientSecureBearSSL.h>
#endif

namespace TlsBundle {

#if defined(ESP8266)
// Parsed lazily into a shared BearSSL::X509List only when TLS is actually used.
BearSSL::X509List *trustAnchors();
#elif defined(ESP32)
// PEM bundle of Cloudflare root CAs (GTS Root R4, DigiCert Global Root G2, ISRG Root X1).
const char *rootCasPem();
#endif

void releaseTrustAnchors();

}  // namespace TlsBundle
