#include <WiFi.h>
#include "Settings.h"
#include "Auth.h"
#include "WifiLink.h"
#include "SerialBridge.h"
#include "Lan.h"
#include "Target.h"
#include "WebUi.h"
#include "Tunnel.h"
#include "RelayDeploy.h"
#include "SetupApi.h"
#include "ResetButton.h"

const char *HOSTNAME = "termlet";
const char *HOTSPOT = "termlet-1.0";
const int LED_PIN = 2;
const int RESET_PIN = 0;
const unsigned long TARGET_BAUD = 115200;
const uint16_t TERMINAL_PORT = 81;

Settings settings;
Auth auth;
WifiLink net(settings, HOSTNAME, HOTSPOT, LED_PIN);
SerialBridge bridge;
Target target;
Lan lan;
WebUi web(settings, net, auth, target, lan);
Tunnel tunnel;
RelayDeploy deploy;
SetupApi setupApi(settings, net, auth, deploy, tunnel);
ResetButton button(RESET_PIN);

// One way in at a time:
//   setup     hotspot + LAN web page, guarded by the setup claim; the relay only while adding a passkey
//   home      LAN web page with a password, terminals on port 81
//   anywhere  the relay only; the web page listens on loopback for the tunnel
// Serial is the target's console: never log to it.
void setup() {
  setCpuFrequencyMhz(160);  // cooler than 240; TLS and the terminal keep up fine
  settings.begin();
  auth.begin();
  button.begin(showReset);
  bool anywhere = settings.done && settings.anywhere();
  bool home = settings.done && !settings.anywhere();
  net.begin(!anywhere);
  bridge.begin(TARGET_BAUD);
  bridge.onOutput([](const uint8_t *data, size_t len) { tunnel.feed(data, len); });
  bridge.onMessage([](const String &msg) { target.message(msg); });
  target.begin([](const uint8_t *data, size_t len) { bridge.write(data, len); });

  if (!settings.done) {
    web.begin(false, [] { return setupApi.holds(); });
    setupApi.begin(web.server(), startTunnel);
  } else if (home) {
    web.begin(false, [] { return auth.signedIn(web.server().header("Cookie")); });
    bridge.serve(TERMINAL_PORT, [](const String &msg) { return web.control(msg); },
                 [](const String &cookies) { return auth.signedIn(cookies); });
    web.onSignOutAll([] { bridge.dropClients(); });
  } else {
    web.begin(true, [] { return true; });
  }
  web.start();
  if (settings.anywhere() && !settings.relayHost.isEmpty()) startTunnel();
}

// The BOOT reset in the terminals: one line, redrawn each second.
//   termlet: hold BOOT to reset  [######....]  4 s
void showReset(int left) {
  String line = "\r\x1b[2K\x1b[1;33mtermlet:\x1b[0m ";
  if (left < 0) line += "reset cancelled\r\n";
  else if (left == 0) line += "reset. Restarting into setup: join the " + String(HOTSPOT) + " Wi-Fi\r\n";
  else {
    String bar;
    for (int i = 10; i > 0; i--) bar += i > left ? '#' : '.';
    line = (left == 10 ? "\r\n" : "") + line + "hold BOOT to reset  [" + bar + "]  " + String(left) + " s";
  }
  bridge.notice(line);
}

void startTunnel() {
  tunnel.start(settings.relayHost, settings.relayToken, {
      [](const String &msg) { return web.control(msg); },
      [](size_t from, uint8_t *out, size_t cap) { return bridge.readHistory(from, out, cap); },
      [](const uint8_t *data, size_t len) { bridge.write(data, len); },
  });
}

void loop() {
  net.loop();
  web.loop();
  bridge.loop();
  if (!settings.done) setupApi.loop();
  tunnel.setReady(net.online());
  net.setBusy(bridge.clients() > 0 || tunnel.terminals() > 0);
  if (button.held()) {
    settings.resetSetup();
    delay(500);  // let the last line reach the terminals
    ESP.restart();
  }
  delay(1);  // let the idle task sleep the core; Serial buffers 4 KB meanwhile
}
