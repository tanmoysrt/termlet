#include "src/console/SerialBridge.h"
#include "src/console/Target.h"
#include "src/core/Config.h"
#include "src/core/Platform.h"
#include "src/core/ResetButton.h"
#include "src/core/Settings.h"
#include "src/core/Storage.h"
#include "src/network/LanScanner.h"
#include "src/network/WifiLink.h"
#include "src/relay/RelayDeployer.h"
#include "src/relay/Tunnel.h"
#include "src/web/Auth.h"
#include "src/web/SetupApi.h"
#include "src/web/WebUi.h"

Storage storage;
Settings settings(storage);
Auth auth(storage);
WifiLink wifi(settings, Config::HOSTNAME, Config::HOTSPOT_SSID, Config::LED_PIN);
SerialBridge serialBridge;
Target target;
LanScanner lanScanner;
WebUi webUi(settings, wifi, auth, target, lanScanner);
Tunnel tunnel;
RelayDeployer relayDeployer;
SetupApi setupApi(settings, wifi, auth, relayDeployer, tunnel);
ResetButton resetButton(Config::RESET_PIN);

void renderResetProgress(int secondsRemaining) {
  String line = "\r\x1b[2K\x1b[1;33mtermlet:\x1b[0m ";

  if (secondsRemaining < 0) {
    line += "reset cancelled\r\n";
  } else if (secondsRemaining == 0) {
    line += "reset. Restarting into setup: join the " + String(Config::HOTSPOT_SSID) + " Wi-Fi\r\n";
  } else {
    String progressBar;
    for (int step = 10; step > 0; step--) {
      progressBar += step > secondsRemaining ? '#' : '.';
    }
    const String prefix = secondsRemaining == 10 ? "\r\n" : "";
    line = prefix + line + "hold " + String(Config::RESET_BUTTON_LABEL) + " to reset  [" +
           progressBar + "]  " + String(secondsRemaining) + " s";
  }

  serialBridge.broadcastNotice(line);
}

void startRelayTunnel() {
  tunnel.start(
      settings.relayHost(), settings.relayToken(),
      {
          [](const String &message) { return webUi.handleControlMessage(message); },
          [](size_t offset, uint8_t *out, size_t capacity) {
            return serialBridge.readHistory(offset, out, capacity);
          },
          [](const uint8_t *data, size_t length) { serialBridge.write(data, length); },
          [](const String &method, const String &path, const String &query,
             const String &ifNoneMatch, const String &body) {
            WebUi::TunnelHttpResponse prepared =
                webUi.prepareTunnelHttp({method, path, query, ifNoneMatch, body});
            return Tunnel::HttpResponse{prepared.head, prepared.file};
          },
      });
}

// Exactly one access path is active at a time:
//   - setup:    hotspot + LAN HTTP protected by the setup claim cookie
//   - home:     LAN HTTP + port 81 WebSocket protected by the password session
//   - anywhere: outbound Cloudflare WSS tunnel; HTTP handled in-process (no port 80 server)
// UART0 is wired to the target's console: never log debug output to Serial.
void setup() {
  settings.begin();
  auth.begin();
  resetButton.begin(renderResetProgress);

  const bool isAnywhereMode = settings.isSetupComplete() && settings.isAnywhereMode();
  const bool isHomeMode = settings.isSetupComplete() && !settings.isAnywhereMode();

  wifi.begin(!isAnywhereMode);
  serialBridge.begin(Config::TARGET_BAUD_RATE,
                     settings.isSetupComplete() ? Config::SERIAL_RX_BUFFER_BYTES
                                                : Config::SERIAL_RX_SETUP_BYTES);
  serialBridge.onOutput([](const uint8_t *data, size_t length) { tunnel.feedOutput(data, length); });
  serialBridge.onMessage([](const String &message) { target.handleMessage(message); });
  target.begin([](const uint8_t *data, size_t length) { serialBridge.write(data, length); });

  if (!settings.isSetupComplete()) {
    webUi.begin(false, [] { return setupApi.holdsSetupClaim(); });
    setupApi.begin(webUi.server(), startRelayTunnel);
  } else if (isHomeMode) {
    webUi.begin(false, [] { return auth.isSignedIn(webUi.server().header("Cookie")); });
    serialBridge.serveLocalTerminals(
        Config::TERMINAL_WS_PORT,
        [](const String &message) { return webUi.handleControlMessage(message); },
        [](const String &cookies) { return auth.isSignedIn(cookies); },
        [](const String &origin) {
          String lowered = origin;
          lowered.toLowerCase();
          const String mdnsOrigin = "http://" + String(Config::HOSTNAME) + ".local";
          const String ipOrigin = "http://" + wifi.ipAddress();
          return lowered == mdnsOrigin || lowered == ipOrigin || lowered == mdnsOrigin + ":80" ||
                 lowered == ipOrigin + ":80";
        });
    webUi.onSignOutAll([] { serialBridge.dropClients(); });
  } else {
    webUi.begin(true, [] { return true; });
  }

  webUi.start();
  if (settings.isAnywhereMode() && !settings.relayHost().isEmpty()) {
    startRelayTunnel();
  }
}

void loop() {
  wifi.loop();
  lanScanner.loop();
  webUi.loop();
  serialBridge.loop();

  if (!settings.isSetupComplete()) {
    setupApi.loop();
  }

  tunnel.loop(wifi.isOnline(), wifi.isClockSynced());
  wifi.setTerminalActive(serialBridge.localClientCount() > 0 || tunnel.isBusy());

  if (resetButton.pollHeld()) {
    settings.resetSetup();
    delay(500);
    ESP.restart();
  }

  yield();
}
