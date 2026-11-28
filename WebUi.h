#pragma once
#include <WebServer.h>
#include <LittleFS.h>
#include <functional>
#include <memory>
#include "Auth.h"
#include "Json.h"
#include "Lan.h"
#include "Settings.h"
#include "Target.h"
#include "WifiLink.h"

// HTTP: the pages, the static files and a small JSON API. Who may use the API depends on the
// mode, so the sketch passes `allowed`:
//   setup     the browser that holds setup (SetupApi)
//   home      a password session
//   anywhere  every request: the server listens on loopback only, and the relay signed them in
class WebUi {
 public:
  WebUi(Settings &settings, WifiLink &net, Auth &auth, Target &target, Lan &lan)
      : settings_(settings), net_(net), auth_(auth), target_(target), lan_(lan) {}

  void begin(bool loopbackOnly, std::function<bool()> allowed) {
    allowed_ = allowed;
    server_.reset(loopbackOnly ? new WebServer(IPAddress(127, 0, 0, 1), 80) : new WebServer(80));
    LittleFS.begin();
    version_ = readVersion();
    static const char *HEADERS[] = {"Cookie"};
    server_->collectHeaders(HEADERS, 1);
    // Files change only when the file system is written, so its build id makes a cheap ETag.
    server_->enableETag(true, [this](FS &, const String &path) { return version_ + path; });
    server_->addMiddleware([](WebServer &s, Middleware::Callback next) {
      s.sendHeader("X-Frame-Options", "DENY");
      s.sendHeader("X-Content-Type-Options", "nosniff");
      s.sendHeader("Referrer-Policy", "no-referrer");
      return next();
    });
    server_->on("/", [this] { sendPage(); });
    server_->on("/api/auth", HTTP_GET, [this] { sendAuth(); });
    server_->on("/api/scan", HTTP_GET, [this] { if (allowedOr401()) sendScan(); });
    server_->on("/api/join", HTTP_GET, [this] { if (allowedOr401()) sendJoin(); });
    server_->on("/api/join", HTTP_POST, [this] { if (allowedOr401()) startJoin(); });
    server_->on("/api/devices", HTTP_GET, [this] { if (allowedOr401()) sendDevices(); });
    server_->on("/api/wol", HTTP_POST, [this] { if (allowedOr401()) saveWake(); });
    if (homeMode()) addPasswordRoutes();
  }

  // The first matching route wins and static files match every GET, so they go last: call
  // this after every other route (SetupApi's too) is added.
  void start() {
    server_->serveStatic("/vendor/", LittleFS, "/vendor/", "public, max-age=31536000, immutable");
    server_->serveStatic("/", LittleFS, "/", "no-cache");
    server_->onNotFound([this] { notFound(); });
    server_->begin();
  }

  WebServer &server() { return *server_; }
  void loop() { server_->handleClient(); }

  // Called when every session ends, to close open terminals too.
  void onSignOutAll(std::function<void()> fn) { signOutAll_ = fn; }

  // Reply to a terminal's control message with the status. "p<n>" is a latency ping, "" a new
  // terminal; the target actions are "c" (connect: ask the bridge to answer), "r" restart,
  // "o" power off and "w" wake. The tunnel task calls it too, so it changes no settings.
  String control(const String &msg) {
    String n = "0", act;
    bool ok = true;
    if (msg.startsWith("p")) n = msg.substring(1);
    else if (msg == "c") act = msg, target_.probe();
    else if (msg == "r") act = msg, ok = target_.sysrq("reboot");
    else if (msg == "o") act = msg, ok = target_.sysrq("off");
    else if (msg == "w") act = msg, ok = Lan::wake(settings_.wolMac);
    else if (!msg.isEmpty()) return "";
    bool anywhere = settings_.anywhere();
    return "{\"n\":" + String(n.toInt()) + ",\"mode\":\"" + (anywhere ? "anywhere" : "home") + "\",\"ssid\":" + Json::str(WiFi.SSID()) +
           ",\"ip\":" + Json::str(net_.ip()) + ",\"host\":" + Json::str(anywhere ? settings_.relayHost : String(net_.host()) + ".local") +
           ",\"rssi\":" + String(WiFi.RSSI()) + ",\"up\":" + String(millis() / 1000) + ",\"heap\":" + String(ESP.getFreeHeap()) +
           ",\"minHeap\":" + String(ESP.getMinFreeHeap()) + ",\"target\":" + target_.json() + ",\"wol\":{\"mac\":" + Json::str(settings_.wolMac) +
           ",\"label\":" + Json::str(settings_.wolLabel) + "}" + (act.isEmpty() ? "" : ",\"act\":\"" + act + "\",\"ok\":" + (ok ? "true" : "false")) + "}";
  }

