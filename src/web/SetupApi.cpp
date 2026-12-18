#include "SetupApi.h"
#include "../core/HttpCookies.h"
#include "../core/Json.h"

SetupApi::SetupApi(Settings &settings, WifiLink &wifi, Auth &auth,
                   RelayDeployer &deployer, Tunnel &tunnel)
    : settings_(settings), wifi_(wifi), auth_(auth), deployer_(deployer), tunnel_(tunnel) {}

void SetupApi::begin(Platform::HttpServer &server, std::function<void()> startTunnel) {
  server_ = &server;
  startTunnel_ = startTunnel;

  server.on("/api/setup", HTTP_GET, [this] { sendSetupStatus(); });
  server.on("/api/setup/mode", HTTP_POST, [this] { if (requireSameOrigin() && requireClaimHolder()) handleSetMode(); });
  server.on("/api/setup/password", HTTP_POST, [this] { if (requireSameOrigin() && requireClaimHolder()) handleSetPassword(); });
  server.on("/api/setup/cloudflare", HTTP_POST, [this] { if (requireSameOrigin() && requireClaimHolder()) handleCloudflareAction(); });
  server.on("/api/setup/code", HTTP_POST, [this] { if (requireSameOrigin() && requireClaimHolder()) handleRequestNewCode(); });

  if (settings_.needsRelayReset()) {
    tunnel_.requestRelayReset();
  }
}

void SetupApi::loop() {
  deployer_.loop(wifi_.isOnline() && wifi_.isClockSynced());
  adoptCompletedDeploy();
  syncRelayEnrollment();

  if (restartAtMs_ != 0 && static_cast<long>(millis() - restartAtMs_) >= 0) {
    ESP.restart();
  }
}

bool SetupApi::holdsSetupClaim() {
  if (claimToken_.isEmpty() || !server_) {
    return false;
  }

  const String cookieValue = HttpCookies::extract(server_->header("Cookie"), CLAIM_COOKIE_NAME);
  if (cookieValue != claimToken_) {
    return false;
  }

  lastClaimSeenMs_ = millis();
  return true;
}

bool SetupApi::requireSameOrigin() {
  const String origin = server_->header("Origin");
  if (origin.isEmpty()) {
    return true;
  }
  const int schemeEnd = origin.indexOf("://");
  if (schemeEnd < 0) {
    sendJson(403, "{\"error\":\"Bad origin\"}");
    return false;
  }
  String originHost = origin.substring(schemeEnd + 3);
  const int slashIndex = originHost.indexOf('/');
  if (slashIndex >= 0) {
    originHost = originHost.substring(0, slashIndex);
  }
  originHost.toLowerCase();

  String expectedHost = server_->hostHeader();
  expectedHost.toLowerCase();
  if (originHost == expectedHost || originHost == expectedHost + ":80" ||
      expectedHost == originHost + ":80") {
    return true;
  }
  sendJson(403, "{\"error\":\"Bad origin\"}");
  return false;
}

bool SetupApi::requireClaimHolder() {
  if (holdsSetupClaim()) {
    return true;
  }
  sendJson(409, "{\"error\":\"Setup is open on another device\"}");
  return false;
}

