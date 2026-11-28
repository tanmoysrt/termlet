#pragma once
#include <Arduino.h>
#include <esp_random.h>
#include <atomic>
#include <mutex>
#include <vector>
#include "Cloudflare.h"

// Deploys the relay (data/relay.js, built from relay/) to the owner's Cloudflare account, as the
// Worker "tiny-kvm" on their workers.dev address. Runs in its own task; the setup page polls it.
// The API token lives in RAM only until setup moves on.
class RelayDeploy {
 public:
  enum class State : uint8_t { Idle, Running, NeedAccount, NeedSubdomain, Failed, Done };
  enum Step : uint8_t { CHECK, UPLOAD, ENABLE };  // the last step, "Connect tiny-kvm", is the tunnel's
  struct Account {
    String id, name;
  };

  void start(const String &token) {
    if (state_ == State::Running) return;
    {
      std::lock_guard<std::mutex> hold(lock_);
      token_ = token;
      accountId_ = subdomain_ = wantSubdomain_ = "";
      accounts_.clear();
    }
    launch();
  }

  void chooseAccount(const String &id) {
    if (state_ != State::NeedAccount) return;
    lock_.lock();
    accountId_ = id;
    lock_.unlock();
    launch();
  }

  void chooseSubdomain(const String &name) {
    if (state_ != State::NeedSubdomain) return;
    lock_.lock();
    wantSubdomain_ = name;
    lock_.unlock();
    launch();
  }

  void retry() {
    if (state_ == State::Failed && !copy(token_).isEmpty()) launch();
  }

  // Back to the token field. Also drops the token.
  void forget() {
    if (state_ == State::Running) return;
    std::lock_guard<std::mutex> hold(lock_);
    token_ = boardToken_ = error_ = "";
    accounts_.clear();
    state_ = State::Idle;
  }

  State state() const { return state_; }
  uint8_t step() const { return step_; }

  // The rest is read from the loop task while the deploy runs, so copies under the lock.
  String error() { return copy(error_); }
  String host() { return copy(host_); }
  String boardToken() { return copy(boardToken_); }
  std::vector<Account> accounts() {
    std::lock_guard<std::mutex> hold(lock_);
    return accounts_;
  }

 private:
  static constexpr const char *SCRIPT = "tiny-kvm";
  static constexpr const char *TOKEN_ERROR = "This token can't edit Workers. Use the Edit Cloudflare Workers template.";

  std::atomic<State> state_{State::Idle};
  std::atomic<uint8_t> step_{CHECK};
  std::mutex lock_;
  String token_, accountId_, subdomain_, wantSubdomain_, host_, boardToken_, error_;
  std::vector<Account> accounts_;

  void launch() {
    state_ = State::Running;
    step_ = CHECK;
    xTaskCreate([](void *self) {
      static_cast<RelayDeploy *>(self)->run();
      vTaskDelete(nullptr);
    }, "deploy", 10240, this, 1, nullptr);
  }

  void run() {
    Cloudflare cf(copy(token_));
    if (copy(accountId_).isEmpty() && !findAccount(cf)) return;
    if (copy(subdomain_).isEmpty() && !findSubdomain(cf)) return;
    String account = "/accounts/" + copy(accountId_) + "/workers/scripts/" + SCRIPT;

    // A fresh Worker each time: deleting the old one also deletes its passkeys.
    step_ = UPLOAD;
    cf.send("DELETE", account + "?force=true", "");
    String token = randomHex(32);
    Cloudflare::Reply r = cf.uploadScript(account, metadata(token), "/relay.js", "relay.js");
    if (!r.ok()) return (void)fail(r.status == 403 ? TOKEN_ERROR : r.error());

    step_ = ENABLE;
    r = cf.send("POST", account + "/subdomain", "{\"enabled\":true,\"previews_enabled\":false}");
    if (!r.ok()) return (void)fail(r.error());
    std::lock_guard<std::mutex> hold(lock_);
    boardToken_ = token;
    host_ = String(SCRIPT) + "." + subdomain_ + ".workers.dev";
    state_ = State::Done;
  }

  // One account is used as is; with several, the owner picks one.
  bool findAccount(Cloudflare &cf) {
    Cloudflare::Reply r = cf.get("/accounts?per_page=50");
    if (r.status == 401 || r.status == 403) return fail(TOKEN_ERROR);
    if (!r.ok()) return fail(r.error());
    std::vector<Account> found;
    cJSON *item;
    cJSON_ArrayForEach(item, r.result()) {
      const char *id = cJSON_GetStringValue(cJSON_GetObjectItem(item, "id"));
      const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(item, "name"));
      if (id) found.push_back({id, name ? name : id});
    }
    if (found.empty()) return fail("This token can't see any Cloudflare account.");
    std::lock_guard<std::mutex> hold(lock_);
    if (found.size() == 1) {
      accountId_ = found[0].id;
      return true;
    }
    accounts_ = found;
    state_ = State::NeedAccount;
    return false;
  }

  // An account that never used Workers has no workers.dev address: the owner names one.
  bool findSubdomain(Cloudflare &cf) {
    String path = "/accounts/" + copy(accountId_) + "/workers/subdomain";
    Cloudflare::Reply r = cf.get(path);
    if (r.ok()) {
      const char *sub = cJSON_GetStringValue(cJSON_GetObjectItem(r.result(), "subdomain"));
      if (sub) return set(subdomain_, sub);
    }
    if (r.status == 401 || r.status == 403) return fail(TOKEN_ERROR);
    String want = copy(wantSubdomain_);
    if (want.isEmpty()) {
      state_ = State::NeedSubdomain;
      return false;
    }
    r = cf.send("PUT", path, "{\"subdomain\":\"" + want + "\"}");
    if (!r.ok()) return fail(r.error());
    return set(subdomain_, want);
  }

  static String metadata(const String &token) {
    return "{\"main_module\":\"relay.js\",\"compatibility_date\":\"2026-11-01\","
           "\"bindings\":[{\"type\":\"durable_object_namespace\",\"name\":\"RELAY\",\"class_name\":\"Relay\"},"
           "{\"type\":\"secret_text\",\"name\":\"BOARD_TOKEN\",\"text\":\"" + token + "\"}],"
           "\"migrations\":{\"new_tag\":\"v1\",\"new_sqlite_classes\":[\"Relay\"]}}";
  }

  bool fail(const String &why) {
    std::lock_guard<std::mutex> hold(lock_);
    error_ = why;
    state_ = State::Failed;
    return false;
  }

  bool set(String &field, const String &value) {
    std::lock_guard<std::mutex> hold(lock_);
    field = value;
    return true;
  }

  String copy(const String &field) {
    std::lock_guard<std::mutex> hold(lock_);
    return field;
  }

  static String randomHex(size_t bytes) {
    String out;
    while (bytes--) {
      char hex[3];
      snprintf(hex, sizeof(hex), "%02x", (uint8_t)esp_random());
      out += hex;
    }
    return out;
  }
};
