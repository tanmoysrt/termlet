#pragma once
#include <WebServer.h>
#include <esp_random.h>
#include <functional>
#include "Auth.h"
#include "RelayDeploy.h"
#include "Settings.h"
#include "Tunnel.h"
#include "WifiLink.h"
#include "Json.h"

// The setup steps, for data/setup.html. The board decides the step from what is saved, so a
// reload or a reboot picks up where setup was:
//   wifi -> mode -> password                                   (home network only)
//                -> cloudflare [account|subdomain] worker -> deploy -> passkey   (from anywhere)
//   -> done
// The first browser to open setup holds it; another one can take over after 5 idle minutes.
class SetupApi {
 public:
  SetupApi(Settings &settings, WifiLink &net, Auth &auth, RelayDeploy &deploy, Tunnel &tunnel)
      : settings_(settings), net_(net), auth_(auth), deploy_(deploy), tunnel_(tunnel) {}

  // startTunnel: connect to the relay saved in settings.
  void begin(WebServer &server, std::function<void()> startTunnel) {
    server_ = &server;
    startTunnel_ = startTunnel;
    server.on("/api/setup", HTTP_GET, [this] { sendStatus(); });
    server.on("/api/setup/mode", HTTP_POST, [this] { if (holder()) setMode(); });
    server.on("/api/setup/password", HTTP_POST, [this] { if (holder()) setPassword(); });
    server.on("/api/setup/cloudflare", HTTP_POST, [this] { if (holder()) cloudflare(); });
    server.on("/api/setup/code", HTTP_POST, [this] { if (holder()) newCode(); });
    if (settings_.relayNew) tunnel_.askReset();
  }

  void loop() {
    takeDeploy();
    followRelay();
    if (restartAt_ && (long)(millis() - restartAt_) >= 0) ESP.restart();
  }

  // Whether this request comes from the browser that holds setup.
  bool holds() {
    String c = server_->header("Cookie");
    int at = c.indexOf("termlet_setup=");
    if (claim_.isEmpty() || at < 0 || c.substring(at + 14, at + 14 + claim_.length()) != claim_) return false;
    seen_ = millis();
    return true;
  }

 private:
  static constexpr unsigned long CLAIM_IDLE_MS = 5 * 60000;
  static constexpr unsigned long RESTART_AFTER_MS = 10000;

  Settings &settings_;
  WifiLink &net_;
  Auth &auth_;
  RelayDeploy &deploy_;
  Tunnel &tunnel_;
  WebServer *server_ = nullptr;
  std::function<void()> startTunnel_;
  String claim_, passkey_;
  unsigned long seen_ = 0, askedCode_ = 0, restartAt_ = 0;

  bool holder() {
    if (holds()) return true;
    reply(409, "{\"error\":\"Setup is open on another device\"}");
    return false;
  }

  // GET /api/setup also hands out the claim when nobody holds it.
  void sendStatus() {
    if (!holds()) {
      if (!claim_.isEmpty() && millis() - seen_ < CLAIM_IDLE_MS) return reply(200, "{\"step\":\"busy\"}");
      claim_ = String(esp_random(), HEX) + String(esp_random(), HEX) + String(esp_random(), HEX);
      seen_ = millis();
      server_->sendHeader("Set-Cookie", "termlet_setup=" + claim_ + "; Path=/; HttpOnly; SameSite=Strict");
    }
    String step = currentStep();
    String out = "{\"step\":\"" + step + "\",\"ssid\":" + Json::str(settings_.ssid) + ",\"ip\":" + Json::str(net_.ip()) +
                 ",\"host\":" + Json::str(String(net_.host()) + ".local");
    if (settings_.anywhere()) out += ",\"relay\":" + Json::str(relayHost());
    if (step == "account") out += ",\"accounts\":" + accounts();
    if (step == "worker") out += workers();
    if (step == "deploy") out += ",\"progress\":" + progress();
    if (step == "passkey") out += code();
    if (step == "done") out += ",\"passkey\":" + Json::str(passkey_);
    reply(200, out + "}");
  }

  String currentStep() {
    if (settings_.done) return "done";
    if (settings_.ssid.isEmpty() || !net_.online()) return "wifi";
    if (settings_.mode == Settings::Mode::Unset) return "mode";
    if (settings_.mode == Settings::Mode::Home) return "password";
    if (!settings_.relayHost.isEmpty()) return tunnel_.online() ? "passkey" : "deploy";
    switch (deploy_.state()) {
      case RelayDeploy::State::Idle: return "cloudflare";
      case RelayDeploy::State::NeedAccount: return "account";
      case RelayDeploy::State::NeedSubdomain: return "subdomain";
      case RelayDeploy::State::NeedWorker: return "worker";
      default: return "deploy";
    }
  }

  String relayHost() { return settings_.relayHost.isEmpty() ? deploy_.host() : settings_.relayHost; }

  // Four rows: check the token, upload, turn on the address, connect. Each is done, busy, fail or todo.
  String progress() {
    static const char *STATES[] = {"done", "busy", "fail", "todo"};
    int at = settings_.relayHost.isEmpty() ? deploy_.step() : 3;
    bool failed = settings_.relayHost.isEmpty() && deploy_.state() == RelayDeploy::State::Failed;
    String out = "{\"rows\":[";
    for (int i = 0; i < 4; i++) out += String(i ? "," : "") + "\"" + STATES[i < at ? 0 : i > at ? 3 : failed ? 2 : 1] + "\"";
    return out + "],\"error\":" + Json::str(failed ? deploy_.error() : "") + "}";
  }

