#include "WebUi.h"
#include <LittleFS.h>
#include "../core/Config.h"
#include "../core/Json.h"

WebUi::WebUi(Settings &settings, WifiLink &wifi, Auth &auth, Target &target, LanScanner &lan)
    : settings_(settings), wifi_(wifi), auth_(auth), target_(target), lan_(lan) {}

void WebUi::begin(bool loopbackOnly, std::function<bool()> isAuthorized) {
  isAuthorized_ = isAuthorized;
  server_.reset(loopbackOnly ? new WebServer(IPAddress(127, 0, 0, 1), Config::HTTP_PORT)
                             : new WebServer(Config::HTTP_PORT));

  LittleFS.begin();
  buildVersion_ = readFilesystemVersion();

  static const char *COLLECTED_HEADERS[] = {"Cookie"};
  server_->collectHeaders(COLLECTED_HEADERS, 1);

  // Static files only change when LittleFS is reflashed, so the build version makes a cheap ETag.
  server_->enableETag(true, [this](FS &, const String &path) { return buildVersion_ + path; });
  server_->addMiddleware([](WebServer &srv, Middleware::Callback next) {
    srv.sendHeader("X-Frame-Options", "DENY");
    srv.sendHeader("X-Content-Type-Options", "nosniff");
    srv.sendHeader("Referrer-Policy", "no-referrer");
    return next();
  });

  server_->on("/", [this] { sendEntryPage(); });
  server_->on("/api/auth", HTTP_GET, [this] { sendAuthState(); });
  server_->on("/api/scan", HTTP_GET, [this] { if (requireAuthorized()) sendWifiScan(); });
  server_->on("/api/join", HTTP_GET, [this] { if (requireAuthorized()) sendWifiJoinStatus(); });
  server_->on("/api/join", HTTP_POST, [this] { if (requireAuthorized()) handleWifiJoinStart(); });
  server_->on("/api/devices", HTTP_GET, [this] { if (requireAuthorized()) sendLanDevices(); });
  server_->on("/api/wol", HTTP_POST, [this] { if (requireAuthorized()) handleSaveWakeOnLan(); });

  if (isHomeMode()) {
    registerPasswordRoutes();
  }
}

void WebUi::start() {
  // Static routes match every GET and must be registered last so API routes take priority.
  server_->serveStatic("/vendor/", LittleFS, "/vendor/", "public, max-age=31536000, immutable");
  server_->serveStatic("/", LittleFS, "/", "no-cache");
  server_->onNotFound([this] { handleNotFound(); });
  server_->begin();
}

void WebUi::loop() {
  server_->handleClient();
}

String WebUi::handleControlMessage(const String &message) {
  String pingSequence = "0";
  String action;
  bool actionOk = true;

  if (message.startsWith("p")) {
    pingSequence = message.substring(1);
  } else if (message == "c") {
    action = message;
    target_.probe();
  } else if (message == "r") {
    action = message;
    actionOk = target_.sendSysrq("reboot");
  } else if (message == "o") {
    action = message;
    actionOk = target_.sendSysrq("off");
  } else if (message == "w") {
    action = message;
    actionOk = LanScanner::sendWakePacket(settings_.wakeMac());
  } else if (!message.isEmpty()) {
    return "";
  }

  const bool anywhere = settings_.isAnywhereMode();
  const String displayHost =
      anywhere ? settings_.relayHost() : String(wifi_.hostname()) + ".local";
  const String wakeJson = Json::ObjectBuilder()
                              .field("mac", settings_.wakeMac())
                              .field("label", settings_.wakeLabel())
                              .build();

  Json::ObjectBuilder response;
  response.field("n", static_cast<long>(pingSequence.toInt()))
      .field("mode", anywhere ? "anywhere" : "home")
      .field("ssid", WiFi.SSID())
      .field("ip", wifi_.ipAddress())
      .field("host", displayHost)
      .field("rssi", static_cast<int>(WiFi.RSSI()))
      .field("up", millis() / 1000)
      .field("heap", static_cast<unsigned long>(ESP.getFreeHeap()))
      .field("minHeap", static_cast<unsigned long>(ESP.getMinFreeHeap()))
      .rawField("target", target_.toJson())
      .rawField("wol", wakeJson);

  if (!action.isEmpty()) {
    response.field("act", action).field("ok", actionOk);
  }
  return response.build();
}

