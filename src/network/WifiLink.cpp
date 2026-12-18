#include "WifiLink.h"
#include <algorithm>
#include "../core/Config.h"

WifiLink::WifiLink(Settings &settings, const char *hostname, const char *hotspotSsid, int ledPin)
    : settings_(settings), hostname_(hostname), hotspotSsid_(hotspotSsid), ledPin_(ledPin) {}

void WifiLink::begin(bool advertiseHttp) {
  pinMode(ledPin_, OUTPUT);
  advertiseHttp_ = advertiseHttp;

  WiFi.persistent(false);
#if defined(ESP8266)
  disconnectHandler_ = WiFi.onStationModeDisconnected(
      [this](const WiFiEventStationModeDisconnected &event) {
        disconnectReason_ = event.reason;
      });
  WiFi.mode(settings_.isSetupComplete() ? WIFI_STA : WIFI_AP_STA);
  WiFi.hostname(hostname_);
  WiFi.setSleepMode(WIFI_NONE_SLEEP);
#else
  WiFi.onEvent(
      [this](WiFiEvent_t, WiFiEventInfo_t info) {
        disconnectReason_ = info.wifi_sta_disconnected.reason;
      },
      ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  WiFi.mode(settings_.isSetupComplete() ? WIFI_STA : WIFI_AP_STA);
  WiFi.setHostname(hostname_);
  WiFi.setSleep(false);
#endif

  if (!settings_.isSetupComplete()) {
    startHotspot();
  }
  if (!settings_.wifiSsid().isEmpty()) {
    connectSavedNetwork();
  }
  restartMdns();
}

void WifiLink::loop() {
  if (hotspotUp_) {
    dnsServer_.processNextRequest();
  }
  if (isOnline()) {
#if defined(ESP8266)
    if (advertiseHttp_) {
      MDNS.update();
    }
#endif
    syncClockIfOnline();
  }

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
#if defined(ESP8266)
  WiFi.setSleepMode(active ? WIFI_NONE_SLEEP : WIFI_MODEM_SLEEP);
#else
  WiFi.setSleep(active ? WIFI_PS_NONE : WIFI_PS_MAX_MODEM);
#endif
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
  joinScheduledAtMs_ = millis() + JOIN_DELAY_MS;
  joinDispatched_ = false;
}

void WifiLink::connectSavedNetwork() {
  WiFi.setAutoReconnect(true);
  const char *password =
      settings_.wifiPassword().isEmpty() ? nullptr : settings_.wifiPassword().c_str();
  WiFi.begin(settings_.wifiSsid().c_str(), password);
}

void WifiLink::startHotspot() {
  hotspotUp_ = true;
  const IPAddress hotspotIp(192, 168, 4, 1);
  const IPAddress subnetMask(255, 255, 255, 0);
#if defined(ESP8266)
  WiFi.softAPConfig(hotspotIp, hotspotIp, subnetMask);
  WiFi.softAP(hotspotSsid_);
#else
  WiFi.softAP(hotspotSsid_);
  const IPAddress dhcpStart(192, 168, 4, 2);
  WiFi.softAPConfig(hotspotIp, hotspotIp, subnetMask, dhcpStart, hotspotIp);
#endif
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
  if (!advertiseHttp_) {
    return;
  }
  MDNS.end();
  if (MDNS.begin(hostname_)) {
    MDNS.addService("http", "tcp", Config::HTTP_PORT);
  }
}

void WifiLink::syncClockIfOnline() {
  if (ntpStarted_) {
    return;
  }
  ntpStarted_ = true;
  configTime(0, 0, "time.cloudflare.com", "pool.ntp.org");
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
  scanResults_.clear();
  scanResults_.shrink_to_fit();
  WiFi.setAutoReconnect(true);
  restartMdns();
  syncClockIfOnline();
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
#if defined(ESP8266)
  return disconnectReason_ == WIFI_DISCONNECT_REASON_AUTH_FAIL ||
         disconnectReason_ == WIFI_DISCONNECT_REASON_4WAY_HANDSHAKE_TIMEOUT ||
         disconnectReason_ == WIFI_DISCONNECT_REASON_HANDSHAKE_TIMEOUT ||
         disconnectReason_ == WIFI_DISCONNECT_REASON_AUTH_EXPIRE;
#else
  return disconnectReason_ == WIFI_REASON_AUTH_FAIL ||
         disconnectReason_ == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
         disconnectReason_ == WIFI_REASON_HANDSHAKE_TIMEOUT ||
         disconnectReason_ == WIFI_REASON_AUTH_EXPIRE;
#endif
}

bool WifiLink::isNetworkNotFound() const {
#if defined(ESP8266)
  return disconnectReason_ == WIFI_DISCONNECT_REASON_NO_AP_FOUND;
#else
  return disconnectReason_ == WIFI_REASON_NO_AP_FOUND ||
         disconnectReason_ == WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY;
#endif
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
  const bool needFullPower =
      rssi < RSSI_FULL_POWER_THRESHOLD || (fullTransmitPower_ && rssi < RSSI_LOW_POWER_THRESHOLD);

  if (needFullPower == fullTransmitPower_) {
    return;
  }

  fullTransmitPower_ = needFullPower;
#if defined(ESP8266)
  WiFi.setOutputPower(needFullPower ? 20.5f : 15.0f);
#else
  WiFi.setTxPower(needFullPower ? WIFI_POWER_19_5dBm : WIFI_POWER_15dBm);
#endif
}

void WifiLink::reconnectIfNeeded() {
  if (settings_.wifiSsid().isEmpty() || joinState_ == JoinState::Joining ||
      WiFi.status() == WL_CONNECTED) {
    return;
  }
  if (millis() - lastReconnectMs_ < RECONNECT_INTERVAL_MS) {
    return;
  }

  lastReconnectMs_ = millis();
  WiFi.reconnect();
}

void WifiLink::updateStatusLed() {
  bool ledOn = WiFi.status() == WL_CONNECTED;
  if (hotspotUp_) {
    ledOn = ((millis() / 500) % 2) != 0;
  } else if (!ledOn) {
    ledOn = ((millis() / 125) % 2) != 0;
  }

  digitalWrite(ledPin_, Config::LED_ACTIVE_LOW ? !ledOn : ledOn);
}

void WifiLink::collectScanResults() {
  const int count = WiFi.scanComplete();
  if (count < 0) {
    return;
  }

  scanResults_.clear();
  for (int index = 0; index < count; index++) {
#if defined(ESP8266)
    const bool encrypted = WiFi.encryptionType(index) != ENC_TYPE_NONE;
#else
    const bool encrypted = WiFi.encryptionType(index) != WIFI_AUTH_OPEN;
#endif
    upsertScanResult({WiFi.SSID(index), WiFi.RSSI(index), encrypted});
  }

  std::sort(scanResults_.begin(), scanResults_.end(),
            [](const NetworkInfo &left, const NetworkInfo &right) { return left.rssi > right.rssi; });
  if (scanResults_.size() > MAX_SCAN_RESULTS) {
    scanResults_.resize(MAX_SCAN_RESULTS);
  }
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
