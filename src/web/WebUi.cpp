#include "WebUi.h"
#include <LittleFS.h>
#include "../core/Config.h"
#include "../core/Json.h"

WebUi::WebUi(Settings &settings, WifiLink &wifi, Auth &auth, Target &target, LanScanner &lan)
    : settings_(settings), wifi_(wifi), auth_(auth), target_(target), lan_(lan) {}

void WebUi::begin(bool tunnelOnly, std::function<bool()> isAuthorized) {
  isAuthorized_ = isAuthorized;
  LittleFS.begin();
  buildVersion_ = readFilesystemVersion();
  minFreeHeap_ = ESP.getFreeHeap();

  if (tunnelOnly) {
    return;
  }

  server_.reset(new Platform::HttpServer(Config::HTTP_PORT));

  Platform::collectHttpHeaders(*server_);
  server_->enableETag(true, [this](FS &, const String &path) { return buildVersion_ + path; });

  server_->on("/", [this] { sendEntryPage(); });
  server_->on("/api/auth", HTTP_GET, [this] { sendAuthState(); });
  server_->on("/api/scan", HTTP_GET, [this] { if (requireAuthorized()) sendWifiScan(); });
  server_->on("/api/join", HTTP_GET, [this] { if (requireAuthorized()) sendWifiJoinStatus(); });
  server_->on("/api/join", HTTP_POST, [this] { if (requireSameOrigin() && requireAuthorized()) handleWifiJoinStart(); });
  server_->on("/api/devices", HTTP_GET, [this] { if (requireAuthorized()) sendLanDevices(); });
  server_->on("/api/wol", HTTP_POST, [this] { if (requireSameOrigin() && requireAuthorized()) handleSaveWakeOnLan(); });

  if (isHomeMode()) {
    registerPasswordRoutes();
  }
}

void WebUi::start() {
  if (!server_) {
    return;
  }

  server_->serveStatic("/vendor/", LittleFS, "/vendor/", "public, max-age=31536000, immutable");
  server_->serveStatic("/", LittleFS, "/", "no-cache");
  server_->onNotFound([this] { handleNotFound(); });
  server_->begin();
}

void WebUi::loop() {
  const uint32_t freeHeap = ESP.getFreeHeap();
  if (freeHeap < minFreeHeap_) {
    minFreeHeap_ = freeHeap;
  }
  if (server_) {
    server_->handleClient();
  }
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
      .field("minHeap", static_cast<unsigned long>(minFreeHeap_))
      .field("maxBlock", static_cast<unsigned long>(Platform::maxFreeBlock()))
      .field("frag", Platform::heapFragmentation())
      .rawField("target", target_.toJson())
      .rawField("wol", wakeJson);

  if (!action.isEmpty()) {
    response.field("act", action).field("ok", actionOk);
  }
  return response.build();
}

