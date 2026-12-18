#include "RelayDeployer.h"
#include "../core/Platform.h"
#include "../core/TlsBundle.h"

void RelayDeployer::start(const String &apiToken) {
  if (state_ == State::Running) {
    return;
  }

  apiToken_ = apiToken;
  accountId_ = "";
  subdomain_ = "";
  requestedSubdomain_ = "";
  workerName_ = "";
  workerError_ = "";
  accounts_.clear();
  workers_.clear();
  scheduleRun();
}

void RelayDeployer::chooseAccount(const String &accountId) {
  if (state_ != State::NeedAccount) {
    return;
  }
  bool valid = false;
  for (const auto &account : accounts_) {
    if (account.id == accountId) {
      valid = true;
      break;
    }
  }
  if (!valid) {
    return;
  }
  accountId_ = accountId;
  scheduleRun();
}

void RelayDeployer::chooseSubdomain(const String &subdomain) {
  if (state_ != State::NeedSubdomain) {
    return;
  }
  requestedSubdomain_ = subdomain;
  scheduleRun();
}

void RelayDeployer::chooseWorker(const String &workerName) {
  if (state_ != State::NeedWorker) {
    return;
  }
  workerName_ = workerName;
  workerError_ = "";
  scheduleRun();
}

void RelayDeployer::retry() {
  if (state_ == State::Failed && !apiToken_.isEmpty()) {
    scheduleRun();
  }
}

void RelayDeployer::forget() {
  if (state_ == State::Running) {
    return;
  }

  apiToken_ = "";
  boardToken_ = "";
  pendingBoardToken_ = "";
  error_ = "";
  workerName_ = "";
  workerError_ = "";
  accounts_.clear();
  workers_.clear();
  phase_ = Phase::None;
  state_ = State::Idle;
  TlsBundle::releaseTrustAnchors();
}

void RelayDeployer::scheduleRun() {
  state_ = State::Running;
  step_ = StepCheck;
  if (accountId_.isEmpty()) {
    phase_ = Phase::ResolveAccount;
  } else if (subdomain_.isEmpty()) {
    phase_ = Phase::ResolveSubdomain;
  } else {
    phase_ = Phase::ResolveWorker;
  }
  nextStepAtMs_ = millis() + STEP_DEFER_MS;
}

void RelayDeployer::loop(bool readyForTls) {
  if (state_ != State::Running || !readyForTls) {
    return;
  }
  if (static_cast<long>(millis() - nextStepAtMs_) < 0) {
    return;
  }

  CloudflareClient client(apiToken_);
  switch (phase_) {
    case Phase::ResolveAccount:
      runAccountStep(client);
      break;
    case Phase::ResolveSubdomain:
      runSubdomainStep(client);
      break;
    case Phase::ResolveWorker:
      runWorkerStep(client);
      break;
    case Phase::UploadWorker:
      runUploadStep(client);
      break;
    case Phase::EnableSubdomain:
      runEnableStep(client);
      break;
    case Phase::None:
      break;
  }
}

void RelayDeployer::runAccountStep(CloudflareClient &client) {
  std::vector<Account> found;
  CloudflareClient::Reply reply = client.get("/accounts?per_page=50", [&](Json::StreamParser &parser) {
    return parser.forEachArrayElement([&]() {
      String id;
      String name;
      const bool ok = parser.forEachObjectField([&](const String &key) {
        if (key == "id") return parser.readString(id, 64);
        if (key == "name") return parser.readString(name, 80);
        return false;
      });
      if (ok && !id.isEmpty() && found.size() < 20) {
        found.push_back({id, name.isEmpty() ? id : name});
      }
      return ok;
    });
  });

  if (reply.errorCode == 6003) {
    failWith("That isn't an API token. Paste the token shown after Create Token.");
    return;
  }
  if (reply.errorCode == 9109 || reply.errorCode == 1000) {
    failWith("Cloudflare doesn't know this token. Copy it again or make a new one.");
    return;
  }
  if (reply.status == 401 || reply.status == 403) {
    failWith(TOKEN_PERMISSION_ERROR);
    return;
  }
  if (!reply.isOk()) {
    failWith(reply.describeError());
    return;
  }

  if (found.empty()) {
    failWith("This token can't see any Cloudflare account.");
    return;
  }
  if (found.size() == 1) {
    accountId_ = found[0].id;
    phase_ = Phase::ResolveSubdomain;
    nextStepAtMs_ = millis() + STEP_DEFER_MS;
    return;
  }

  accounts_ = std::move(found);
  phase_ = Phase::None;
  state_ = State::NeedAccount;
}

void RelayDeployer::runSubdomainStep(CloudflareClient &client) {
  const String path = "/accounts/" + accountId_ + "/workers/subdomain";
  String existing;
  CloudflareClient::Reply reply = client.get(path, [&](Json::StreamParser &parser) {
    return parser.forEachObjectField([&](const String &key) {
      return key == "subdomain" ? parser.readString(existing, 64) : false;
    });
  });

  if (reply.isOk() && !existing.isEmpty()) {
    subdomain_ = existing;
    phase_ = Phase::ResolveWorker;
    nextStepAtMs_ = millis() + STEP_DEFER_MS;
    return;
  }
  if (reply.status == 401 || reply.status == 403) {
    failWith(TOKEN_PERMISSION_ERROR);
    return;
  }

  if (requestedSubdomain_.isEmpty()) {
    phase_ = Phase::None;
    state_ = State::NeedSubdomain;
    return;
  }

  reply = client.sendJson("PUT", path, "{\"subdomain\":\"" + requestedSubdomain_ + "\"}");
  if (!reply.isOk()) {
    failWith(reply.describeError());
    return;
  }

  subdomain_ = requestedSubdomain_;
  phase_ = Phase::ResolveWorker;
  nextStepAtMs_ = millis() + STEP_DEFER_MS;
}

