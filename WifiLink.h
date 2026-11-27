#pragma once
#include <WiFi.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <vector>
#include <algorithm>

// Joins the saved Wi-Fi network. A board with no saved network is in setup mode: it opens a
// hotspot where a phone picks one. Once a network is saved the board keeps retrying it and
// never goes back to setup on its own.
class WifiLink {
 public:
  struct Found {
    String ssid;
    int32_t rssi;
    bool lock;
  };
  enum class Join { Idle, Joining, Joined, Failed };

  WifiLink(const char *host, const char *apSsid, int ledPin) : host_(host), apSsid_(apSsid), led_(ledPin) {}

  void begin() {
    pinMode(led_, OUTPUT);
    WiFi.persistent(false);  // credentials live in our own NVS namespace
    WiFi.onEvent([this](WiFiEvent_t, WiFiEventInfo_t info) { reason_ = info.wifi_sta_disconnected.reason; },
                  ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
    loadSaved();
    setup_ = ssid_.isEmpty();
    WiFi.mode(setup_ ? WIFI_AP_STA : WIFI_STA);
    WiFi.setHostname(host_);
    WiFi.setSleep(false);  // modem sleep adds ~100 ms to every keystroke
    if (setup_) startHotspot();
    else connectSaved();
    startMdns();
  }

  void loop() {
    startPendingJoin();
    trackJoin();
    keepConnected();
    stopHotspotWhenDue();
    blink();
  }

  bool inSetup() const { return setup_; }
  bool hotspotUp() const { return apUp_; }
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
  static const unsigned long JOIN_MS = 15000;
  static const unsigned long RETRY_MS = 10000;
  static const unsigned long HOTSPOT_AFTER_JOIN_MS = 30000;

  const char *host_, *apSsid_;
  int led_;
  Preferences prefs_;
  DNSServer dns_;
  String ssid_, pass_;
  bool setup_ = false, apUp_ = false;
  unsigned long lastRetry_ = 0, stopHotspotAt_ = 0;

  std::vector<Found> found_;

  Join state_ = Join::Idle;
  String joinSsid_, joinPass_, failReason_;
  unsigned long joinAt_ = 0, joinStart_ = 0;
  bool begun_ = false;
  volatile uint8_t reason_ = 0;

  void loadSaved() {
    prefs_.begin("tiny-kvm", true);
    ssid_ = prefs_.getString("ssid", "");
    pass_ = prefs_.getString("pass", "");
    prefs_.end();
  }

  void save(const String &ssid, const String &pass) {
    prefs_.begin("tiny-kvm", false);
    prefs_.putString("ssid", ssid);
    prefs_.putString("pass", pass);
    prefs_.end();
  }

  void connectSaved() {
    WiFi.setAutoReconnect(true);
    WiFi.begin(ssid_.c_str(), pass_.isEmpty() ? nullptr : pass_.c_str());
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
    MDNS.addService("http", "tcp", 80);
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
    save(joinSsid_, joinPass_);
    ssid_ = joinSsid_;
    pass_ = joinPass_;
    state_ = Join::Joined;
    setup_ = false;
    WiFi.setAutoReconnect(true);
    startMdns();
    if (apUp_) stopHotspotAt_ = millis() + HOTSPOT_AFTER_JOIN_MS;  // time for the setup page to show the result
  }

  // A failed join from setup stays in setup; one from the console goes back to the saved network.
  void failed(bool timedOut) {
    failReason_ = wrongPassword() ? "Wrong password" : timedOut ? "Could not connect" : "Network not found";
    state_ = Join::Failed;
    WiFi.disconnect();
    if (!setup_) connectSaved();
  }

  bool wrongPassword() const {
    return reason_ == WIFI_REASON_AUTH_FAIL || reason_ == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
           reason_ == WIFI_REASON_HANDSHAKE_TIMEOUT || reason_ == WIFI_REASON_AUTH_EXPIRE;
  }

  bool notFound() const {
    return reason_ == WIFI_REASON_NO_AP_FOUND || reason_ == WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY;
  }

  void keepConnected() {
    if (setup_ || state_ == Join::Joining || WiFi.status() == WL_CONNECTED) return;
    if (millis() - lastRetry_ < RETRY_MS) return;
    lastRetry_ = millis();
    WiFi.reconnect();
  }

  // Solid: online. Slow blink: setup hotspot. Fast blink: looking for the saved network.
  void blink() {
    bool on = WiFi.status() == WL_CONNECTED;
    if (setup_) on = (millis() / 500) % 2;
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
