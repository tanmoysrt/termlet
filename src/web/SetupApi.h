#pragma once
#include <Arduino.h>
#include <WebServer.h>
#include <functional>
#include "../core/Settings.h"
#include "../network/WifiLink.h"
#include "../relay/RelayDeployer.h"
#include "../relay/Tunnel.h"
#include "Auth.h"

// Drives the guided setup wizard (data/setup.html).
// Step progression is derived purely from persisted Settings and live runtime state so
// refreshes or reboots resume cleanly:
//   wifi -> mode -> password                                              (Home)
//                -> cloudflare [-> account] [-> subdomain] -> worker -> deploy -> passkey  (Anywhere)
//   -> done
//
// The first browser to call GET /api/setup receives an exclusive setup claim cookie; another
// browser can take over after 5 idle minutes. Main loop task only.
class SetupApi {
 public:
  SetupApi(Settings &settings, WifiLink &wifi, Auth &auth, RelayDeployer &deployer, Tunnel &tunnel);

  void begin(WebServer &server, std::function<void()> startTunnel);
  void loop();

  // Returns true if the current HTTP request holds the active setup claim cookie.
  bool holdsSetupClaim();

 private:
  static constexpr const char *CLAIM_COOKIE_NAME = "termlet_setup";
  static constexpr unsigned long CLAIM_IDLE_TIMEOUT_MS = 5 * 60000;
  static constexpr unsigned long CODE_RETRY_INTERVAL_MS = 5000;
  static constexpr unsigned long RESTART_DELAY_MS = 10000;

  bool requireClaimHolder();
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

  WebServer *server_ = nullptr;
  std::function<void()> startTunnel_;

  String claimToken_;
  String enrolledPasskeyName_;
  unsigned long lastClaimSeenMs_ = 0;
  unsigned long lastCodeRequestMs_ = 0;
  unsigned long restartAtMs_ = 0;
};
