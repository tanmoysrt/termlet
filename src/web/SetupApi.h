#pragma once
#include <Arduino.h>
#include <functional>
#include "../core/Platform.h"
#include "../core/Settings.h"
#include "../network/WifiLink.h"
#include "../relay/RelayDeployer.h"
#include "../relay/Tunnel.h"
#include "Auth.h"

// Drives the guided setup wizard (data/setup.html).
class SetupApi {
 public:
  SetupApi(Settings &settings, WifiLink &wifi, Auth &auth, RelayDeployer &deployer, Tunnel &tunnel);

  void begin(Platform::HttpServer &server, std::function<void()> startTunnel);
  void loop();

  bool holdsSetupClaim();

 private:
  static constexpr const char *CLAIM_COOKIE_NAME = "termlet_setup";
  static constexpr unsigned long CLAIM_IDLE_TIMEOUT_MS = 5 * 60000;
  static constexpr unsigned long CODE_RETRY_INTERVAL_MS = 5000;
  static constexpr unsigned long RESTART_DELAY_MS = 10000;

  bool requireClaimHolder();
  bool requireSameOrigin();
  void sendSetupStatus();
  String resolveCurrentStep();
  String activeRelayHost();
  String buildProgressJson();
  String buildAccountsJson();
  String buildWorkersJson();

  void handleSetMode();
  void handleSetPassword();
  void handleCloudflareAction();
  void handleRequestNewCode();

  void adoptCompletedDeploy();
  void syncRelayEnrollment();
  void completeSetup();

  void sendJson(int statusCode, const String &jsonBody);

  static bool isValidWorkersLabel(const String &label);
  static bool isValidApiToken(const String &token);

  Settings &settings_;
  WifiLink &wifi_;
  Auth &auth_;
  RelayDeployer &deployer_;
  Tunnel &tunnel_;

  Platform::HttpServer *server_ = nullptr;
  std::function<void()> startTunnel_;

  String claimToken_;
  String enrolledPasskeyName_;
  unsigned long lastClaimSeenMs_ = 0;
  unsigned long lastCodeRequestMs_ = 0;
  unsigned long restartAtMs_ = 0;
};
