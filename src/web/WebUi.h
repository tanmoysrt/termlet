#pragma once
#include <Arduino.h>
#include <WebServer.h>
#include <functional>
#include <memory>
#include "../console/Target.h"
#include "../core/Settings.h"
#include "../network/LanScanner.h"
#include "../network/WifiLink.h"
#include "Auth.h"

// Serves the LittleFS web UI, JSON API routes, and captive-portal redirects.
// Access policy is injected via `isAuthorized`:
//   - Setup mode: browser holding the setup claim cookie
//   - Home mode: valid password session cookie
//   - Anywhere mode: all requests allowed (server binds to 127.0.0.1 only for Tunnel)
class WebUi {
 public:
  WebUi(Settings &settings, WifiLink &wifi, Auth &auth, Target &target, LanScanner &lan);

  void begin(bool loopbackOnly, std::function<bool()> isAuthorized);

  // Registers catch-all static file handlers and starts listening. Call after SetupApi::begin().
  void start();
  void loop();

  WebServer &server() { return *server_; }
  void onSignOutAll(std::function<void()> callback) { onSignOutAll_ = callback; }

  // Handles WebSocket terminal control commands ("", "p<seq>", "c", "r", "o", "w") and returns
  // a JSON status snapshot. Safe to call from both the main loop task and the Tunnel task.
  String handleControlMessage(const String &message);

 private:
  bool isHomeMode() const;
  bool isAuthorized() const;
  bool requireAuthorized();

  void registerPasswordRoutes();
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

  void sendJson(int statusCode, const String &jsonBody);
  static String readFilesystemVersion();

  Settings &settings_;
  WifiLink &wifi_;
  Auth &auth_;
  Target &target_;
  LanScanner &lan_;

  std::unique_ptr<WebServer> server_;
  std::function<bool()> isAuthorized_;
  std::function<void()> onSignOutAll_;
  String buildVersion_;
};
