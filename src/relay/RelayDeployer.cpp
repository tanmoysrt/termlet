#include "RelayDeployer.h"
#include <esp_random.h>

void RelayDeployer::start(const String &apiToken) {
  if (state_ == State::Running) {
    return;
  }

  {
    std::lock_guard<std::mutex> guard(lock_);
    apiToken_ = apiToken;
    accountId_ = "";
    subdomain_ = "";
    requestedSubdomain_ = "";
    workerName_ = "";
    workerError_ = "";
    accounts_.clear();
    workers_.clear();
  }

  launchTask();
}

void RelayDeployer::chooseAccount(const String &accountId) {
  if (state_ != State::NeedAccount) {
    return;
  }
  {
    std::lock_guard<std::mutex> guard(lock_);
    accountId_ = accountId;
  }
  launchTask();
}

void RelayDeployer::chooseSubdomain(const String &subdomain) {
  if (state_ != State::NeedSubdomain) {
    return;
  }
  {
    std::lock_guard<std::mutex> guard(lock_);
    requestedSubdomain_ = subdomain;
  }
  launchTask();
}

void RelayDeployer::chooseWorker(const String &workerName) {
  if (state_ != State::NeedWorker) {
    return;
  }
  {
    std::lock_guard<std::mutex> guard(lock_);
    workerName_ = workerName;
    workerError_ = "";
  }
  launchTask();
}

void RelayDeployer::retry() {
  if (state_ == State::Failed && !copyField(apiToken_).isEmpty()) {
    launchTask();
  }
}

void RelayDeployer::forget() {
  if (state_ == State::Running) {
    return;
  }

  std::lock_guard<std::mutex> guard(lock_);
  apiToken_ = "";
  boardToken_ = "";
  error_ = "";
  workerName_ = "";
  workerError_ = "";
  accounts_.clear();
  workers_.clear();
  state_ = State::Idle;
}

String RelayDeployer::error() { return copyField(error_); }
String RelayDeployer::deployedHost() { return copyField(deployedHost_); }
String RelayDeployer::boardToken() { return copyField(boardToken_); }
String RelayDeployer::subdomain() { return copyField(subdomain_); }
String RelayDeployer::workerError() { return copyField(workerError_); }

std::vector<RelayDeployer::Account> RelayDeployer::accounts() {
  std::lock_guard<std::mutex> guard(lock_);
  return accounts_;
}

std::vector<RelayDeployer::Worker> RelayDeployer::workers() {
  std::lock_guard<std::mutex> guard(lock_);
  return workers_;
}

void RelayDeployer::launchTask() {
  state_ = State::Running;
  step_ = StepCheck;

  xTaskCreate(
      [](void *context) {
        static_cast<RelayDeployer *>(context)->runDeployment();
        vTaskDelete(nullptr);
      },
      "deploy", DEPLOY_TASK_STACK, this, 1, nullptr);
}

void RelayDeployer::runDeployment() {
  CloudflareClient client(copyField(apiToken_));

  if (copyField(accountId_).isEmpty() && !resolveAccount(client)) {
    return;
  }
  if (copyField(subdomain_).isEmpty() && !resolveSubdomain(client)) {
    return;
  }
  if (!resolveWorker(client)) {
    return;
  }

  const String worker = copyField(workerName_);
  const String scriptPath = "/accounts/" + copyField(accountId_) + "/workers/scripts/" + worker;

  // Deleting first ensures any prior Durable Object storage (old passkeys) is wiped cleanly.
  step_ = StepUpload;
  client.sendJson("DELETE", scriptPath + "?force=true", "");

  const String token = generateRandomHex(32);
  CloudflareClient::Reply reply =
      client.uploadWorkerScript(scriptPath, buildUploadMetadata(token), "/relay.js", "relay.js");
  if (!reply.isOk()) {
    failWith(reply.status == 403 ? TOKEN_PERMISSION_ERROR : reply.errorMessage());
    return;
  }

  step_ = StepEnable;
  reply = client.sendJson("POST", scriptPath + "/subdomain",
                          "{\"enabled\":true,\"previews_enabled\":false}");
  if (!reply.isOk()) {
    failWith(reply.errorMessage());
    return;
  }

  std::lock_guard<std::mutex> guard(lock_);
  boardToken_ = token;
  deployedHost_ = worker + "." + subdomain_ + ".workers.dev";
  state_ = State::Done;
}

bool RelayDeployer::resolveAccount(CloudflareClient &client) {
  CloudflareClient::Reply reply = client.get("/accounts?per_page=50");
  const int code = reply.errorCode();
  if (code == 6003) {
    return failWith("That isn't an API token. Paste the token shown after Create Token.");
  }
  if (code == 9109 || code == 1000) {
    return failWith("Cloudflare doesn't know this token. Copy it again or make a new one.");
  }
  if (reply.status == 401 || reply.status == 403) {
    return failWith(TOKEN_PERMISSION_ERROR);
  }
  if (!reply.isOk()) {
    return failWith(reply.errorMessage());
  }

  std::vector<Account> found;
  cJSON *item = nullptr;
  cJSON_ArrayForEach(item, reply.result()) {
    const char *id = cJSON_GetStringValue(cJSON_GetObjectItem(item, "id"));
    const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(item, "name"));
    if (id) {
      found.push_back({id, name ? name : id});
    }
  }

  if (found.empty()) {
    return failWith("This token can't see any Cloudflare account.");
  }

  std::lock_guard<std::mutex> guard(lock_);
  if (found.size() == 1) {
    accountId_ = found[0].id;
    return true;
  }

  accounts_ = std::move(found);
  state_ = State::NeedAccount;
  return false;
}

