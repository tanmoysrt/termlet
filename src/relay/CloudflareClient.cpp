#include "CloudflareClient.h"
#include <LittleFS.h>

String CloudflareClient::Reply::describeError() const {
  if (!errorMessage.isEmpty()) {
    return errorMessage;
  }
  if (status != 0) {
    return "Cloudflare answered " + String(status);
  }
  return "Could not reach Cloudflare";
}

CloudflareClient::CloudflareClient(const String &apiToken) : apiToken_(apiToken) {}

CloudflareClient::Reply CloudflareClient::get(const String &path, ResultParser onResult) {
  return executeRequest("GET", path, "", 0, nullptr, onResult);
}

CloudflareClient::Reply CloudflareClient::sendJson(const char *method, const String &path,
                                                   const String &jsonBody,
                                                   ResultParser onResult) {
  return executeRequest(
      method, path, "application/json", jsonBody.length(),
      [&](Print &output) { output.print(jsonBody); }, onResult);
}

CloudflareClient::Reply CloudflareClient::uploadWorkerScript(const String &path,
                                                             const String &metadataJson,
                                                             const char *littleFsPath,
                                                             const char *moduleName) {
  File scriptFile = LittleFS.open(littleFsPath, "r");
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
        uint8_t chunk[512];
        while (size_t bytesRead = scriptFile.read(chunk, sizeof(chunk))) {
          output.write(chunk, bytesRead);
          yield();
        }
        output.print(footer);
      },
      nullptr);

  scriptFile.close();
  return reply;
}

CloudflareClient::Reply CloudflareClient::executeRequest(const char *method, const String &path,
                                                         const String &contentType,
                                                         size_t contentLength,
                                                         std::function<void(Print &)> writeBody,
                                                         ResultParser onResult) {
  Reply reply;
  Platform::TlsClient tls;
  Platform::configureTls(tls, Platform::maxFreeBlock() >= 10000 ? 1024 : 512);
  tls.setTimeout(IO_TIMEOUT_MS);

  if (!tls.connect(API_HOST, API_PORT)) {
    reply.errorMessage = Platform::describeTlsError(tls);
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
  if (reply.status > 0) {
    parseEnvelope(tls, reply, onResult);
  }
  tls.stop();
  return reply;
}

int CloudflareClient::readStatusAndSkipHeaders(Platform::TlsClient &tls) {
  auto readBoundedLine = [&](String &out) -> bool {
    out = "";
    const unsigned long startMs = millis();
    while (millis() - startMs < IO_TIMEOUT_MS) {
      if (tls.available() > 0) {
        const int ch = tls.read();
        if (ch < 0) {
          continue;
        }
        if (ch == '\n') {
          if (out.endsWith("\r")) {
            out.remove(out.length() - 1);
          }
          return true;
        }
        if (out.length() < 512) {
          out += static_cast<char>(ch);
        }
        continue;
      }
      if (!tls.connected()) {
        return false;
      }
      yield();
    }
    return false;
  };

  String statusLine;
  if (!readBoundedLine(statusLine)) {
    return 0;
  }
  const int spaceIndex = statusLine.indexOf(' ');
  const int statusCode = spaceIndex >= 0 ? statusLine.substring(spaceIndex + 1).toInt() : 0;

  String line;
  for (int count = 0; count < 64; count++) {
    if (!readBoundedLine(line) || line.isEmpty()) {
      break;
    }
  }
  return statusCode;
}

void CloudflareClient::parseEnvelope(Platform::TlsClient &tls, Reply &reply,
                                     ResultParser onResult) {
  Json::StreamParser parser(tls, IO_TIMEOUT_MS, 65536);
  parser.forEachObjectField([&](const String &key) -> bool {
    if (key == "success") {
      return parser.readBool(reply.success);
    }
    if (key == "errors") {
      bool capturedFirst = false;
      return parser.forEachArrayElement([&]() -> bool {
        if (capturedFirst) {
          return false;
        }
        capturedFirst = true;
        return parser.forEachObjectField([&](const String &errKey) -> bool {
          if (errKey == "code") {
            long code = 0;
            if (parser.readNumber(code)) {
              reply.errorCode = static_cast<int>(code);
              return true;
            }
            return false;
          }
          if (errKey == "message") {
            return parser.readString(reply.errorMessage, 200);
          }
          return false;
        });
      });
    }
    if (key == "result" && onResult) {
      return onResult(parser);
    }
    return false;
  });
}