WebUi::TunnelHttpResponse WebUi::prepareTunnelHttp(const TunnelHttpRequest &request) {
  if (request.method == "GET" && request.path == "/api/auth") {
    return buildTunnelJson(200, buildAuthJson());
  }
  if (request.method == "GET" && request.path == "/api/scan") {
    return buildTunnelJson(200, buildWifiScanJson(hasQueryKey(request.query, "fresh")));
  }
  if (request.method == "GET" && request.path == "/api/join") {
    return buildTunnelJson(200, buildWifiJoinStatusJson());
  }
  if (request.method == "POST" && request.path == "/api/join") {
    const ActionResult result = startWifiJoin(extractFormParam(request.body, "ssid"),
                                              extractFormParam(request.body, "pass"));
    return buildTunnelJson(result.statusCode, result.jsonBody);
  }
  if (request.method == "GET" && request.path == "/api/devices") {
    return buildTunnelJson(200, buildLanDevicesJson(hasQueryKey(request.query, "fresh")));
  }
  if (request.method == "POST" && request.path == "/api/wol") {
    const ActionResult result = saveWakeOnLan(extractFormParam(request.body, "mac"),
                                              extractFormParam(request.body, "label"));
    return buildTunnelJson(result.statusCode, result.jsonBody);
  }

  if (request.method == "GET") {
    const String targetPath = request.path == "/" ? resolveEntryPagePath() : request.path;
    return buildTunnelStaticFile(targetPath, request.ifNoneMatch);
  }

  return buildTunnelText(404, "Not Found", "Not found");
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

bool WebUi::requireSameOrigin() {
  const String origin = server_->header("Origin");
  if (!origin.isEmpty() && !isOriginMatchingHost(origin, server_->hostHeader())) {
    sendJson(403, "{\"error\":\"Bad origin\"}");
    return false;
  }
  return true;
}

bool WebUi::isOriginMatchingHost(const String &origin, const String &host) {
  const int schemeEnd = origin.indexOf("://");
  if (schemeEnd < 0) {
    return false;
  }
  String originHost = origin.substring(schemeEnd + 3);
  const int slashIndex = originHost.indexOf('/');
  if (slashIndex >= 0) {
    originHost = originHost.substring(0, slashIndex);
  }
  originHost.toLowerCase();

  String expectedHost = host;
  expectedHost.toLowerCase();
  if (originHost == expectedHost) {
    return true;
  }
  return originHost == expectedHost + ":80" || expectedHost == originHost + ":80";
}

void WebUi::registerPasswordRoutes() {
  server_->on("/api/login", HTTP_POST, [this] { if (requireSameOrigin()) handleLogin(); });
  server_->on("/api/logout", HTTP_POST, [this] { if (requireSameOrigin()) handleLogout(); });
  server_->on("/api/logout-all", HTTP_POST, [this] { if (requireSameOrigin() && requireAuthorized()) handleLogoutAll(); });
  server_->on("/api/password/change", HTTP_POST, [this] { if (requireSameOrigin() && requireAuthorized()) handleChangePassword(); });
}

void WebUi::sendSecurityHeaders() {
  server_->sendHeader(F("X-Frame-Options"), F("DENY"));
  server_->sendHeader(F("Content-Security-Policy"), F("frame-ancestors 'none'"));
  server_->sendHeader(F("X-Content-Type-Options"), F("nosniff"));
  server_->sendHeader(F("Referrer-Policy"), F("no-referrer"));
}

void WebUi::sendEntryPage() {
  if (isCaptivePortalProbe()) {
    handleNotFound();
    return;
  }

  const String path = resolveEntryPagePath();
  File page = LittleFS.open(LittleFS.exists(path + ".gz") ? path + ".gz" : path, "r");
  if (!page) {
    sendSecurityHeaders();
    server_->send(503, F("text/plain"), F("Web files missing: run ./upload-fs.sh"));
    return;
  }

  sendSecurityHeaders();
  server_->sendHeader(F("Cache-Control"), F("no-cache"));
  server_->streamFile(page, F("text/html"));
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
  sendJson(200, buildAuthJson());
}

void WebUi::handleLogin() {
  switch (auth_.verifyPassword(server_->arg("pass"))) {
    case Auth::VerifyResult::Ok:
      server_->sendHeader(F("Set-Cookie"), Auth::cookieHeaderFor(auth_.createSession()));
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
  server_->sendHeader(F("Set-Cookie"), Auth::clearCookieHeader());
  sendJson(200, "{}");
}

void WebUi::handleLogoutAll() {
  auth_.logoutAll();
  if (onSignOutAll_) {
    onSignOutAll_();
  }
  server_->sendHeader(F("Set-Cookie"), Auth::clearCookieHeader());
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
  server_->sendHeader(F("Set-Cookie"), Auth::cookieHeaderFor(auth_.setPassword(newPassword)));
  sendJson(200, "{}");
}

void WebUi::sendLockedResponse() {
  sendJson(429, Json::ObjectBuilder()
                    .field("error", "Too many tries")
                    .field("wait", auth_.lockedRemainingSeconds())
                    .build());
}

void WebUi::sendWifiScan() {
  sendJson(200, buildWifiScanJson(server_->hasArg("fresh")));
}

void WebUi::handleWifiJoinStart() {
  const ActionResult result = startWifiJoin(server_->arg("ssid"), server_->arg("pass"));
  sendJson(result.statusCode, result.jsonBody);
}

void WebUi::sendWifiJoinStatus() {
  sendJson(200, buildWifiJoinStatusJson());
}

void WebUi::sendLanDevices() {
  sendJson(200, buildLanDevicesJson(server_->hasArg("fresh")));
}

void WebUi::handleSaveWakeOnLan() {
  const ActionResult result = saveWakeOnLan(server_->arg("mac"), server_->arg("label"));
  sendJson(result.statusCode, result.jsonBody);
}

void WebUi::handleNotFound() {
  sendSecurityHeaders();
  if (!wifi_.isHotspotUp()) {
    server_->send(404, F("text/plain"), F("Not found"));
    return;
  }

  server_->sendHeader(F("Location"), F("http://192.168.4.1/"));
  server_->send(302, F("text/html"), F("<a href=\"http://192.168.4.1/\">Set up termlet</a>"));
}

bool WebUi::isCaptivePortalProbe() const {
  if (!wifi_.isHotspotUp()) {
    return false;
  }

  const String host = server_->hostHeader();
  return host != "192.168.4.1" && host != wifi_.ipAddress() &&
         host != String(wifi_.hostname()) + ".local";
}

String WebUi::buildAuthJson() const {
  const char *modeName =
      !settings_.isSetupComplete() ? "setup" : settings_.isAnywhereMode() ? "anywhere" : "home";
  return Json::ObjectBuilder().field("mode", modeName).field("session", isAuthorized()).build();
}

String WebUi::buildWifiScanJson(bool fresh) {
  if (fresh) {
    wifi_.startScan();
  }

  const auto &networks = wifi_.scanResults();
  String networksJson;
  networksJson.reserve(networks.size() * 64 + 2);
  networksJson = "[";
  bool first = true;
  for (const auto &network : networks) {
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

  return Json::ObjectBuilder()
      .field("scanning", wifi_.isScanning())
      .rawField("networks", networksJson)
      .build();
}

WebUi::ActionResult WebUi::startWifiJoin(const String &ssid, const String &password) {
  if (ssid.isEmpty() || ssid.length() > 32) {
    return {400, "{\"error\":\"Bad network name\"}"};
  }
  if (!password.isEmpty() && (password.length() < 8 || password.length() > 63)) {
    return {400, "{\"error\":\"Password must be 8 to 63 characters\"}"};
  }

  wifi_.joinNetwork(ssid, password);
  return {202, "{}"};
}

String WebUi::buildWifiJoinStatusJson() const {
  static constexpr const char *JOIN_STATE_NAMES[] = {"idle", "joining", "joined", "failed"};
  const int stateIndex = static_cast<int>(wifi_.joinState());

  return Json::ObjectBuilder()
      .field("state", JOIN_STATE_NAMES[stateIndex])
      .field("ssid", wifi_.joiningSsid())
      .field("reason", wifi_.joinError())
      .field("ip", wifi_.ipAddress())
      .field("host", String(wifi_.hostname()) + ".local")
      .build();
}

String WebUi::buildLanDevicesJson(bool fresh) {
  if (fresh) {
    lan_.startScan();
  }

  const auto &devices = lan_.foundDevices();
  String devicesJson;
  devicesJson.reserve(devices.size() * 48 + 2);
  devicesJson = "[";
  bool first = true;
  for (const auto &device : devices) {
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

  return Json::ObjectBuilder()
      .field("scanning", lan_.isScanning())
      .field("gateway", WiFi.gatewayIP().toString())
      .rawField("devices", devicesJson)
      .build();
}

WebUi::ActionResult WebUi::saveWakeOnLan(const String &mac, String label) {
  if (mac.isEmpty()) {
    settings_.saveWake("", "");
    return {200, "{}"};
  }

  uint8_t parsedMac[6];
  if (!LanScanner::parseMac(mac, parsedMac)) {
    return {400, "{\"error\":\"Use a MAC address like aa:bb:cc:dd:ee:ff\"}"};
  }

  label.trim();
  settings_.saveWake(LanScanner::formatMac(parsedMac), label.substring(0, 32));
  return {200, "{}"};
}

WebUi::TunnelHttpResponse WebUi::buildTunnelJson(int statusCode, const String &jsonBody) {
  TunnelHttpResponse response;
  response.head = "HTTP/1.1 " + String(statusCode) + " " + statusReason(statusCode) +
                  "\r\nContent-Type: application/json"
                  "\r\nCache-Control: no-store"
                  "\r\nX-Frame-Options: DENY"
                  "\r\nContent-Security-Policy: frame-ancestors 'none'"
                  "\r\nX-Content-Type-Options: nosniff"
                  "\r\nReferrer-Policy: no-referrer"
                  "\r\nContent-Length: " +
                  String(jsonBody.length()) + "\r\n\r\n" + jsonBody;
  return response;
}

WebUi::TunnelHttpResponse WebUi::buildTunnelText(int statusCode, const char *reason,
                                                 const String &body) {
  TunnelHttpResponse response;
  response.head = "HTTP/1.1 " + String(statusCode) + " " + reason +
                  "\r\nContent-Type: text/plain"
                  "\r\nX-Frame-Options: DENY"
                  "\r\nContent-Security-Policy: frame-ancestors 'none'"
                  "\r\nX-Content-Type-Options: nosniff"
                  "\r\nReferrer-Policy: no-referrer"
                  "\r\nContent-Length: " +
                  String(body.length()) + "\r\n\r\n" + body;
  return response;
}

WebUi::TunnelHttpResponse WebUi::buildTunnelStaticFile(const String &uriPath,
                                                       const String &ifNoneMatch) {
  if (!uriPath.startsWith("/") || uriPath.indexOf("..") >= 0) {
    return buildTunnelText(404, "Not Found", "Not found");
  }

  const bool isGzipped = LittleFS.exists(uriPath + ".gz");
  const String fsPath = isGzipped ? uriPath + ".gz" : uriPath;
  if (!isGzipped && !LittleFS.exists(fsPath)) {
    return buildTunnelText(404, "Not Found", "Not found");
  }

  const String etag = "\"" + buildVersion_ + fsPath + "\"";
  const char *cacheControl =
      uriPath.startsWith("/vendor/") ? "public, max-age=31536000, immutable" : "no-cache";

  if (!ifNoneMatch.isEmpty() && (ifNoneMatch == etag || ifNoneMatch == buildVersion_ + fsPath)) {
    TunnelHttpResponse response;
    response.head = "HTTP/1.1 304 Not Modified"
                    "\r\nETag: " +
                    etag +
                    "\r\nCache-Control: " + cacheControl +
                    "\r\nX-Frame-Options: DENY"
                    "\r\nX-Content-Type-Options: nosniff"
                    "\r\nReferrer-Policy: no-referrer"
                    "\r\nContent-Length: 0\r\n\r\n";
    return response;
  }

  File file = LittleFS.open(fsPath, "r");
  if (!file || file.isDirectory()) {
    if (file) {
      file.close();
    }
    return buildTunnelText(404, "Not Found", "Not found");
  }

  TunnelHttpResponse response;
  response.head = "HTTP/1.1 200 OK"
                  "\r\nContent-Type: " +
                  String(mimeTypeForPath(uriPath)) +
                  "\r\nCache-Control: " + cacheControl +
                  "\r\nETag: " + etag +
                  "\r\nX-Frame-Options: DENY"
                  "\r\nContent-Security-Policy: frame-ancestors 'none'"
                  "\r\nX-Content-Type-Options: nosniff"
                  "\r\nReferrer-Policy: no-referrer";
  if (isGzipped) {
    response.head += "\r\nContent-Encoding: gzip";
  }
  response.head += "\r\nContent-Length: " + String(file.size()) + "\r\n\r\n";
  response.file = file;
  return response;
}

void WebUi::sendJson(int statusCode, const String &jsonBody) {
  sendSecurityHeaders();
  server_->sendHeader(F("Cache-Control"), F("no-store"));
  server_->send(statusCode, F("application/json"), jsonBody);
}

String WebUi::readFilesystemVersion() {
  File versionFile = LittleFS.open("/version", "r");
  String version = versionFile ? versionFile.readString() : String(millis());
  if (versionFile) {
    versionFile.close();
  }
  version.trim();
  return version;
}

const char *WebUi::mimeTypeForPath(const String &path) {
  if (path.endsWith(".html")) return "text/html";
  if (path.endsWith(".css")) return "text/css";
  if (path.endsWith(".js")) return "application/javascript";
  if (path.endsWith(".json")) return "application/json";
  if (path.endsWith(".svg")) return "image/svg+xml";
  if (path.endsWith(".png")) return "image/png";
  if (path.endsWith(".ico")) return "image/x-icon";
  if (path.endsWith(".sh")) return "text/x-shellscript";
  return "application/octet-stream";
}

const char *WebUi::statusReason(int statusCode) {
  switch (statusCode) {
    case 200: return "OK";
    case 202: return "Accepted";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 404: return "Not Found";
    case 429: return "Too Many Requests";
    default: return "Error";
  }
}

String WebUi::extractFormParam(const String &encoded, const char *key) {
  const String prefix = String(key) + "=";
  int start = 0;

  while (start <= static_cast<int>(encoded.length())) {
    const int amp = encoded.indexOf('&', start);
    const String pair = amp < 0 ? encoded.substring(start) : encoded.substring(start, amp);
    if (pair.startsWith(prefix)) {
      return urlDecode(pair.substring(prefix.length()));
    }
    if (amp < 0) {
      break;
    }
    start = amp + 1;
  }
  return "";
}

bool WebUi::hasQueryKey(const String &query, const char *key) {
  const String keyStr(key);
  int start = 0;

  while (start <= static_cast<int>(query.length())) {
    const int amp = query.indexOf('&', start);
    const String pair = amp < 0 ? query.substring(start) : query.substring(start, amp);
    if (pair == keyStr || pair.startsWith(keyStr + "=")) {
      return true;
    }
    if (amp < 0) {
      break;
    }
    start = amp + 1;
  }
  return false;
}

String WebUi::urlDecode(const String &encoded) {
  String out;
  out.reserve(encoded.length());

  for (size_t index = 0; index < encoded.length(); index++) {
    const char ch = encoded[index];
    if (ch == '+') {
      out += ' ';
    } else if (ch == '%' && index + 2 < encoded.length()) {
      char hex[3] = {encoded[index + 1], encoded[index + 2], '\0'};
      out += static_cast<char>(strtoul(hex, nullptr, 16));
      index += 2;
    } else {
      out += ch;
    }
  }
  return out;
}
