#pragma once
#include <Preferences.h>

// What tiny-kvm keeps across reboots, in the NVS namespace "tiny-kvm". The password hash is
// kept there too, by Auth. Setup is done only when every step worked: Wi-Fi, the way in, and
// its first sign-in. Change these only from the loop task.
class Settings {
 public:
  enum class Mode : uint8_t { Unset, Home, Anywhere };

  String ssid, pass;
  Mode mode = Mode::Unset;
  bool done = false;
  String relayHost, relayToken;
  bool relayNew = false;  // deployed just now: the relay must forget passkeys from an earlier setup
  String wolMac, wolLabel;  // Wake-on-LAN: off when wolMac is empty

  void begin() {
    prefs_.begin(NS, true);
    ssid = prefs_.getString("ssid", "");
    pass = prefs_.getString("pass", "");
    mode = (Mode)prefs_.getUChar("mode", 0);
    done = prefs_.getBool("done", false);
    relayHost = prefs_.getString("relay_host", "");
    relayToken = prefs_.getString("relay_token", "");
    relayNew = prefs_.getBool("relay_new", false);
    wolMac = prefs_.getString("wol_mac", "");
    wolLabel = prefs_.getString("wol_label", "");
    prefs_.end();
  }

  bool anywhere() const { return mode == Mode::Anywhere; }

  void saveWifi(const String &s, const String &p) {
    write([&] { prefs_.putString("ssid", ssid = s); prefs_.putString("pass", pass = p); });
  }

  void saveMode(Mode m) {
    write([&] { prefs_.putUChar("mode", (uint8_t)(mode = m)); });
  }

  void saveRelay(const String &host, const String &token) {
    write([&] {
      prefs_.putString("relay_host", relayHost = host);
      prefs_.putString("relay_token", relayToken = token);
      prefs_.putBool("relay_new", relayNew = true);
    });
  }

  void saveWake(const String &mac, const String &label) {
    write([&] {
      prefs_.putString("wol_mac", wolMac = mac);
      prefs_.putString("wol_label", wolLabel = label);
    });
  }

  void relayReset() {
    write([&] { prefs_.putBool("relay_new", relayNew = false); });
  }

  void finish() {
    write([&] { prefs_.putBool("done", done = true); });
  }

  // Back to setup. Wi-Fi stays, so setup starts at "How will you reach tiny-kvm?".
  void resetSetup() {
    write([&] {
      for (const char *key : {"mode", "done", "relay_host", "relay_token", "relay_new", "salt", "hash"}) prefs_.remove(key);
    });
  }

 private:
  static constexpr const char *NS = "tiny-kvm";
  Preferences prefs_;

  template <typename F>
  void write(F change) {
    prefs_.begin(NS, false);
    change();
    prefs_.end();
  }
};
