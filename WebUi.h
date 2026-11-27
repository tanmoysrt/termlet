#pragma once
#include <WebServer.h>
#include <LittleFS.h>
#include <vector>
#include "Auth.h"
#include "WifiLink.h"

// HTTP side: the setup, sign-in and console pages, plus a small JSON API for the password,
// the session, and scanning and joining networks.
class WebUi {
 public:
  WebUi(WebServer &server, WifiLink &net, Auth &auth) : server_(server), net_(net), auth_(auth) {}

  void begin() {
    LittleFS.begin();
    static const char *HEADERS[] = {"Cookie"};
    server_.collectHeaders(HEADERS, 1);
    server_.enableETag(true);
    server_.on("/", [this] { sendPage(); });
    server_.on("/api/auth", HTTP_GET, [this] { sendAuth(); });
    server_.on("/api/password", HTTP_POST, [this] { createPassword(); });
    server_.on("/api/login", HTTP_POST, [this] { login(); });
    server_.on("/api/logout", HTTP_POST, [this] { logout(); });
    server_.on("/api/scan", HTTP_GET, [this] { if (allowed()) sendScan(); });
    server_.on("/api/join", HTTP_GET, [this] { if (allowed()) sendJoin(); });
    server_.on("/api/join", HTTP_POST, [this] { if (allowed()) startJoin(); });
    server_.on("/api/log", HTTP_GET, [this] { sendLog(); });
    server_.serveStatic("/", LittleFS, "/", "no-cache");
    server_.onNotFound([this] { notFound(); });
    server_.begin();
  }

  void loop() { server_.handleClient(); }

  // Reply to a WebSocket control message. "p<n>" is a latency ping; "" is a new client.
  String control(const String &msg) {
    if (!msg.isEmpty() && msg[0] != 'p') return "";
    String n = msg.isEmpty() ? "0" : msg.substring(1);
    return "{\"n\":" + String(n.toInt()) + ",\"ssid\":" + jsonStr(WiFi.SSID()) + ",\"ip\":" + jsonStr(ip()) +
           ",\"host\":" + jsonStr(String(net_.host()) + ".local") + ",\"rssi\":" + String(WiFi.RSSI()) +
           ",\"up\":" + String(millis() / 1000) + "}";
  }

 private:
  WebServer &server_;
  WifiLink &net_;
  Auth &auth_;
  std::vector<String> log_;

  void sendPage() {
    if (foreignHost()) return notFound();
    File page = LittleFS.open(pageFor());
    if (!page) return (void)server_.send(503, "text/plain", "Web files missing: run ./upload-fs.sh");
    note(200);
    server_.sendHeader("Cache-Control", "no-cache");
    server_.streamFile(page, "text/html");
    page.close();
  }

  const char *pageFor() {
    if (net_.inSetup() || !auth_.hasPassword()) return "/setup.html";
    return signedIn() ? "/index.html" : "/login.html";
  }

  bool signedIn() { return auth_.signedIn(server_.header("Cookie")); }

  bool allowed() {
    if (signedIn()) return true;
    sendJson(401, "{\"error\":\"Sign in first\"}");
    return false;
  }

  void sendAuth() {
    String out = "{\"password\":" + String(auth_.hasPassword() ? "true" : "false") + ",\"session\":" +
                 (signedIn() ? "true" : "false") + ",\"setup\":" + (net_.inSetup() ? "true" : "false") + "}";
    sendJson(200, out);
  }

  // Only once: after that the password is changed by a hardware reset.
  void createPassword() {
    if (auth_.hasPassword()) return sendJson(403, "{\"error\":\"A password is already set\"}");
    String pass = server_.arg("pass");
    if (pass.length() < 8 || pass.length() > 64) return sendJson(400, "{\"error\":\"Use at least 8 characters\"}");
    server_.sendHeader("Set-Cookie", Auth::cookieFor(auth_.setPassword(pass)));
    sendJson(200, "{}");
  }

