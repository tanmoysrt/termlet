#include <WiFi.h>
#include <WebServer.h>
#include "Auth.h"
#include "WifiLink.h"
#include "SerialBridge.h"
#include "WebUi.h"
#include "Tunnel.h"

const char *HOSTNAME = "tiny-kvm";
const char *HOTSPOT = "tiny-kvm-1.0";
const int LED_PIN = 2;
const unsigned long TARGET_BAUD = 115200;

WebServer server(80);
WifiLink net(HOSTNAME, HOTSPOT, LED_PIN);
Auth auth;
WebUi web(server, net, auth);
SerialBridge bridge(81);
Tunnel tunnel;

// Serial is the target's console: never log to it.
void setup() {
  auth.begin();
  net.begin();
  bridge.onControl([](const String &msg) { return web.control(msg); });
  bridge.requireCookie([](const String &cookies) { return auth.signedIn(cookies); });
  bridge.onOutput([](const uint8_t *data, size_t len) { tunnel.feed(data, len); });
  bridge.begin(TARGET_BAUD);
  web.showRemote([] { return tunnel.online(); });
  web.begin();
  tunnel.begin({
      [](const String &msg) { return web.control(msg); },
      [](const String &cookies) { return auth.signedIn(cookies); },
      [](uint8_t *out, size_t cap) { return bridge.history(out, cap); },
      [](const uint8_t *data, size_t len) { bridge.write(data, len); },
  });
}

void loop() {
  net.loop();
  web.loop();
  bridge.setEnabled(!net.hotspotUp());  // never expose the console on the open hotspot
  bridge.loop();
  tunnel.setReady(WiFi.status() == WL_CONNECTED && !net.hotspotUp());
}
