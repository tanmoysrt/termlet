#pragma once
#include <WiFi.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <vector>
#include <algorithm>
#include "Settings.h"

// Joins the saved Wi-Fi network and keeps retrying it. Until setup is done the board also
// opens a hotspot, where a phone runs setup.
class WifiLink {
 public:
  struct Found {
    String ssid;
    int32_t rssi;
    bool lock;
  };
  enum class Join { Idle, Joining, Joined, Failed };

  WifiLink(Settings &settings, const char *host, const char *apSsid, int ledPin)
      : settings_(settings), host_(host), apSsid_(apSsid), led_(ledPin) {}

  // http: whether to announce the web page over mDNS (not when it only listens on loopback).
  void begin(bool http) {
    pinMode(led_, OUTPUT);
    WiFi.persistent(false);  // credentials live in our own NVS namespace
    WiFi.onEvent([this](WiFiEvent_t, WiFiEventInfo_t info) { reason_ = info.wifi_sta_disconnected.reason; },
                  ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
    http_ = http;
    WiFi.mode(settings_.done ? WIFI_STA : WIFI_AP_STA);
    WiFi.setHostname(host_);
    WiFi.setSleep(false);  // until setBusy: the hotspot can't sleep
    if (!settings_.done) startHotspot();
    if (!settings_.ssid.isEmpty()) connectSaved();
    startMdns();
  }

  // showStatus: false while something else uses the LED.
  void loop(bool showStatus = true) {
    startPendingJoin();
    trackJoin();
    keepConnected();
    stopHotspotWhenDue();
    tunePower();
    if (showStatus) blink();
  }

  // Modem sleep keeps the radio off between beacons: much less heat, but a delay on each
  // keystroke. So the radio stays awake only while a terminal is open. Idle, it wakes for every
  // third beacon (~300 ms), which is plenty for the relay's heartbeat.
  void setBusy(bool busy) {
    if (apUp_ || busy == busy_) return;
    busy_ = busy;
    WiFi.setSleep(busy ? WIFI_PS_NONE : WIFI_PS_MAX_MODEM);
  }

  bool hotspotUp() const { return apUp_; }
  bool online() const { return WiFi.status() == WL_CONNECTED; }
  String ip() const { return online() ? WiFi.localIP().toString() : ""; }

  // Setup finished: the hotspot closes after the setup page has shown it.
  void finishSetup() {
    if (apUp_) stopHotspotAt_ = millis() + HOTSPOT_AFTER_SETUP_MS;
  }
  const char *host() const { return host_; }

  void startScan() {
    if (WiFi.scanComplete() != WIFI_SCAN_RUNNING) WiFi.scanNetworks(true);
  }

  bool scanning() {
    collectScan();
    return WiFi.scanComplete() == WIFI_SCAN_RUNNING;
  }

  const std::vector<Found> &found() {
    collectScan();
    return found_;
  }

  // The join starts a moment later, so the HTTP reply leaves before the radio switches.
  void join(const String &ssid, const String &pass) {
    joinSsid_ = ssid;
    joinPass_ = pass;
    state_ = Join::Joining;
    joinAt_ = millis() + 300;
    begun_ = false;
  }

  Join joinState() const { return state_; }
  const String &joinSsid() const { return joinSsid_; }
  const String &failReason() const { return failReason_; }

 private:
  static constexpr unsigned long JOIN_MS = 15000;
  static constexpr unsigned long RETRY_MS = 10000;
  static constexpr unsigned long POWER_CHECK_MS = 10000;
  static constexpr unsigned long HOTSPOT_AFTER_SETUP_MS = 8000;

  Settings &settings_;
  const char *host_, *apSsid_;
  int led_;
  DNSServer dns_;
  bool apUp_ = false, http_ = true, busy_ = true, full_ = true;
  unsigned long lastRetry_ = 0, stopHotspotAt_ = 0, lastPower_ = 0;

  std::vector<Found> found_;

  Join state_ = Join::Idle;
  String joinSsid_, joinPass_, failReason_;
  unsigned long joinAt_ = 0, joinStart_ = 0;
  bool begun_ = false;
  volatile uint8_t reason_ = 0;

  void connectSaved() {
    WiFi.setAutoReconnect(true);
    WiFi.begin(settings_.ssid.c_str(), settings_.pass.isEmpty() ? nullptr : settings_.pass.c_str());
  }

  // An open hotspot. Our own address is the DNS server and answers every name,
  // so phones send their connectivity check here and show the setup page.
  void startHotspot() {
    apUp_ = true;
    WiFi.softAP(apSsid_);
    IPAddress ip(192, 168, 4, 1);
    WiFi.softAPConfig(ip, ip, IPAddress(255, 255, 255, 0), IPAddress(192, 168, 4, 2), ip);
    dns_.start(53, "*", ip);
    startScan();
  }

  void stopHotspotWhenDue() {
    if (!stopHotspotAt_ || (long)(millis() - stopHotspotAt_) < 0) return;
    stopHotspotAt_ = 0;
    apUp_ = false;
    dns_.stop();
    WiFi.softAPdisconnect(true);
  }

  // Restart so mDNS answers on the network that just came up.
  void startMdns() {
    MDNS.end();
    MDNS.begin(host_);
    if (http_) MDNS.addService("http", "tcp", 80);
  }

  void startPendingJoin() {
    if (state_ != Join::Joining || begun_ || (long)(millis() - joinAt_) < 0) return;
    begun_ = true;
    joinStart_ = millis();
    reason_ = 0;
    WiFi.begin(joinSsid_.c_str(), joinPass_.isEmpty() ? nullptr : joinPass_.c_str());
  }

  void trackJoin() {
    if (state_ != Join::Joining || !begun_) return;
    if (WiFi.status() == WL_CONNECTED && WiFi.SSID() == joinSsid_) return joined();
    bool timedOut = millis() - joinStart_ > JOIN_MS;
    if (wrongPassword() || notFound() || timedOut) failed(timedOut);
  }

  void joined() {
    settings_.saveWifi(joinSsid_, joinPass_);
    state_ = Join::Joined;
    WiFi.setAutoReconnect(true);
    startMdns();
  }

  // A failed join goes back to the saved network, if there is one.
  void failed(bool timedOut) {
    failReason_ = wrongPassword() ? "Wrong password" : timedOut ? "Could not connect" : "Network not found";
    state_ = Join::Failed;
    WiFi.disconnect();
    if (!settings_.ssid.isEmpty()) connectSaved();
  }

  bool wrongPassword() const {
    return reason_ == WIFI_REASON_AUTH_FAIL || reason_ == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
           reason_ == WIFI_REASON_HANDSHAKE_TIMEOUT || reason_ == WIFI_REASON_AUTH_EXPIRE;
  }

  bool notFound() const {
    return reason_ == WIFI_REASON_NO_AP_FOUND || reason_ == WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY;
  }

  // Full power only when the router is far: the radio is the hottest part. The gap between the
  // two thresholds stops it from flipping back and forth.
  void tunePower() {
    if (apUp_ || WiFi.status() != WL_CONNECTED || millis() - lastPower_ < POWER_CHECK_MS) return;
    lastPower_ = millis();
    int rssi = WiFi.RSSI();
    bool full = rssi < -72 || (full_ && rssi < -65);
    if (full == full_) return;  // full_ starts true: the default power
    full_ = full;
    WiFi.setTxPower(full ? WIFI_POWER_19_5dBm : WIFI_POWER_15dBm);
  }

  void keepConnected() {
    if (settings_.ssid.isEmpty() || state_ == Join::Joining || WiFi.status() == WL_CONNECTED) return;
    if (millis() - lastRetry_ < RETRY_MS) return;
    lastRetry_ = millis();
    WiFi.reconnect();
  }

  // Solid: online. Slow blink: setup hotspot. Fast blink: looking for the saved network.
  void blink() {
    bool on = WiFi.status() == WL_CONNECTED;
    if (apUp_) on = (millis() / 500) % 2;
    else if (!on) on = (millis() / 125) % 2;
    digitalWrite(led_, on);
  }

  void collectScan() {
    int n = WiFi.scanComplete();
    if (n < 0) return;
    found_.clear();
    for (int i = 0; i < n; i++) remember({WiFi.SSID(i), WiFi.RSSI(i), WiFi.encryptionType(i) != WIFI_AUTH_OPEN});
    std::sort(found_.begin(), found_.end(), [](const Found &a, const Found &b) { return a.rssi > b.rssi; });
    WiFi.scanDelete();
  }

  void remember(const Found &net) {
    if (net.ssid.isEmpty()) return;
    for (auto &known : found_) {
      if (known.ssid != net.ssid) continue;
      known.rssi = max(known.rssi, net.rssi);
      return;
    }
    found_.push_back(net);
  }
};
