#pragma once
#include <Arduino.h>
#include <NetworkClientSecure.h>
#include <cJSON.h>
#include <functional>
#include <memory>

// Minimal HTTPS/1.0 client for the Cloudflare Workers REST API.
// Uses HTTP/1.0 so replies are never chunked and can be parsed directly by cJSON.
class CloudflareClient {
 public:
  using JsonDocument = std::unique_ptr<cJSON, void (*)(cJSON *)>;

  struct Reply {
    int status = 0;
    JsonDocument json{nullptr, cJSON_Delete};

    bool isOk() const;
    cJSON *result() const;
    int errorCode() const;
    String errorMessage() const;
  };

  explicit CloudflareClient(const String &apiToken);

  Reply get(const String &path);
  Reply sendJson(const char *method, const String &path, const String &jsonBody);

  // Uploads a Worker script from LittleFS alongside its JSON metadata via multipart/form-data.
  Reply uploadWorkerScript(const String &path, const String &metadataJson,
                           const char *littleFsPath, const char *moduleName);

 private:
  static constexpr const char *API_HOST = "api.cloudflare.com";
  static constexpr uint16_t API_PORT = 443;
  static constexpr const char *MULTIPART_BOUNDARY = "termlet-7d3f9a";
  static constexpr size_t MAX_REPLY_BYTES = 24 * 1024;
  static constexpr unsigned long IO_TIMEOUT_MS = 20000;
  static constexpr unsigned long HANDSHAKE_TIMEOUT_SECONDS = 30;

  Reply executeRequest(const char *method, const String &path, const String &contentType,
                       size_t contentLength, std::function<void(Print &)> writeBody);

  static int readStatusAndSkipHeaders(NetworkClientSecure &tls);
  static String readResponseBody(NetworkClientSecure &tls);

  String apiToken_;
};