void SetupApi::sendSetupStatus() {
  if (!holdsSetupClaim()) {
    if (!claimToken_.isEmpty() && (millis() - lastClaimSeenMs_) < CLAIM_IDLE_TIMEOUT_MS) {
      sendJson(200, "{\"step\":\"busy\"}");
      return;
    }

    char tokenBuffer[25];
    snprintf(tokenBuffer, sizeof(tokenBuffer), "%08x%08x%08x",
             static_cast<unsigned>(Platform::randomWord()),
             static_cast<unsigned>(Platform::randomWord()),
             static_cast<unsigned>(Platform::randomWord()));
    claimToken_ = tokenBuffer;
    lastClaimSeenMs_ = millis();
    server_->sendHeader(
        F("Set-Cookie"),
        String(CLAIM_COOKIE_NAME) + "=" + claimToken_ + "; Path=/; HttpOnly; SameSite=Strict");
  }

  const String step = resolveCurrentStep();
  Json::ObjectBuilder body;
  body.field("step", step)
      .field("ssid", settings_.wifiSsid())
      .field("ip", wifi_.ipAddress())
      .field("host", String(wifi_.hostname()) + ".local");

  if (settings_.isAnywhereMode()) {
    body.field("relay", activeRelayHost());
  }
  if (step == "account") {
    body.rawField("accounts", buildAccountsJson());
  }
  if (step == "worker") {
    body.field("sub", deployer_.subdomain())
        .field("error", deployer_.workerError())
        .rawField("workers", buildWorkersJson());
  }
  if (step == "deploy") {
    body.rawField("progress", buildProgressJson());
  }
  if (step == "passkey") {
    const Tunnel::SetupState state = tunnel_.setupState();
    const long ttlSeconds =
        state.code.isEmpty() ? 0 : static_cast<long>(state.codeExpiresAtMs - millis()) / 1000;
    if (ttlSeconds <= 0 && (millis() - lastCodeRequestMs_) > CODE_RETRY_INTERVAL_MS) {
      lastCodeRequestMs_ = millis();
      tunnel_.requestEnrollmentCode();
    }
    body.field("code", ttlSeconds > 0 ? state.code : "")
        .field("ttl", max(ttlSeconds, 0L));
  }
  if (step == "done") {
    body.field("passkey", enrolledPasskeyName_);
  }

  sendJson(200, body.build());
}

String SetupApi::resolveCurrentStep() {
  if (settings_.isSetupComplete()) {
    return "done";
  }
  if (settings_.wifiSsid().isEmpty() || !wifi_.isOnline()) {
    return "wifi";
  }
  if (settings_.mode() == Settings::Mode::Unset) {
    return "mode";
  }
  if (settings_.isHomeMode()) {
    return "password";
  }
  if (!settings_.relayHost().isEmpty()) {
    return tunnel_.isOnline() ? "passkey" : "deploy";
  }

  switch (deployer_.state()) {
    case RelayDeployer::State::Idle:
      return "cloudflare";
    case RelayDeployer::State::NeedAccount:
      return "account";
    case RelayDeployer::State::NeedSubdomain:
      return "subdomain";
    case RelayDeployer::State::NeedWorker:
      return "worker";
    default:
      return "deploy";
  }
}

String SetupApi::activeRelayHost() {
  return settings_.relayHost().isEmpty() ? deployer_.deployedHost() : settings_.relayHost();
}

String SetupApi::buildProgressJson() {
  static constexpr const char *ROW_STATES[] = {"done", "busy", "fail", "todo"};
  const int currentStep = settings_.relayHost().isEmpty() ? deployer_.step() : 3;
  const bool failed =
      settings_.relayHost().isEmpty() && deployer_.state() == RelayDeployer::State::Failed;

  String rowsJson = "[";
  for (int index = 0; index < 4; index++) {
    if (index > 0) {
      rowsJson += ',';
    }
    const char *rowState =
        index < currentStep ? ROW_STATES[0]
                            : index > currentStep ? ROW_STATES[3] : ROW_STATES[failed ? 2 : 1];
    rowsJson += Json::quote(rowState);
  }
  rowsJson += "]";

  return Json::ObjectBuilder()
      .rawField("rows", rowsJson)
      .field("error", failed ? deployer_.error() : "")
      .build();
}

String SetupApi::buildAccountsJson() {
  String json = "[";
  bool first = true;
  for (const auto &account : deployer_.accounts()) {
    if (!first) {
      json += ',';
    }
    first = false;
    json += Json::ObjectBuilder().field("id", account.id).field("name", account.name).build();
  }
  json += "]";
  return json;
}

String SetupApi::buildWorkersJson() {
  String json = "[";
  bool first = true;
  for (const auto &worker : deployer_.workers()) {
    if (!first) {
      json += ',';
    }
    first = false;
    json += Json::ObjectBuilder()
                .field("name", worker.name)
                .field("modified", worker.modified)
                .build();
  }
  json += "]";
  return json;
}

void SetupApi::handleSetMode() {
  const String modeArg = server_->arg("mode");
  if (modeArg != "home" && modeArg != "anywhere" && !modeArg.isEmpty()) {
    sendJson(400, "{\"error\":\"Bad mode\"}");
    return;
  }

  deployer_.forget();
  const Settings::Mode mode = modeArg == "home"
                                  ? Settings::Mode::Home
                                  : modeArg == "anywhere" ? Settings::Mode::Anywhere : Settings::Mode::Unset;
  settings_.saveMode(mode);
  sendJson(200, "{}");
}