bool WebUi::isHomeMode() const {
  return settings_.isSetupComplete() && settings_.isHomeMode();
}

bool WebUi::isAuthorized() const {
  return isAuthorized_ && isAuthorized_();
}

bool WebUi::requireAuthorized() {
  if (isAuthorized()) {
    return true;
  }
  sendJson(401, "{\"error\":\"Sign in first\"}");
  return false;
}

void WebUi::registerPasswordRoutes() {
  server_->on("/api/login", HTTP_POST, [this] { handleLogin(); });
  server_->on("/api/logout", HTTP_POST, [this] { handleLogout(); });
  server_->on("/api/logout-all", HTTP_POST, [this] { if (requireAuthorized()) handleLogoutAll(); });
  server_->on("/api/password/change", HTTP_POST, [this] { if (requireAuthorized()) handleChangePassword(); });
}

void WebUi::sendEntryPage() {
  if (isCaptivePortalProbe()) {
    handleNotFound();
    return;
  }

  const String path = resolveEntryPagePath();
  File page = LittleFS.open(LittleFS.exists(path + ".gz") ? path + ".gz" : path);
  if (!page) {
    server_->send(503, "text/plain", "Web files missing: run ./upload-fs.sh");
    return;
  }

  server_->sendHeader("Cache-Control", "no-cache");
  server_->streamFile(page, "text/html");
  page.close();
}

String WebUi::resolveEntryPagePath() const {
  if (!settings_.isSetupComplete()) {
    return "/setup.html";
  }
  if (settings_.isAnywhereMode()) {
    return "/index.html";
  }
  return isAuthorized() ? "/index.html" : "/login.html";
}

void WebUi::sendAuthState() {
  const char *modeName =
      !settings_.isSetupComplete() ? "setup" : settings_.isAnywhereMode() ? "anywhere" : "home";
  sendJson(200, Json::ObjectBuilder().field("mode", modeName).field("session", isAuthorized()).build());
}

void WebUi::handleLogin() {
  switch (auth_.verifyPassword(server_->arg("pass"))) {
    case Auth::VerifyResult::Ok:
      server_->sendHeader("Set-Cookie", Auth::cookieHeaderFor(auth_.createSession()));
      sendJson(200, "{}");
      return;
    case Auth::VerifyResult::Wrong:
      sendJson(401, "{\"error\":\"Wrong password\"}");
      return;
    case Auth::VerifyResult::Locked:
      sendLockedResponse();
      return;
  }
}

void WebUi::handleLogout() {
  auth_.logout(server_->header("Cookie"));
  server_->sendHeader("Set-Cookie", Auth::clearCookieHeader());
  sendJson(200, "{}");
}

void WebUi::handleLogoutAll() {
  auth_.logoutAll();
  if (onSignOutAll_) {
    onSignOutAll_();
  }
  server_->sendHeader("Set-Cookie", Auth::clearCookieHeader());
  sendJson(200, "{}");
}

void WebUi::handleChangePassword() {
  const String newPassword = server_->arg("pass");
  if (newPassword.length() < 8 || newPassword.length() > 64) {
    sendJson(400, "{\"error\":\"Use at least 8 characters\"}");
    return;
  }

  switch (auth_.verifyPassword(server_->arg("current"))) {
    case Auth::VerifyResult::Ok:
      break;
    case Auth::VerifyResult::Wrong:
      sendJson(401, "{\"error\":\"Wrong password\"}");
      return;
    case Auth::VerifyResult::Locked:
      sendLockedResponse();
      return;
  }

  if (onSignOutAll_) {
    onSignOutAll_();
  }
  server_->sendHeader("Set-Cookie", Auth::cookieHeaderFor(auth_.setPassword(newPassword)));
  sendJson(200, "{}");
}

void WebUi::sendLockedResponse() {
  sendJson(429, Json::ObjectBuilder()
                    .field("error", "Too many tries")
                    .field("wait", auth_.lockedRemainingSeconds())
                    .build());
}

