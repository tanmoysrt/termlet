#pragma once
#include <Arduino.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#include <vector>
#include "../core/Settings.h"

// Manages Wi-Fi station connectivity, the setup captive-portal hotspot, mDNS announcements,
// adaptive radio power management, and the status LED. Main loop task only.
class WifiLink {
 public:
  struct NetworkInfo {
    String ssid;
    int32_t rssi;
    bool isEncrypted;
  };

  enum class JoinState { Idle, Joining, Joined, Failed };

  WifiLink(Settings &settings, const char *hostname, const char *hotspotSsid, int ledPin);

  // advertiseHttp: register _http._tcp over mDNS (disabled when the server is loopback-only).
  void begin(bool advertiseHttp);
  void loop();

  // Keeps the radio awake while a terminal is open; otherwise uses max modem sleep to stay cool.
  void setTerminalActive(bool active);

  // Schedules the setup hotspot to shut down shortly after the UI shows completion.
  void finishSetup();

  bool isHotspotUp() const { return hotspotUp_; }
  bool isOnline() const { return WiFi.status() == WL_CONNECTED; }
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

  void connectSavedNetwork();
  void startHotspot();
  void stopHotspotWhenDue();
  void restartMdns();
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

  bool hotspotUp_ = false;
  bool advertiseHttp_ = true;
  bool terminalActive_ = true;
  bool fullTransmitPower_ = true;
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
  volatile uint8_t disconnectReason_ = 0;
};
