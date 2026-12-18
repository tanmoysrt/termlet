#pragma once
#include <Arduino.h>
#include <functional>
#include "../core/Json.h"
#include "../core/Platform.h"

// Minimal HTTPS/1.0 client for the Cloudflare Workers REST API.
// Parses the JSON envelope directly from the TLS stream using Json::StreamParser so
// even large responses (like /workers/scripts) stay well within ESP8266 heap limits.
class CloudflareClient {
 public:
  using ResultParser = std::function<bool(Json::StreamParser &)>;

  struct Reply {
    int status = 0;
    bool success = false;
    int errorCode = 0;
    String errorMessage;

    bool isOk() const { return status >= 200 && status < 300 && success; }
    String describeError() const;
  };

  explicit CloudflareClient(const String &apiToken);

  Reply get(const String &path, ResultParser onResult = nullptr);
  Reply sendJson(const char *method, const String &path, const String &jsonBody,
                 ResultParser onResult = nullptr);
  Reply uploadWorkerScript(const String &path, const String &metadataJson,
                           const char *littleFsPath, const char *moduleName);

 private:
  static constexpr const char *API_HOST = "api.cloudflare.com";
  static constexpr uint16_t API_PORT = 443;
  static constexpr const char *MULTIPART_BOUNDARY = "termlet-7d3f9a";
  static constexpr unsigned long IO_TIMEOUT_MS = 20000;

  Reply executeRequest(const char *method, const String &path, const String &contentType,
                       size_t contentLength, std::function<void(Print &)> writeBody,
                       ResultParser onResult);

  static int readStatusAndSkipHeaders(Platform::TlsClient &tls);
  static void parseEnvelope(Platform::TlsClient &tls, Reply &reply, ResultParser onResult);

  String apiToken_;
};
