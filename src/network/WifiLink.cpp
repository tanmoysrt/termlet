#include "WifiLink.h"
#include <algorithm>

WifiLink::WifiLink(Settings &settings, const char *hostname, const char *hotspotSsid, int ledPin)
    : settings_(settings), hostname_(hostname), hotspotSsid_(hotspotSsid), ledPin_(ledPin) {}

void WifiLink::begin(bool advertiseHttp) {
  pinMode(ledPin_, OUTPUT);
  advertiseHttp_ = advertiseHttp;

  // Credentials are persisted in our own NVS namespace by Settings.
  WiFi.persistent(false);
  WiFi.onEvent(
      [this](WiFiEvent_t, WiFiEventInfo_t info) {
        disconnectReason_ = info.wifi_sta_disconnected.reason;
      },
      ARDUINO_EVENT_WIFI_STA_DISCONNECTED);

  WiFi.mode(settings_.isSetupComplete() ? WIFI_STA : WIFI_AP_STA);
  WiFi.setHostname(hostname_);
  WiFi.setSleep(false);

  if (!settings_.isSetupComplete()) {
    startHotspot();
  }
  if (!settings_.wifiSsid().isEmpty()) {
    connectSavedNetwork();
  }
  restartMdns();
}

void WifiLink::loop() {
  startPendingJoin();
  trackJoinProgress();
  reconnectIfNeeded();
  stopHotspotWhenDue();
  tuneTransmitPower();
  updateStatusLed();
}

void WifiLink::setTerminalActive(bool active) {
  if (hotspotUp_ || active == terminalActive_) {
    return;
  }

  terminalActive_ = active;
  // Max modem sleep wakes on every third beacon (~300 ms): low heat, fine for relay heartbeats.
  WiFi.setSleep(active ? WIFI_PS_NONE : WIFI_PS_MAX_MODEM);
}

void WifiLink::finishSetup() {
  if (hotspotUp_) {
    stopHotspotAtMs_ = millis() + HOTSPOT_SHUTDOWN_DELAY_MS;
  }
}

void WifiLink::startScan() {
  if (WiFi.scanComplete() != WIFI_SCAN_RUNNING) {
    WiFi.scanNetworks(true);
  }
}

bool WifiLink::isScanning() {
  collectScanResults();
  return WiFi.scanComplete() == WIFI_SCAN_RUNNING;
}

const std::vector<WifiLink::NetworkInfo> &WifiLink::scanResults() {
  collectScanResults();
  return scanResults_;
}

void WifiLink::joinNetwork(const String &ssid, const String &password) {
  joinSsid_ = ssid;
  joinPassword_ = password;
  joinState_ = JoinState::Joining;
  // Defer switching channels briefly so the HTTP 202 response can flush first.
  joinScheduledAtMs_ = millis() + JOIN_DELAY_MS;
  joinDispatched_ = false;
}

void WifiLink::connectSavedNetwork() {
  WiFi.setAutoReconnect(true);
  const char *password = settings_.wifiPassword().isEmpty() ? nullptr : settings_.wifiPassword().c_str();
  WiFi.begin(settings_.wifiSsid().c_str(), password);
}

void WifiLink::startHotspot() {
  hotspotUp_ = true;
  WiFi.softAP(hotspotSsid_);

  // Answer every DNS query with our own IP so mobile OS captive-portal probes open setup.
  const IPAddress hotspotIp(192, 168, 4, 1);
  const IPAddress subnetMask(255, 255, 255, 0);
  const IPAddress dhcpStart(192, 168, 4, 2);
  WiFi.softAPConfig(hotspotIp, hotspotIp, subnetMask, dhcpStart, hotspotIp);
  dnsServer_.start(53, "*", hotspotIp);

  startScan();
}

void WifiLink::stopHotspotWhenDue() {
  if (!stopHotspotAtMs_ || static_cast<long>(millis() - stopHotspotAtMs_) < 0) {
    return;
  }

  stopHotspotAtMs_ = 0;
  hotspotUp_ = false;
  dnsServer_.stop();
  WiFi.softAPdisconnect(true);
}

void WifiLink::restartMdns() {
  MDNS.end();
  MDNS.begin(hostname_);
  if (advertiseHttp_) {
    MDNS.addService("http", "tcp", 80);
  }
}

void WifiLink::startPendingJoin() {
  if (joinState_ != JoinState::Joining || joinDispatched_) {
    return;
  }
  if (static_cast<long>(millis() - joinScheduledAtMs_) < 0) {
    return;
  }

  joinDispatched_ = true;
  joinStartedAtMs_ = millis();
  disconnectReason_ = 0;

  const char *password = joinPassword_.isEmpty() ? nullptr : joinPassword_.c_str();
  WiFi.begin(joinSsid_.c_str(), password);
}

