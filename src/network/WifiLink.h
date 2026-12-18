#pragma once
#include <Arduino.h>
#include <DNSServer.h>
#include <time.h>
#include <vector>
#include "../core/Platform.h"
#include "../core/Settings.h"

// Manages Wi-Fi station connectivity, the setup captive-portal hotspot, mDNS, NTP clock sync
// (required by BearSSL certificate validation), radio power management, and the status LED.
class WifiLink {
 public:
  struct NetworkInfo {
    String ssid;
    int32_t rssi;
    bool isEncrypted;
  };

  enum class JoinState { Idle, Joining, Joined, Failed };

  WifiLink(Settings &settings, const char *hostname, const char *hotspotSsid, int ledPin);

  void begin(bool advertiseHttp);
  void loop();

  void setTerminalActive(bool active);
  void finishSetup();

  bool isHotspotUp() const { return hotspotUp_; }
  bool isOnline() const { return WiFi.status() == WL_CONNECTED; }
  bool isClockSynced() const { return time(nullptr) > 1700000000L; }
  String ipAddress() const { return isOnline() ? WiFi.localIP().toString() : ""; }
  const char *hostname() const { return hostname_; }

  void startScan();
  bool isScanning();
  const std::vector<NetworkInfo> &scanResults();

  void joinNetwork(const String &ssid, const String &password);
  JoinState joinState() const { return joinState_; }
  const String &joiningSsid() const { return joinSsid_; }
  const String &joinError() const { return joinError_; }

 private:
  static constexpr unsigned long JOIN_DELAY_MS = 300;
  static constexpr unsigned long JOIN_TIMEOUT_MS = 15000;
  static constexpr unsigned long RECONNECT_INTERVAL_MS = 10000;
  static constexpr unsigned long POWER_TUNE_INTERVAL_MS = 10000;
  static constexpr unsigned long HOTSPOT_SHUTDOWN_DELAY_MS = 8000;
  static constexpr int RSSI_FULL_POWER_THRESHOLD = -72;
  static constexpr int RSSI_LOW_POWER_THRESHOLD = -65;
  static constexpr size_t MAX_SCAN_RESULTS = 24;

  void connectSavedNetwork();
  void startHotspot();
  void stopHotspotWhenDue();
  void restartMdns();
  void syncClockIfOnline();
  void startPendingJoin();
  void trackJoinProgress();
  void handleJoinSucceeded();
  void handleJoinFailed(bool timedOut);
  bool isAuthFailure() const;
  bool isNetworkNotFound() const;
  void tuneTransmitPower();
  void reconnectIfNeeded();
  void updateStatusLed();
  void collectScanResults();
  void upsertScanResult(const NetworkInfo &network);

  Settings &settings_;
  const char *hostname_;
  const char *hotspotSsid_;
  int ledPin_;
  DNSServer dnsServer_;
#if defined(ESP8266)
  WiFiEventHandler disconnectHandler_;
#endif

  bool hotspotUp_ = false;
  bool advertiseHttp_ = true;
  bool terminalActive_ = true;
  bool fullTransmitPower_ = true;
  bool ntpStarted_ = false;
  unsigned long lastReconnectMs_ = 0;
  unsigned long stopHotspotAtMs_ = 0;
  unsigned long lastPowerCheckMs_ = 0;

  std::vector<NetworkInfo> scanResults_;

  JoinState joinState_ = JoinState::Idle;
  String joinSsid_;
  String joinPassword_;
  String joinError_;
  unsigned long joinScheduledAtMs_ = 0;
  unsigned long joinStartedAtMs_ = 0;
  bool joinDispatched_ = false;
  uint8_t disconnectReason_ = 0;
};
