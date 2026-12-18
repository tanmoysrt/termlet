#pragma once
#include <Arduino.h>
#include <FS.h>
#include <functional>
#include <memory>
#include "../console/Target.h"
#include "../core/Platform.h"
#include "../core/Settings.h"
#include "../network/LanScanner.h"
#include "../network/WifiLink.h"
#include "Auth.h"

// Serves the LittleFS web UI, JSON API routes, and captive-portal redirects.
// In Setup and Home modes, binds an ESP8266WebServer on port 80.
// In Anywhere mode, skips ESP8266WebServer entirely (saving RAM) and dispatches requests
// arrived over Tunnel directly in-process via handleTunnelHttp().
class WebUi {
 public:
  struct TunnelHttpRequest {
    String method;
    String path;
    String query;
    String ifNoneMatch;
    String body;
  };

  struct TunnelHttpResponse {
    String head;
    File file;
  };

  WebUi(Settings &settings, WifiLink &wifi, Auth &auth, Target &target, LanScanner &lan);

  void begin(bool tunnelOnly, std::function<bool()> isAuthorized);
  void start();
  void loop();

  Platform::HttpServer &server() { return *server_; }
  void onSignOutAll(std::function<void()> callback) { onSignOutAll_ = callback; }

  String handleControlMessage(const String &message);
  TunnelHttpResponse prepareTunnelHttp(const TunnelHttpRequest &request);

 private:
  struct ActionResult {
    int statusCode;
    String jsonBody;
  };

  bool isHomeMode() const;
  bool isAuthorized() const;
  bool requireAuthorized();
  bool requireSameOrigin();
  static bool isOriginMatchingHost(const String &origin, const String &host);

  void registerPasswordRoutes();
  void sendSecurityHeaders();
  void sendEntryPage();
  String resolveEntryPagePath() const;
  void sendAuthState();
  void handleLogin();
  void handleLogout();
  void handleLogoutAll();
  void handleChangePassword();
  void sendLockedResponse();
  void sendWifiScan();
  void handleWifiJoinStart();
  void sendWifiJoinStatus();
  void sendLanDevices();
  void handleSaveWakeOnLan();
  void handleNotFound();
  bool isCaptivePortalProbe() const;

  String buildAuthJson() const;
  String buildWifiScanJson(bool fresh);
  ActionResult startWifiJoin(const String &ssid, const String &password);
  String buildWifiJoinStatusJson() const;
  String buildLanDevicesJson(bool fresh);
  ActionResult saveWakeOnLan(const String &mac, String label);

  static TunnelHttpResponse buildTunnelJson(int statusCode, const String &jsonBody);
  static TunnelHttpResponse buildTunnelText(int statusCode, const char *reason, const String &body);
  TunnelHttpResponse buildTunnelStaticFile(const String &uriPath, const String &ifNoneMatch);

  void sendJson(int statusCode, const String &jsonBody);
  static String readFilesystemVersion();
  static const char *mimeTypeForPath(const String &path);
  static const char *statusReason(int statusCode);
  static String extractFormParam(const String &encoded, const char *key);
  static bool hasQueryKey(const String &query, const char *key);
  static String urlDecode(const String &encoded);

  Settings &settings_;
  WifiLink &wifi_;
  Auth &auth_;
  Target &target_;
  LanScanner &lan_;

  std::unique_ptr<Platform::HttpServer> server_;
  std::function<bool()> isAuthorized_;
  std::function<void()> onSignOutAll_;
  String buildVersion_;
  uint32_t minFreeHeap_ = 0xffffffffu;
};
