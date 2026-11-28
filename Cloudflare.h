#pragma once
#include <Arduino.h>
#include <NetworkClientSecure.h>
#include <LittleFS.h>
#include <cJSON.h>
#include <functional>
#include <memory>

extern const uint8_t CA_BUNDLE_START[] asm("_binary_x509_crt_bundle_start");
extern const uint8_t CA_BUNDLE_END[] asm("_binary_x509_crt_bundle_end");

// The few Cloudflare API calls that deploy the relay. One request per connection, over
// HTTP/1.0 so replies are never chunked. Replies are parsed with cJSON from the IDF.
class Cloudflare {
 public:
  using Json = std::unique_ptr<cJSON, void (*)(cJSON *)>;

  struct Reply {
    int status = 0;
    Json json{nullptr, cJSON_Delete};

    bool ok() const { return status >= 200 && status < 300 && cJSON_IsTrue(cJSON_GetObjectItem(json.get(), "success")); }
    cJSON *result() const { return cJSON_GetObjectItem(json.get(), "result"); }

    // Cloudflare's first error code, or 0.
    int errorCode() const {
      return (int)cJSON_GetNumberValue(cJSON_GetObjectItem(cJSON_GetArrayItem(cJSON_GetObjectItem(json.get(), "errors"), 0), "code"));
    }

    String error() const {
      const char *m = cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetArrayItem(cJSON_GetObjectItem(json.get(), "errors"), 0), "message"));
      return m ? String(m) : status ? "Cloudflare answered " + String(status) : String("Could not reach Cloudflare");
    }
  };

  explicit Cloudflare(const String &token) : token_(token) {}

  Reply get(const String &path) { return request("GET", path, "", 0, nullptr); }

  Reply send(const char *method, const String &path, const String &json) {
    return request(method, path, "application/json", json.length(), [&](Print &out) { out.print(json); });
  }

  // A Worker script upload: metadata and one module, as multipart/form-data.
  Reply uploadScript(const String &path, const String &metadata, const char *file, const char *module) {
    File js = LittleFS.open(file);
    if (!js) return Reply();
    String head = "--" + String(BOUNDARY) + "\r\nContent-Disposition: form-data; name=\"metadata\"\r\nContent-Type: application/json\r\n\r\n" +
                  metadata + "\r\n--" + BOUNDARY + "\r\nContent-Disposition: form-data; name=\"" + module + "\"; filename=\"" + module +
                  "\"\r\nContent-Type: application/javascript+module\r\n\r\n";
    String tail = "\r\n--" + String(BOUNDARY) + "--\r\n";
    size_t len = head.length() + js.size() + tail.length();
    return request("PUT", path, "multipart/form-data; boundary=" + String(BOUNDARY), len, [&](Print &out) {
      out.print(head);
      uint8_t buf[1024];
      while (size_t n = js.read(buf, sizeof(buf))) out.write(buf, n);
      out.print(tail);
    });
  }

 private:
  static constexpr const char *HOST = "api.cloudflare.com";
  static constexpr const char *BOUNDARY = "tiny-kvm-7d3f9a";
  static constexpr size_t MAX_REPLY = 24 * 1024;
  String token_;

  Reply request(const char *method, const String &path, const String &type, size_t len, std::function<void(Print &)> body) {
    Reply reply;
    NetworkClientSecure tls;
    tls.setCACertBundle(CA_BUNDLE_START, CA_BUNDLE_END - CA_BUNDLE_START);
    tls.setTimeout(20000);       // milliseconds: connect and each read
    tls.setHandshakeTimeout(30);  // seconds
    if (!tls.connect(HOST, 443)) return reply;
    tls.printf("%s /client/v4%s HTTP/1.0\r\nHost: %s\r\nAuthorization: Bearer %s\r\nUser-Agent: tiny-kvm\r\n", method, path.c_str(), HOST, token_.c_str());
    if (body) tls.printf("Content-Type: %s\r\nContent-Length: %u\r\n", type.c_str(), (unsigned)len);
    tls.print("\r\n");
    if (body) body(tls);
    reply.status = readStatus(tls);
    String text = readBody(tls);
    tls.stop();
    reply.json.reset(cJSON_Parse(text.c_str()));
    return reply;
  }

  static int readStatus(NetworkClientSecure &tls) {
    String line = tls.readStringUntil('\n');  // HTTP/1.1 200 OK
    int status = line.substring(line.indexOf(' ') + 1).toInt();
    while (tls.connected() || tls.available()) {
      if (tls.readStringUntil('\n').length() <= 1) break;  // the blank line after the headers
    }
    return status;
  }

  static String readBody(NetworkClientSecure &tls) {
    String text;
    uint8_t buf[512];
    unsigned long last = millis();
    while ((tls.connected() || tls.available()) && millis() - last < 20000 && text.length() < MAX_REPLY) {
      int n = tls.read(buf, sizeof(buf));
      if (n > 0) {
        text.concat((const char *)buf, n);
        last = millis();
      } else {
        delay(5);
      }
    }
    return text;
  }
};