bool RelayDeployer::resolveSubdomain(CloudflareClient &client) {
  const String path = "/accounts/" + copyField(accountId_) + "/workers/subdomain";
  CloudflareClient::Reply reply = client.get(path);

  if (reply.isOk()) {
    const char *existing = cJSON_GetStringValue(cJSON_GetObjectItem(reply.result(), "subdomain"));
    if (existing) {
      return setField(subdomain_, existing);
    }
  }

  if (reply.status == 401 || reply.status == 403) {
    return failWith(TOKEN_PERMISSION_ERROR);
  }

  const String desired = copyField(requestedSubdomain_);
  if (desired.isEmpty()) {
    state_ = State::NeedSubdomain;
    return false;
  }

  reply = client.sendJson("PUT", path, "{\"subdomain\":\"" + desired + "\"}");
  if (!reply.isOk()) {
    return failWith(reply.errorMessage());
  }
  return setField(subdomain_, desired);
}

bool RelayDeployer::resolveWorker(CloudflareClient &client) {
  const String name = copyField(workerName_);
  if (name.isEmpty()) {
    return promptForWorker(client, "");
  }

  const String settingsPath =
      "/accounts/" + copyField(accountId_) + "/workers/scripts/" + name + "/settings";
  CloudflareClient::Reply reply = client.get(settingsPath);

  if (reply.status == 404) {
    return true;
  }
  if (reply.status == 401 || reply.status == 403) {
    return failWith(TOKEN_PERMISSION_ERROR);
  }
  if (!reply.isOk()) {
    return failWith(reply.errorMessage());
  }
  if (isOwnedWorker(reply.result())) {
    return true;
  }

  return promptForWorker(client, name + " is another Worker in this account. Pick a new name.");
}

bool RelayDeployer::promptForWorker(CloudflareClient &client, const String &errorMessage) {
  std::vector<Worker> ownedWorkers;
  CloudflareClient::Reply reply = client.get("/accounts/" + copyField(accountId_) + "/workers/scripts");

  cJSON *item = nullptr;
  cJSON_ArrayForEach(item, reply.result()) {
    const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(item, "id"));
    const char *modified = cJSON_GetStringValue(cJSON_GetObjectItem(item, "modified_on"));
    if (name && isOwnedWorker(item)) {
      ownedWorkers.push_back({name, modified ? modified : ""});
    }
  }

  std::lock_guard<std::mutex> guard(lock_);
  workers_ = std::move(ownedWorkers);
  workerName_ = "";
  workerError_ = errorMessage;
  state_ = State::NeedWorker;
  return false;
}

// Recognizes Workers created by termlet via the "termlet" tag or the "Relay" Durable Object class.
bool RelayDeployer::isOwnedWorker(cJSON *workerJson) {
  cJSON *item = nullptr;
  cJSON_ArrayForEach(item, cJSON_GetObjectItem(workerJson, "tags")) {
    if (cJSON_IsString(item) && strcmp(item->valuestring, WORKER_TAG) == 0) {
      return true;
    }
  }
  cJSON_ArrayForEach(item, cJSON_GetObjectItem(workerJson, "named_handlers")) {
    const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(item, "name"));
    if (name && strcmp(name, "Relay") == 0) {
      return true;
    }
  }
  cJSON_ArrayForEach(item, cJSON_GetObjectItem(workerJson, "bindings")) {
    const char *className = cJSON_GetStringValue(cJSON_GetObjectItem(item, "class_name"));
    if (className && strcmp(className, "Relay") == 0) {
      return true;
    }
  }
  return false;
}

String RelayDeployer::buildUploadMetadata(const String &boardToken) {
  return "{\"main_module\":\"relay.js\","
         "\"compatibility_date\":\"2026-11-01\","
         "\"tags\":[\"termlet\"],"
         "\"bindings\":["
         "{\"type\":\"durable_object_namespace\",\"name\":\"RELAY\",\"class_name\":\"Relay\"},"
         "{\"type\":\"secret_text\",\"name\":\"BOARD_TOKEN\",\"text\":\"" +
         boardToken +
         "\"}],"
         "\"migrations\":{\"new_tag\":\"v1\",\"new_sqlite_classes\":[\"Relay\"]}}";
}

bool RelayDeployer::failWith(const String &reason) {
  std::lock_guard<std::mutex> guard(lock_);
  error_ = reason;
  state_ = State::Failed;
  return false;
}

bool RelayDeployer::setField(String &field, const String &value) {
  std::lock_guard<std::mutex> guard(lock_);
  field = value;
  return true;
}

String RelayDeployer::copyField(const String &field) {
  std::lock_guard<std::mutex> guard(lock_);
  return field;
}

String RelayDeployer::generateRandomHex(size_t byteCount) {
  String hex;
  hex.reserve(byteCount * 2);
  while (byteCount--) {
    char pair[3];
    snprintf(pair, sizeof(pair), "%02x", static_cast<uint8_t>(esp_random()));
    hex += pair;
  }
  return hex;
}