void RelayDeployer::runWorkerStep(CloudflareClient &client) {
  if (workerName_.isEmpty()) {
    promptForWorker(client, "");
    return;
  }

  const String settingsPath = "/accounts/" + accountId_ + "/workers/scripts/" + workerName_ + "/settings";
  bool owned = false;
  CloudflareClient::Reply reply = client.get(settingsPath, [&](Json::StreamParser &parser) {
    owned = parseWorkerOwnership(parser, nullptr, nullptr);
    return true;
  });

  if (reply.status == 404 || (reply.isOk() && owned)) {
    step_ = StepUpload;
    phase_ = Phase::UploadWorker;
    nextStepAtMs_ = millis() + STEP_DEFER_MS;
    return;
  }
  if (reply.status == 401 || reply.status == 403) {
    failWith(TOKEN_PERMISSION_ERROR);
    return;
  }
  if (!reply.isOk()) {
    failWith(reply.describeError());
    return;
  }

  promptForWorker(client, workerName_ + " is another Worker in this account. Pick a new name.");
}

void RelayDeployer::promptForWorker(CloudflareClient &client, const String &errorMessage) {
  std::vector<Worker> ownedWorkers;
  client.get("/accounts/" + accountId_ + "/workers/scripts", [&](Json::StreamParser &parser) {
    return parser.forEachArrayElement([&]() {
      String id;
      String modified;
      const bool owned = parseWorkerOwnership(parser, &id, &modified);
      if (owned && !id.isEmpty() && ownedWorkers.size() < 20) {
        ownedWorkers.push_back({id, modified});
      }
      return true;
    });
  });

  workers_ = std::move(ownedWorkers);
  workerName_ = "";
  workerError_ = errorMessage;
  phase_ = Phase::None;
  state_ = State::NeedWorker;
}

void RelayDeployer::runUploadStep(CloudflareClient &client) {
  const String scriptPath = "/accounts/" + accountId_ + "/workers/scripts/" + workerName_;
  client.sendJson("DELETE", scriptPath + "?force=true", "");

  pendingBoardToken_ = generateRandomHex(32);
  CloudflareClient::Reply reply = client.uploadWorkerScript(
      scriptPath, buildUploadMetadata(pendingBoardToken_), "/relay.js", "relay.js");
  if (!reply.isOk()) {
    failWith(reply.status == 403 ? TOKEN_PERMISSION_ERROR : reply.describeError());
    return;
  }

  step_ = StepEnable;
  phase_ = Phase::EnableSubdomain;
  nextStepAtMs_ = millis() + STEP_DEFER_MS;
}

void RelayDeployer::runEnableStep(CloudflareClient &client) {
  const String scriptPath = "/accounts/" + accountId_ + "/workers/scripts/" + workerName_;
  CloudflareClient::Reply reply =
      client.sendJson("POST", scriptPath + "/subdomain", "{\"enabled\":true,\"previews_enabled\":false}");
  if (!reply.isOk()) {
    failWith(reply.describeError());
    return;
  }

  boardToken_ = pendingBoardToken_;
  pendingBoardToken_ = "";
  deployedHost_ = workerName_ + "." + subdomain_ + ".workers.dev";
  phase_ = Phase::None;
  state_ = State::Done;
}

void RelayDeployer::failWith(const String &reason) {
  error_ = reason;
  phase_ = Phase::None;
  state_ = State::Failed;
}

bool RelayDeployer::parseWorkerOwnership(Json::StreamParser &parser, String *outId,
                                         String *outModified) {
  bool owned = false;
  parser.forEachObjectField([&](const String &key) -> bool {
    if (key == "id" && outId) {
      return parser.readString(*outId, 64);
    }
    if (key == "modified_on" && outModified) {
      return parser.readString(*outModified, 40);
    }
    if (key == "tags") {
      return parser.forEachArrayElement([&]() {
        String tag;
        if (parser.readString(tag, 32)) {
          if (tag == WORKER_TAG) {
            owned = true;
          }
          return true;
        }
        return false;
      });
    }
    if (key == "named_handlers") {
      return parser.forEachArrayElement([&]() {
        return parser.forEachObjectField([&](const String &fieldKey) {
          if (fieldKey == "name") {
            String name;
            if (parser.readString(name, 32)) {
              if (name == "Relay") {
                owned = true;
              }
              return true;
            }
          }
          return false;
        });
      });
    }
    if (key == "bindings") {
      return parser.forEachArrayElement([&]() {
        return parser.forEachObjectField([&](const String &fieldKey) {
          if (fieldKey == "class_name") {
            String className;
            if (parser.readString(className, 32)) {
              if (className == "Relay") {
                owned = true;
              }
              return true;
            }
          }
          return false;
        });
      });
    }
    return false;
  });
  return owned;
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

String RelayDeployer::generateRandomHex(size_t byteCount) {
  String hex;
  hex.reserve(byteCount * 2);
  while (byteCount--) {
    char pair[3];
    snprintf(pair, sizeof(pair), "%02x", static_cast<uint8_t>(Platform::randomWord()));
    hex += pair;
  }
  return hex;
}
