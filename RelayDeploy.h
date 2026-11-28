#pragma once
#include <Arduino.h>
#include <esp_random.h>
#include <atomic>
#include <mutex>
#include <vector>
#include "Cloudflare.h"

// Deploys the relay (data/relay.js, built from relay/) to the owner's Cloudflare account, as a
// Worker on their workers.dev address. The owner picks the Worker: one tiny-kvm made before, or a
// new name. Runs in its own task; the setup page polls it. The API token lives in RAM only until
// setup moves on.
class RelayDeploy {
 public:
  enum class State : uint8_t { Idle, Running, NeedAccount, NeedSubdomain, NeedWorker, Failed, Done };
  enum Step : uint8_t { CHECK, UPLOAD, ENABLE };  // the last step, "Connect tiny-kvm", is the tunnel's
  struct Account {
    String id, name;
  };
  struct Worker {
    String name, modified;  // modified: ISO time from Cloudflare
  };

  void start(const String &token) {
    if (state_ == State::Running) return;
    {
      std::lock_guard<std::mutex> hold(lock_);
      token_ = token;
      accountId_ = subdomain_ = wantSubdomain_ = worker_ = workerError_ = "";
      accounts_.clear();
      workers_.clear();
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

  // A Worker this account may use: one tiny-kvm made, or a free name. Checked in the task.
  void chooseWorker(const String &name) {
    if (state_ != State::NeedWorker) return;
    lock_.lock();
    worker_ = name;
    workerError_ = "";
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
    token_ = boardToken_ = error_ = worker_ = workerError_ = "";
    accounts_.clear();
    workers_.clear();
    state_ = State::Idle;
  }

  State state() const { return state_; }
  uint8_t step() const { return step_; }

  // The rest is read from the loop task while the deploy runs, so copies under the lock.
  String error() { return copy(error_); }
  String host() { return copy(host_); }
  String boardToken() { return copy(boardToken_); }
  String subdomain() { return copy(subdomain_); }
  String workerError() { return copy(workerError_); }
  std::vector<Account> accounts() {
    std::lock_guard<std::mutex> hold(lock_);
    return accounts_;
  }
  std::vector<Worker> workers() {
    std::lock_guard<std::mutex> hold(lock_);
    return workers_;
  }

 private:
  static constexpr const char *TAG = "tiny-kvm";
  static constexpr const char *TOKEN_ERROR = "This token can't edit Workers. Make one with the Open button.";

  std::atomic<State> state_{State::Idle};
  std::atomic<uint8_t> step_{CHECK};
  std::mutex lock_;
  String token_, accountId_, subdomain_, wantSubdomain_, worker_, workerError_, host_, boardToken_, error_;
  std::vector<Account> accounts_;
  std::vector<Worker> workers_;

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
    if (!pickWorker(cf)) return;
    String name = copy(worker_);
    String script = "/accounts/" + copy(accountId_) + "/workers/scripts/" + name;

    // A fresh Worker each time: deleting the old one also deletes its passkeys.
    step_ = UPLOAD;
    cf.send("DELETE", script + "?force=true", "");
    String token = randomHex(32);
    Cloudflare::Reply r = cf.uploadScript(script, metadata(token), "/relay.js", "relay.js");
    if (!r.ok()) return (void)fail(r.status == 403 ? TOKEN_ERROR : r.error());

    step_ = ENABLE;
    r = cf.send("POST", script + "/subdomain", "{\"enabled\":true,\"previews_enabled\":false}");
    if (!r.ok()) return (void)fail(r.error());
    std::lock_guard<std::mutex> hold(lock_);
    boardToken_ = token;
    host_ = name + "." + subdomain_ + ".workers.dev";
    state_ = State::Done;
  }

  // Without a name yet, list the Workers tiny-kvm made and ask. With one, make sure it is free
  // or ours: another Worker of the owner's is never replaced.
  bool pickWorker(Cloudflare &cf) {
    String name = copy(worker_);
    if (name.isEmpty()) return askWorker(cf, "");
    Cloudflare::Reply r = cf.get("/accounts/" + copy(accountId_) + "/workers/scripts/" + name + "/settings");
    if (r.status == 404) return true;
    if (r.status == 401 || r.status == 403) return fail(TOKEN_ERROR);
    if (!r.ok()) return fail(r.error());
    if (madeByUs(r.result())) return true;
    return askWorker(cf, name + " is another Worker in this account. Pick a new name.");
  }

  bool askWorker(Cloudflare &cf, const String &error) {
    std::vector<Worker> found;
    Cloudflare::Reply r = cf.get("/accounts/" + copy(accountId_) + "/workers/scripts");
    cJSON *item;
    cJSON_ArrayForEach(item, r.result()) {
      const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(item, "id"));
      const char *modified = cJSON_GetStringValue(cJSON_GetObjectItem(item, "modified_on"));
      if (name && madeByUs(item)) found.push_back({name, modified ? modified : ""});
    }
    std::lock_guard<std::mutex> hold(lock_);
    workers_ = found;
    worker_ = "";
    workerError_ = error;
    state_ = State::NeedWorker;
    return false;
  }

  // tiny-kvm tags its uploads; older ones are known by the Relay Durable Object class. Works on a
  // Worker from the list and on a Worker's settings.
  static bool madeByUs(cJSON *worker) {
    cJSON *item;
    cJSON_ArrayForEach(item, cJSON_GetObjectItem(worker, "tags")) {
      if (cJSON_IsString(item) && strcmp(item->valuestring, TAG) == 0) return true;
    }
    cJSON_ArrayForEach(item, cJSON_GetObjectItem(worker, "named_handlers")) {
      const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(item, "name"));
      if (name && strcmp(name, "Relay") == 0) return true;
    }
    cJSON_ArrayForEach(item, cJSON_GetObjectItem(worker, "bindings")) {
      const char *cls = cJSON_GetStringValue(cJSON_GetObjectItem(item, "class_name"));
      if (cls && strcmp(cls, "Relay") == 0) return true;
    }
    return false;
  }

  // One account is used as is; with several, the owner picks one.
  bool findAccount(Cloudflare &cf) {
    Cloudflare::Reply r = cf.get("/accounts?per_page=50");
    if (r.errorCode() == 6003) return fail("That isn't an API token. Paste the token shown after Create Token.");
    if (r.errorCode() == 9109 || r.errorCode() == 1000) return fail("Cloudflare doesn't know this token. Copy it again or make a new one.");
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
    return "{\"main_module\":\"relay.js\",\"compatibility_date\":\"2026-11-01\",\"tags\":[\"tiny-kvm\"],"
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
