#include "CloudflareClient.h"
#include <LittleFS.h>
#include "../core/TlsBundle.h"

bool CloudflareClient::Reply::isOk() const {
  return status >= 200 && status < 300 &&
         cJSON_IsTrue(cJSON_GetObjectItem(json.get(), "success"));
}

cJSON *CloudflareClient::Reply::result() const {
  return cJSON_GetObjectItem(json.get(), "result");
}

int CloudflareClient::Reply::errorCode() const {
  cJSON *firstError = cJSON_GetArrayItem(cJSON_GetObjectItem(json.get(), "errors"), 0);
  cJSON *codeItem = cJSON_GetObjectItem(firstError, "code");
  return cJSON_IsNumber(codeItem) ? static_cast<int>(codeItem->valuedouble) : 0;
}

String CloudflareClient::Reply::errorMessage() const {
  cJSON *firstError = cJSON_GetArrayItem(cJSON_GetObjectItem(json.get(), "errors"), 0);
  const char *message = cJSON_GetStringValue(cJSON_GetObjectItem(firstError, "message"));
  if (message) {
    return String(message);
  }
  if (status != 0) {
    return "Cloudflare answered " + String(status);
  }
  return "Could not reach Cloudflare";
}

CloudflareClient::CloudflareClient(const String &apiToken) : apiToken_(apiToken) {}

CloudflareClient::Reply CloudflareClient::get(const String &path) {
  return executeRequest("GET", path, "", 0, nullptr);
}

CloudflareClient::Reply CloudflareClient::sendJson(const char *method, const String &path,
                                                   const String &jsonBody) {
  return executeRequest(method, path, "application/json", jsonBody.length(),
                        [&](Print &output) { output.print(jsonBody); });
}

CloudflareClient::Reply CloudflareClient::uploadWorkerScript(const String &path,
                                                             const String &metadataJson,
                                                             const char *littleFsPath,
                                                             const char *moduleName) {
  File scriptFile = LittleFS.open(littleFsPath);
  if (!scriptFile) {
    return Reply();
  }

  const String header =
      "--" + String(MULTIPART_BOUNDARY) +
      "\r\nContent-Disposition: form-data; name=\"metadata\""
      "\r\nContent-Type: application/json\r\n\r\n" +
      metadataJson + "\r\n--" + MULTIPART_BOUNDARY +
      "\r\nContent-Disposition: form-data; name=\"" + moduleName + "\"; filename=\"" + moduleName +
      "\"\r\nContent-Type: application/javascript+module\r\n\r\n";
  const String footer = "\r\n--" + String(MULTIPART_BOUNDARY) + "--\r\n";
  const size_t totalLength = header.length() + scriptFile.size() + footer.length();

  Reply reply = executeRequest(
      "PUT", path, "multipart/form-data; boundary=" + String(MULTIPART_BOUNDARY), totalLength,
      [&](Print &output) {
        output.print(header);
        uint8_t chunk[1024];
        while (size_t bytesRead = scriptFile.read(chunk, sizeof(chunk))) {
          output.write(chunk, bytesRead);
        }
        output.print(footer);
      });

  scriptFile.close();
  return reply;
}

CloudflareClient::Reply CloudflareClient::executeRequest(const char *method, const String &path,
                                                         const String &contentType,
                                                         size_t contentLength,
                                                         std::function<void(Print &)> writeBody) {
  Reply reply;
  NetworkClientSecure tls;
  tls.setCACertBundle(CA_BUNDLE_START, caBundleLength());
  tls.setTimeout(IO_TIMEOUT_MS);
  tls.setHandshakeTimeout(HANDSHAKE_TIMEOUT_SECONDS);

  if (!tls.connect(API_HOST, API_PORT)) {
    return reply;
  }

  tls.printf("%s /client/v4%s HTTP/1.0\r\n"
             "Host: %s\r\n"
             "Authorization: Bearer %s\r\n"
             "User-Agent: termlet\r\n",
             method, path.c_str(), API_HOST, apiToken_.c_str());

  if (writeBody) {
    tls.printf("Content-Type: %s\r\nContent-Length: %u\r\n",
               contentType.c_str(), static_cast<unsigned>(contentLength));
  }
  tls.print("\r\n");

  if (writeBody) {
    writeBody(tls);
  }

  reply.status = readStatusAndSkipHeaders(tls);
  const String responseBody = readResponseBody(tls);
  tls.stop();

  reply.json.reset(cJSON_Parse(responseBody.c_str()));
  return reply;
}

int CloudflareClient::readStatusAndSkipHeaders(NetworkClientSecure &tls) {
  const String statusLine = tls.readStringUntil('\n');
  const int spaceIndex = statusLine.indexOf(' ');
  const int statusCode = spaceIndex >= 0 ? statusLine.substring(spaceIndex + 1).toInt() : 0;

  while (tls.connected() || tls.available()) {
    if (tls.readStringUntil('\n').length() <= 1) {
      break;
    }
  }
  return statusCode;
}

String CloudflareClient::readResponseBody(NetworkClientSecure &tls) {
  String body;
  uint8_t buffer[512];
  unsigned long lastActivityMs = millis();

  while ((tls.connected() || tls.available()) &&
         (millis() - lastActivityMs) < IO_TIMEOUT_MS &&
         body.length() < MAX_REPLY_BYTES) {
    const int bytesRead = tls.read(buffer, sizeof(buffer));
    if (bytesRead > 0) {
      body.concat(reinterpret_cast<const char *>(buffer), bytesRead);
      lastActivityMs = millis();
    } else {
      delay(5);
    }
  }

  return body;
}