void WifiLink::trackJoinProgress() {
  if (joinState_ != JoinState::Joining || !joinDispatched_) {
    return;
  }

  if (WiFi.status() == WL_CONNECTED && WiFi.SSID() == joinSsid_) {
    handleJoinSucceeded();
    return;
  }

  const bool timedOut = millis() - joinStartedAtMs_ > JOIN_TIMEOUT_MS;
  if (isAuthFailure() || isNetworkNotFound() || timedOut) {
    handleJoinFailed(timedOut);
  }
}

void WifiLink::handleJoinSucceeded() {
  settings_.saveWifi(joinSsid_, joinPassword_);
  joinState_ = JoinState::Joined;
  WiFi.setAutoReconnect(true);
  restartMdns();
}

void WifiLink::handleJoinFailed(bool timedOut) {
  if (isAuthFailure()) {
    joinError_ = "Wrong password";
  } else if (timedOut) {
    joinError_ = "Could not connect";
  } else {
    joinError_ = "Network not found";
  }

  joinState_ = JoinState::Failed;
  WiFi.disconnect();
  if (!settings_.wifiSsid().isEmpty()) {
    connectSavedNetwork();
  }
}

bool WifiLink::isAuthFailure() const {
  return disconnectReason_ == WIFI_REASON_AUTH_FAIL ||
         disconnectReason_ == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
         disconnectReason_ == WIFI_REASON_HANDSHAKE_TIMEOUT ||
         disconnectReason_ == WIFI_REASON_AUTH_EXPIRE;
}

bool WifiLink::isNetworkNotFound() const {
  return disconnectReason_ == WIFI_REASON_NO_AP_FOUND ||
         disconnectReason_ == WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY;
}

void WifiLink::tuneTransmitPower() {
  if (hotspotUp_ || WiFi.status() != WL_CONNECTED) {
    return;
  }
  if (millis() - lastPowerCheckMs_ < POWER_TUNE_INTERVAL_MS) {
    return;
  }

  lastPowerCheckMs_ = millis();
  const int rssi = WiFi.RSSI();
  // Hysteresis avoids oscillating transmit power when signal hovers near the threshold.
  const bool needFullPower =
      rssi < RSSI_FULL_POWER_THRESHOLD || (fullTransmitPower_ && rssi < RSSI_LOW_POWER_THRESHOLD);

  if (needFullPower == fullTransmitPower_) {
    return;
  }

  fullTransmitPower_ = needFullPower;
  WiFi.setTxPower(needFullPower ? WIFI_POWER_19_5dBm : WIFI_POWER_15dBm);
}

void WifiLink::reconnectIfNeeded() {
  if (settings_.wifiSsid().isEmpty() || joinState_ == JoinState::Joining || WiFi.status() == WL_CONNECTED) {
    return;
  }
  if (millis() - lastReconnectMs_ < RECONNECT_INTERVAL_MS) {
    return;
  }

  lastReconnectMs_ = millis();
  WiFi.reconnect();
}

void WifiLink::updateStatusLed() {
  // Solid: online. Slow blink: setup hotspot. Fast blink: searching for saved Wi-Fi.
  bool ledOn = WiFi.status() == WL_CONNECTED;
  if (hotspotUp_) {
    ledOn = ((millis() / 500) % 2) != 0;
  } else if (!ledOn) {
    ledOn = ((millis() / 125) % 2) != 0;
  }

  digitalWrite(ledPin_, ledOn);
}

void WifiLink::collectScanResults() {
  const int count = WiFi.scanComplete();
  if (count < 0) {
    return;
  }

  scanResults_.clear();
  for (int index = 0; index < count; index++) {
    upsertScanResult({
        WiFi.SSID(index),
        WiFi.RSSI(index),
        WiFi.encryptionType(index) != WIFI_AUTH_OPEN,
    });
  }

  std::sort(scanResults_.begin(), scanResults_.end(),
            [](const NetworkInfo &left, const NetworkInfo &right) { return left.rssi > right.rssi; });
  WiFi.scanDelete();
}

void WifiLink::upsertScanResult(const NetworkInfo &network) {
  if (network.ssid.isEmpty()) {
    return;
  }

  for (auto &existing : scanResults_) {
    if (existing.ssid == network.ssid) {
      existing.rssi = max(existing.rssi, network.rssi);
      return;
    }
  }

  scanResults_.push_back(network);
}
