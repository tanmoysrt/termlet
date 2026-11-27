#include <WiFi.h>
#include <WebServer.h>
#include "Auth.h"
#include "WifiLink.h"
#include "SerialBridge.h"
#include "WebUi.h"

const char *HOSTNAME = "tiny-kvm";
const char *HOTSPOT = "tiny-kvm-1.0";
const int LED_PIN = 2;
const unsigned long TARGET_BAUD = 115200;

WebServer server(80);
WifiLink net(HOSTNAME, HOTSPOT, LED_PIN);
Auth auth;
WebUi web(server, net, auth);
SerialBridge bridge(81);

// Serial is the target's console: never log to it.
void setup() {
  auth.begin();
  net.begin();
  bridge.onControl([](const String &msg) { return web.control(msg); });
  bridge.requireCookie([](const String &cookies) { return auth.signedIn(cookies); });
  bridge.begin(TARGET_BAUD);
  web.begin();
}

void loop() {
  net.loop();
  web.loop();
  bridge.setEnabled(!net.hotspotUp());  // never expose the console on the open hotspot
  bridge.loop();
}