 private:
  Settings &settings_;
  WifiLink &net_;
  Auth &auth_;
  Target &target_;
  Lan &lan_;
  std::unique_ptr<WebServer> server_;
  std::function<bool()> allowed_;
  std::function<void()> signOutAll_;
  String version_;

  bool homeMode() const { return settings_.done && settings_.mode == Settings::Mode::Home; }

  void addPasswordRoutes() {
    server_->on("/api/login", HTTP_POST, [this] { login(); });
    server_->on("/api/logout", HTTP_POST, [this] { logout(); });
    server_->on("/api/logout-all", HTTP_POST, [this] { if (allowedOr401()) logoutAll(); });
    server_->on("/api/password/change", HTTP_POST, [this] { if (allowedOr401()) changePassword(); });
  }

  void sendPage() {
    if (foreignHost()) return notFound();
    String path = pageFor();
    File page = LittleFS.open(LittleFS.exists(path + ".gz") ? path + ".gz" : path);
    if (!page) return (void)server_->send(503, "text/plain", "Web files missing: run ./upload-fs.sh");
    server_->sendHeader("Cache-Control", "no-cache");
    server_->streamFile(page, "text/html");
    page.close();
  }

  String pageFor() {
    if (!settings_.done) return "/setup.html";
    if (settings_.anywhere()) return "/index.html";
    return allowed() ? "/index.html" : "/login.html";
  }

  bool allowed() { return allowed_ && allowed_(); }

  bool allowedOr401() {
    if (allowed()) return true;
    sendJson(401, "{\"error\":\"Sign in first\"}");
    return false;
  }

  void sendAuth() {
    const char *mode = !settings_.done ? "setup" : settings_.anywhere() ? "anywhere" : "home";
    sendJson(200, String("{\"mode\":\"") + mode + "\",\"session\":" + (allowed() ? "true" : "false") + "}");
  }

  void login() {
    switch (auth_.check(server_->arg("pass"))) {
      case Auth::Check::Ok:
        server_->sendHeader("Set-Cookie", Auth::cookieFor(auth_.newSession()));
        return sendJson(200, "{}");
      case Auth::Check::Wrong: return sendJson(401, "{\"error\":\"Wrong password\"}");
      case Auth::Check::Locked: return locked();
    }
  }

  void logout() {
    auth_.logout(server_->header("Cookie"));
    server_->sendHeader("Set-Cookie", Auth::clearCookie());
    sendJson(200, "{}");
  }

  void logoutAll() {
    auth_.logoutAll();
    if (signOutAll_) signOutAll_();
    server_->sendHeader("Set-Cookie", Auth::clearCookie());
    sendJson(200, "{}");
  }

  // Other browsers are signed out; this one gets a new session.
  void changePassword() {
    String pass = server_->arg("pass");
    if (pass.length() < 8 || pass.length() > 64) return sendJson(400, "{\"error\":\"Use at least 8 characters\"}");
    switch (auth_.check(server_->arg("current"))) {
      case Auth::Check::Ok: break;
      case Auth::Check::Wrong: return sendJson(401, "{\"error\":\"Wrong password\"}");
      case Auth::Check::Locked: return locked();
    }
    if (signOutAll_) signOutAll_();
    server_->sendHeader("Set-Cookie", Auth::cookieFor(auth_.setPassword(pass)));
    sendJson(200, "{}");
  }

