#pragma once
#include <Arduino.h>
#include <atomic>
#include <mutex>
#include <vector>
#include "CloudflareClient.h"

// Deploys data/relay.js to the owner's Cloudflare account as a Worker with a Durable Object.
// Runs asynchronously in a dedicated FreeRTOS task while SetupApi polls state and feeds user
// choices (account, subdomain, Worker name). The API token is kept in RAM only and cleared by forget().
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

  State state() const { return state_; }
  uint8_t step() const { return step_; }

  String error();
  String deployedHost();
  String boardToken();
  String subdomain();
  String workerError();
  std::vector<Account> accounts();
  std::vector<Worker> workers();

 private:
  static constexpr const char *WORKER_TAG = "termlet";
  static constexpr const char *TOKEN_PERMISSION_ERROR =
      "This token can't edit Workers. Make one with the Open button.";
  static constexpr uint32_t DEPLOY_TASK_STACK = 10240;

  void launchTask();
  void runDeployment();
  bool resolveAccount(CloudflareClient &client);
  bool resolveSubdomain(CloudflareClient &client);
  bool resolveWorker(CloudflareClient &client);
  bool promptForWorker(CloudflareClient &client, const String &errorMessage);
  bool failWith(const String &reason);
  bool setField(String &field, const String &value);
  String copyField(const String &field);

  static bool isOwnedWorker(cJSON *workerJson);
  static String buildUploadMetadata(const String &boardToken);
  static String generateRandomHex(size_t byteCount);

  std::atomic<State> state_{State::Idle};
  std::atomic<uint8_t> step_{StepCheck};
  std::mutex lock_;

  String apiToken_;
  String accountId_;
  String subdomain_;
  String requestedSubdomain_;
  String workerName_;
  String workerError_;
  String deployedHost_;
  String boardToken_;
  String error_;
  std::vector<Account> accounts_;
  std::vector<Worker> workers_;
};
