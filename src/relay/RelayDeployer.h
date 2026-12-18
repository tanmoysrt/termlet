#pragma once
#include <Arduino.h>
#include <vector>
#include "CloudflareClient.h"

// Deploys data/relay.js to the owner's Cloudflare account as a Worker with a Durable Object.
// Runs cooperatively one API step per loop() tick so ESP8266WebServer stays responsive to
// /api/setup polls between steps without needing FreeRTOS tasks.
class RelayDeployer {
 public:
  enum class State : uint8_t { Idle, Running, NeedAccount, NeedSubdomain, NeedWorker, Failed, Done };
  enum Step : uint8_t { StepCheck = 0, StepUpload = 1, StepEnable = 2 };

  struct Account {
    String id;
    String name;
  };

  struct Worker {
    String name;
    String modified;
  };

  void start(const String &apiToken);
  void chooseAccount(const String &accountId);
  void chooseSubdomain(const String &subdomain);
  void chooseWorker(const String &workerName);
  void retry();
  void forget();

  void loop(bool readyForTls);

  State state() const { return state_; }
  uint8_t step() const { return step_; }

  const String &error() const { return error_; }
  const String &deployedHost() const { return deployedHost_; }
  const String &boardToken() const { return boardToken_; }
  const String &subdomain() const { return subdomain_; }
  const String &workerError() const { return workerError_; }
  const std::vector<Account> &accounts() const { return accounts_; }
  const std::vector<Worker> &workers() const { return workers_; }

 private:
  enum class Phase : uint8_t {
    None,
    ResolveAccount,
    ResolveSubdomain,
    ResolveWorker,
    UploadWorker,
    EnableSubdomain,
  };

  static constexpr const char *WORKER_TAG = "termlet";
  static constexpr const char *TOKEN_PERMISSION_ERROR =
      "This token can't edit Workers. Make one with the Open button.";
  static constexpr unsigned long STEP_DEFER_MS = 150;

  void scheduleRun();
  void runAccountStep(CloudflareClient &client);
  void runSubdomainStep(CloudflareClient &client);
  void runWorkerStep(CloudflareClient &client);
  void promptForWorker(CloudflareClient &client, const String &errorMessage);
  void runUploadStep(CloudflareClient &client);
  void runEnableStep(CloudflareClient &client);
  void failWith(const String &reason);

  static bool parseWorkerOwnership(Json::StreamParser &parser, String *outId, String *outModified);
  static String buildUploadMetadata(const String &boardToken);
  static String generateRandomHex(size_t byteCount);

  State state_ = State::Idle;
  uint8_t step_ = StepCheck;
  Phase phase_ = Phase::None;
  unsigned long nextStepAtMs_ = 0;

  String apiToken_;
  String accountId_;
  String subdomain_;
  String requestedSubdomain_;
  String workerName_;
  String workerError_;
  String deployedHost_;
  String boardToken_;
  String pendingBoardToken_;
  String error_;
  std::vector<Account> accounts_;
  std::vector<Worker> workers_;
};