void WebUi::sendWifiScan() {
  if (server_->hasArg("fresh")) {
    wifi_.startScan();
  }

  String networksJson = "[";
  bool first = true;
  for (const auto &network : wifi_.scanResults()) {
    if (!first) {
      networksJson += ',';
    }
    first = false;
    networksJson += Json::ObjectBuilder()
                        .field("ssid", network.ssid)
                        .field("rssi", static_cast<long>(network.rssi))
                        .field("lock", network.isEncrypted)
                        .build();
  }
  networksJson += "]";

  sendJson(200, Json::ObjectBuilder()
                    .field("scanning", wifi_.isScanning())
                    .rawField("networks", networksJson)
                    .build());
}

void WebUi::handleWifiJoinStart() {
  const String ssid = server_->arg("ssid");
  const String password = server_->arg("pass");

  if (ssid.isEmpty() || ssid.length() > 32) {
    sendJson(400, "{\"error\":\"Bad network name\"}");
    return;
  }
  if (!password.isEmpty() && (password.length() < 8 || password.length() > 63)) {
    sendJson(400, "{\"error\":\"Password must be 8 to 63 characters\"}");
    return;
  }

  wifi_.joinNetwork(ssid, password);
  sendJson(202, "{}");
}

void WebUi::sendWifiJoinStatus() {
  static constexpr const char *JOIN_STATE_NAMES[] = {"idle", "joining", "joined", "failed"};
  const int stateIndex = static_cast<int>(wifi_.joinState());

  sendJson(200, Json::ObjectBuilder()
                    .field("state", JOIN_STATE_NAMES[stateIndex])
                    .field("ssid", wifi_.joiningSsid())
                    .field("reason", wifi_.joinError())
                    .field("ip", wifi_.ipAddress())
                    .field("host", String(wifi_.hostname()) + ".local")
                    .build());
}

void WebUi::sendLanDevices() {
  if (server_->hasArg("fresh")) {
    lan_.startScan();
  }

  String devicesJson = "[";
  bool first = true;
  for (const auto &device : lan_.foundDevices()) {
    if (!first) {
      devicesJson += ',';
    }
    first = false;
    devicesJson += Json::ObjectBuilder()
                       .field("ip", IPAddress(device.ipNetworkOrder).toString())
                       .field("mac", LanScanner::formatMac(device.mac))
                       .build();
  }
  devicesJson += "]";

  sendJson(200, Json::ObjectBuilder()
                    .field("scanning", lan_.isScanning())
                    .field("gateway", WiFi.gatewayIP().toString())
                    .rawField("devices", devicesJson)
                    .build());
}

void WebUi::handleSaveWakeOnLan() {
  const String mac = server_->arg("mac");
  String label = server_->arg("label");

  if (mac.isEmpty()) {
    settings_.saveWake("", "");
    sendJson(200, "{}");
    return;
  }

  uint8_t parsedMac[6];
  if (!LanScanner::parseMac(mac, parsedMac)) {
    sendJson(400, "{\"error\":\"Use a MAC address like aa:bb:cc:dd:ee:ff\"}");
    return;
  }

  label.trim();
  settings_.saveWake(LanScanner::formatMac(parsedMac), label.substring(0, 32));
  sendJson(200, "{}");
}

void WebUi::handleNotFound() {
  if (!wifi_.isHotspotUp()) {
    server_->send(404, "text/plain", "Not found");
    return;
  }

  // Redirect unknown paths on the setup hotspot so phones pop open the captive portal.
  server_->sendHeader("Location", "http://192.168.4.1/");
  server_->send(302, "text/html", "<a href=\"http://192.168.4.1/\">Set up termlet</a>");
}

bool WebUi::isCaptivePortalProbe() const {
  if (!wifi_.isHotspotUp()) {
    return false;
  }

  const String host = server_->hostHeader();
  return host != "192.168.4.1" && host != wifi_.ipAddress() &&
         host != String(wifi_.hostname()) + ".local";
}

void WebUi::sendJson(int statusCode, const String &jsonBody) {
  server_->sendHeader("Cache-Control", "no-store");
  server_->send(statusCode, "application/json", jsonBody);
}

String WebUi::readFilesystemVersion() {
  File versionFile = LittleFS.open("/version");
  String version = versionFile ? versionFile.readString() : String(millis());
  version.trim();
  return version;
}