void SetupApi::handleSetPassword() {
  const String password = server_->arg("pass");
  if (!settings_.isHomeMode()) {
    sendJson(409, "{\"error\":\"Pick home network first\"}");
    return;
  }
  if (password.length() < 8 || password.length() > 64) {
    sendJson(400, "{\"error\":\"Use at least 8 characters\"}");
    return;
  }

  auth_.setPassword(password);
  completeSetup();
  sendJson(200, "{}");
}

void SetupApi::handleCloudflareAction() {
  if (server_->hasArg("token")) {
    String token = server_->arg("token");
    token.trim();
    if (!isValidApiToken(token)) {
      sendJson(400, "{\"error\":\"Paste only the token\"}");
      return;
    }
    deployer_.start(token);
  } else if (server_->hasArg("account")) {
    deployer_.chooseAccount(server_->arg("account"));
  } else if (server_->hasArg("subdomain")) {
    String subdomain = server_->arg("subdomain");
    subdomain.toLowerCase();
    if (!isValidWorkersLabel(subdomain)) {
      sendJson(400, "{\"error\":\"Use letters, numbers and dashes\"}");
      return;
    }
    deployer_.chooseSubdomain(subdomain);
  } else if (server_->hasArg("worker")) {
    String workerName = server_->arg("worker");
    workerName.toLowerCase();
    if (!isValidWorkersLabel(workerName)) {
      sendJson(400, "{\"error\":\"Use letters, numbers and dashes\"}");
      return;
    }
    deployer_.chooseWorker(workerName);
  } else if (server_->hasArg("retry")) {
    deployer_.retry();
  } else {
    deployer_.forget();
  }

  sendJson(200, "{}");
}

void SetupApi::handleRequestNewCode() {
  lastCodeRequestMs_ = millis();
  tunnel_.requestEnrollmentCode();
  sendJson(200, "{}");
}

void SetupApi::adoptCompletedDeploy() {
  if (deployer_.state() != RelayDeployer::State::Done || !settings_.relayHost().isEmpty()) {
    return;
  }

  settings_.saveRelay(deployer_.deployedHost(), deployer_.boardToken());
  deployer_.forget();
  tunnel_.requestRelayReset();
  if (startTunnel_) {
    startTunnel_();
  }
}

void SetupApi::syncRelayEnrollment() {
  if (!settings_.isAnywhereMode() || settings_.relayHost().isEmpty()) {
    return;
  }

  const Tunnel::SetupState state = tunnel_.setupState();
  if (settings_.needsRelayReset() && state.resetConfirmed) {
    settings_.markRelayReset();
  }

  if (!settings_.isSetupComplete() && !state.enrolledPasskey.isEmpty()) {
    enrolledPasskeyName_ = state.enrolledPasskey;
    completeSetup();
  }
}

void SetupApi::completeSetup() {
  settings_.markSetupComplete();
  wifi_.finishSetup();
  restartAtMs_ = millis() + RESTART_DELAY_MS;
}

void SetupApi::sendJson(int statusCode, const String &jsonBody) {
  server_->sendHeader(F("X-Frame-Options"), F("DENY"));
  server_->sendHeader(F("Content-Security-Policy"), F("frame-ancestors 'none'"));
  server_->sendHeader(F("X-Content-Type-Options"), F("nosniff"));
  server_->sendHeader(F("Referrer-Policy"), F("no-referrer"));
  server_->sendHeader(F("Cache-Control"), F("no-store"));
  server_->send(statusCode, F("application/json"), jsonBody);
}

bool SetupApi::isValidWorkersLabel(const String &label) {
  if (label.isEmpty() || label.length() > 63 || label[0] == '-' ||
      label[label.length() - 1] == '-') {
    return false;
  }

  for (char ch : label) {
    if (!isalnum(static_cast<unsigned char>(ch)) && ch != '-') {
      return false;
    }
  }
  return true;
}

bool SetupApi::isValidApiToken(const String &token) {
  if (token.length() < 20 || token.length() > 200) {
    return false;
  }

  for (char ch : token) {
    if (!isalnum(static_cast<unsigned char>(ch)) && ch != '_' && ch != '-') {
      return false;
    }
  }
  return true;
}