  void login() {
    String token;
    switch (auth_.login(server_.arg("pass"), token)) {
      case Auth::Login::Ok:
        server_.sendHeader("Set-Cookie", Auth::cookieFor(token));
        return sendJson(200, "{}");
      case Auth::Login::Wrong:
        return sendJson(401, "{\"error\":\"Wrong password\"}");
      case Auth::Login::Locked:
        return sendJson(429, "{\"error\":\"Too many tries\",\"wait\":" + String(auth_.lockedFor()) + "}");
    }
  }

  void logout() {
    auth_.logout(server_.header("Cookie"));
    server_.sendHeader("Set-Cookie", Auth::clearCookie());
    sendJson(200, "{}");
  }

  void sendScan() {
    if (server_.hasArg("fresh")) net_.startScan();
    String out = "{\"scanning\":" + String(net_.scanning() ? "true" : "false") + ",\"networks\":[";
    bool first = true;
    for (const auto &found : net_.found()) {
      if (!first) out += ",";
      first = false;
      out += "{\"ssid\":" + jsonStr(found.ssid) + ",\"rssi\":" + String(found.rssi) +
             ",\"lock\":" + (found.lock ? "true" : "false") + "}";
    }
    sendJson(200, out + "]}");
  }

  void startJoin() {
    String ssid = server_.arg("ssid"), pass = server_.arg("pass");
    if (ssid.isEmpty() || ssid.length() > 32) return sendJson(400, "{\"error\":\"Bad network name\"}");
    if (!pass.isEmpty() && (pass.length() < 8 || pass.length() > 63)) return sendJson(400, "{\"error\":\"Password must be 8 to 63 characters\"}");
    net_.join(ssid, pass);
    sendJson(202, "{}");
  }

  void sendJoin() {
    static const char *STATES[] = {"idle", "joining", "joined", "failed"};
    String out = "{\"state\":\"" + String(STATES[(int)net_.joinState()]) + "\",\"ssid\":" + jsonStr(net_.joinSsid()) +
                 ",\"reason\":" + jsonStr(net_.failReason()) + ",\"ip\":" + jsonStr(ip()) +
                 ",\"host\":" + jsonStr(String(net_.host()) + ".local") + "}";
    sendJson(200, out);
  }

  // On the hotspot every unknown URL goes to our page, so phones show it as a captive portal.
  void notFound() {
    if (!net_.hotspotUp()) return (void)server_.send(404, "text/plain", "Not found");
    note(302);
    server_.sendHeader("Location", "http://192.168.4.1/");
    server_.send(302, "text/html", "<a href=\"http://192.168.4.1/\">Set up tiny-kvm</a>");
  }

  // On the hotspot, a request for any other site is a phone or browser looking for the
  // internet. Send it to our page, like any captive portal.
  bool foreignHost() {
    if (!net_.hotspotUp()) return false;
    String host = server_.hostHeader();
    return host != "192.168.4.1" && host != String(net_.host()) + ".local";
  }

  // The last requests on the hotspot, to see what a phone's connectivity check asks for.
  void note(int code) {
    if (!net_.hotspotUp()) return;
    if (log_.size() >= 40) log_.erase(log_.begin());
    log_.push_back(String(millis() / 1000) + "s " + server_.client().remoteIP().toString() + " " +
                   server_.hostHeader() + server_.uri() + " " + String(code));
  }

  void sendLog() {
    String out;
    for (const auto &line : log_) out += line + "\n";
    server_.send(200, "text/plain", out.isEmpty() ? "No requests yet\n" : out);
  }

  void sendJson(int code, const String &body) {
    server_.sendHeader("Cache-Control", "no-store");
    server_.send(code, "application/json", body);
  }

  static String ip() { return WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : ""; }

  static String jsonStr(const String &s) {
    String out = "\"";
    for (char c : s) {
      if (c == '"' || c == '\\') out += '\\';
      if ((uint8_t)c < 0x20) {
        char esc[7];
        snprintf(esc, sizeof(esc), "\\u%04x", c);
        out += esc;
        continue;
      }
      out += c;
    }
    return out + "\"";
  }
};