  String accounts() {
    String out = "[";
    for (const auto &a : deploy_.accounts()) out += String(out.length() > 1 ? "," : "") + "{\"id\":" + Json::str(a.id) + ",\"name\":" + Json::str(a.name) + "}";
    return out + "]";
  }

  // The termlet Workers in the account, and why the last name was refused.
  String workers() {
    String out = ",\"sub\":" + Json::str(deploy_.subdomain()) + ",\"error\":" + Json::str(deploy_.workerError()) + ",\"workers\":[";
    bool first = true;
    for (const auto &w : deploy_.workers()) {
      out += String(first ? "" : ",") + "{\"name\":" + Json::str(w.name) + ",\"modified\":" + Json::str(w.modified) + "}";
      first = false;
    }
    return out + "]";
  }

  // The code for "Add a passkey", and how long it lasts. Asks the relay when there is none.
  String code() {
    Tunnel::Setup s = tunnel_.setup();
    long left = s.code.isEmpty() ? 0 : (long)(s.until - millis()) / 1000;
    if (left <= 0 && millis() - askedCode_ > 5000) {
      askedCode_ = millis();
      tunnel_.askCode();
    }
    return ",\"code\":" + Json::str(left > 0 ? s.code : "") + ",\"ttl\":" + String(max(left, 0L));
  }

  void setMode() {
    String m = server_->arg("mode");
    if (m != "home" && m != "anywhere" && m != "") return reply(400, "{\"error\":\"Bad mode\"}");
    deploy_.forget();
    settings_.saveMode(m == "home" ? Settings::Mode::Home : m == "anywhere" ? Settings::Mode::Anywhere : Settings::Mode::Unset);
    reply(200, "{}");
  }

  void setPassword() {
    String pass = server_->arg("pass");
    if (settings_.mode != Settings::Mode::Home) return reply(409, "{\"error\":\"Pick home network first\"}");
    if (pass.length() < 8 || pass.length() > 64) return reply(400, "{\"error\":\"Use at least 8 characters\"}");
    auth_.setPassword(pass);
    finish();
    reply(200, "{}");
  }

  // One of: token, account, subdomain, worker, retry, forget.
  void cloudflare() {
    if (server_->hasArg("token")) {
      String token = server_->arg("token");
      token.trim();
      if (!validToken(token)) return reply(400, "{\"error\":\"Paste only the token\"}");
      deploy_.start(token);
    } else if (server_->hasArg("account")) {
      deploy_.chooseAccount(server_->arg("account"));
    } else if (server_->hasArg("subdomain")) {
      String name = server_->arg("subdomain");
      name.toLowerCase();
      if (!validName(name)) return reply(400, "{\"error\":\"Use letters, numbers and dashes\"}");
      deploy_.chooseSubdomain(name);
    } else if (server_->hasArg("worker")) {
      String name = server_->arg("worker");
      name.toLowerCase();
      if (!validName(name)) return reply(400, "{\"error\":\"Use letters, numbers and dashes\"}");
      deploy_.chooseWorker(name);
    } else if (server_->hasArg("retry")) {
      deploy_.retry();
    } else {
      deploy_.forget();
    }
    reply(200, "{}");
  }

  void newCode() {
    askedCode_ = millis();
    tunnel_.askCode();
    reply(200, "{}");
  }

  // The deploy worked: keep the relay, drop the API token, connect.
  void takeDeploy() {
    if (deploy_.state() != RelayDeploy::State::Done || !settings_.relayHost.isEmpty()) return;
    settings_.saveRelay(deploy_.host(), deploy_.boardToken());
    deploy_.forget();
    tunnel_.askReset();
    startTunnel_();
  }

  void followRelay() {
    if (!settings_.anywhere() || settings_.relayHost.isEmpty()) return;
    Tunnel::Setup s = tunnel_.setup();
    if (settings_.relayNew && s.reset) settings_.relayReset();
    if (!settings_.done && !s.passkey.isEmpty()) {
      passkey_ = s.passkey;
      finish();
    }
  }

  // Setup is done: the page shows it, then the board restarts with only one way in open.
  void finish() {
    settings_.finish();
    net_.finishSetup();
    restartAt_ = millis() + RESTART_AFTER_MS;
  }

  // A workers.dev label: a subdomain or a Worker name.
  static bool validName(const String &s) {
    if (s.isEmpty() || s.length() > 63 || s[0] == '-' || s[s.length() - 1] == '-') return false;
    for (char c : s)
      if (!isalnum(c) && c != '-') return false;
    return true;
  }

  // Cloudflare API tokens: letters, digits, _ and -. A space or other text makes Cloudflare
  // answer "Invalid request headers".
  static bool validToken(const String &s) {
    if (s.length() < 20 || s.length() > 200) return false;
    for (char c : s)
      if (!isalnum(c) && c != '_' && c != '-') return false;
    return true;
  }

  void reply(int code, const String &body) {
    server_->sendHeader("Cache-Control", "no-store");
    server_->send(code, "application/json", body);
  }
};