  void locked() { sendJson(429, "{\"error\":\"Too many tries\",\"wait\":" + String(auth_.lockedFor()) + "}"); }

  void sendScan() {
    if (server_->hasArg("fresh")) net_.startScan();
    String out = "{\"scanning\":" + String(net_.scanning() ? "true" : "false") + ",\"networks\":[";
    bool first = true;
    for (const auto &found : net_.found()) {
      if (!first) out += ",";
      first = false;
      out += "{\"ssid\":" + Json::str(found.ssid) + ",\"rssi\":" + String(found.rssi) + ",\"lock\":" + (found.lock ? "true" : "false") + "}";
    }
    sendJson(200, out + "]}");
  }

  void startJoin() {
    String ssid = server_->arg("ssid"), pass = server_->arg("pass");
    if (ssid.isEmpty() || ssid.length() > 32) return sendJson(400, "{\"error\":\"Bad network name\"}");
    if (!pass.isEmpty() && (pass.length() < 8 || pass.length() > 63)) return sendJson(400, "{\"error\":\"Password must be 8 to 63 characters\"}");
    net_.join(ssid, pass);
    sendJson(202, "{}");
  }

  void sendJoin() {
    static const char *STATES[] = {"idle", "joining", "joined", "failed"};
    sendJson(200, "{\"state\":\"" + String(STATES[(int)net_.joinState()]) + "\",\"ssid\":" + Json::str(net_.joinSsid()) +
                      ",\"reason\":" + Json::str(net_.failReason()) + ",\"ip\":" + Json::str(net_.ip()) +
                      ",\"host\":" + Json::str(String(net_.host()) + ".local") + "}");
  }

  // The devices an ARP sweep found; ?fresh starts a new sweep.
  void sendDevices() {
    if (server_->hasArg("fresh")) lan_.scan();
    String out = "{\"scanning\":" + String(lan_.scanning() ? "true" : "false") + ",\"gateway\":" + Json::str(WiFi.gatewayIP().toString()) + ",\"devices\":[";
    bool first = true;
    for (const auto &d : lan_.found()) {
      out += String(first ? "" : ",") + "{\"ip\":" + Json::str(IPAddress(d.ip).toString()) + ",\"mac\":\"" + Lan::formatMac(d.mac) + "\"}";
      first = false;
    }
    sendJson(200, out + "]}");
  }

  // Wake-on-LAN: mac and a label to show, or no mac to turn it off.
  void saveWake() {
    String mac = server_->arg("mac"), label = server_->arg("label");
    uint8_t m[6];
    if (mac.isEmpty()) return settings_.saveWake("", ""), sendJson(200, "{}");
    if (!Lan::parseMac(mac, m)) return sendJson(400, "{\"error\":\"Use a MAC address like aa:bb:cc:dd:ee:ff\"}");
    label.trim();
    settings_.saveWake(Lan::formatMac(m), label.substring(0, 32));
    sendJson(200, "{}");
  }

  // On the hotspot every unknown URL goes to our page, so phones show it as a captive portal.
  void notFound() {
    if (!net_.hotspotUp()) return (void)server_->send(404, "text/plain", "Not found");
    server_->sendHeader("Location", "http://192.168.4.1/");
    server_->send(302, "text/html", "<a href=\"http://192.168.4.1/\">Set up tiny-kvm</a>");
  }

  // On the hotspot, a request for any other site is a phone or browser looking for the
  // internet. Send it to our page, like any captive portal.
  bool foreignHost() {
    if (!net_.hotspotUp()) return false;
    String host = server_->hostHeader();
    return host != "192.168.4.1" && host != net_.ip() && host != String(net_.host()) + ".local";
  }

  // upload-fs.sh writes a build id to /version.
  static String readVersion() {
    File f = LittleFS.open("/version");
    String v = f ? f.readString() : String(millis());
    v.trim();
    return v;
  }

  void sendJson(int code, const String &body) {
    server_->sendHeader("Cache-Control", "no-store");
    server_->send(code, "application/json", body);
  }
};
