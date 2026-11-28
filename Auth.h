#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include <esp_random.h>
#include <mbedtls/md.h>
#include <mutex>

// One admin password, stored as a salted PBKDF2 hash, and the sessions it opens.
// Sessions live in RAM: a reboot signs everyone out. The tunnel task checks sessions too, so
// the session list is behind a lock.
class Auth {
 public:
  enum class Login { Ok, Wrong, Locked };

  void begin() {
    prefs_.begin("tiny-kvm", true);
    hasPassword_ = prefs_.getBytes("salt", salt_, sizeof(salt_)) == sizeof(salt_) &&
                   prefs_.getBytes("hash", hash_, sizeof(hash_)) == sizeof(hash_);
    prefs_.end();
  }

  bool hasPassword() const { return hasPassword_; }

  // Returns a new session token.
  String setPassword(const String &pass) {
    std::lock_guard<std::mutex> hold(lock_);
    esp_fill_random(salt_, sizeof(salt_));
    derive(pass, hash_);
    prefs_.begin("tiny-kvm", false);
    prefs_.putBytes("salt", salt_, sizeof(salt_));
    prefs_.putBytes("hash", hash_, sizeof(hash_));
    prefs_.end();
    hasPassword_ = true;
    return newSession();
  }

  // On Ok, token holds the new session.
  Login login(const String &pass, String &token) {
    std::lock_guard<std::mutex> hold(lock_);
    if (lockedFor() > 0) return Login::Locked;
    uint8_t tried[32];
    derive(pass, tried);
    if (!sameBytes(tried, hash_, sizeof(hash_))) {
      if (++fails_ < MAX_FAILS) return Login::Wrong;
      // Each lock in a row is twice as long: 30 s, 1 min, 2 min, ... up to 1 h.
      fails_ = 0;
      lockedUntil_ = millis() + min(LOCK_MS << min(locks_, 7), MAX_LOCK_MS);
      locks_++;
      return Login::Locked;
    }
    fails_ = locks_ = 0;
    token = newSession();
    return Login::Ok;
  }

  void logout(const String &cookies) {
    String token = tokenFrom(cookies);
    std::lock_guard<std::mutex> hold(lock_);
    for (auto &s : sessions_)
      if (!token.isEmpty() && s == token) s = "";
  }

  // cookies is the raw Cookie header.
  bool signedIn(const String &cookies) const {
    String token = tokenFrom(cookies);
    if (token.length() != 32) return false;
    std::lock_guard<std::mutex> hold(lock_);
    for (const auto &s : sessions_)
      if (s == token) return true;
    return false;
  }

  unsigned long lockedFor() const {
    if (!lockedUntil_ || (long)(millis() - lockedUntil_) >= 0) return 0;
    return (lockedUntil_ - millis() + 999) / 1000;
  }

  static String cookieFor(const String &token) { return "tkvm=" + token + "; Path=/; HttpOnly; SameSite=Strict; Max-Age=2592000"; }
  static String clearCookie() { return "tkvm=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0"; }

 private:
  static const int ITERATIONS = 10000;
  static const int MAX_FAILS = 5;
  static constexpr unsigned long LOCK_MS = 30000;
  static constexpr unsigned long MAX_LOCK_MS = 3600000;
  static const int MAX_SESSIONS = 8;

  mutable std::mutex lock_;
  Preferences prefs_;
  uint8_t salt_[16], hash_[32];
  bool hasPassword_ = false;
  String sessions_[MAX_SESSIONS];
  int next_ = 0, fails_ = 0, locks_ = 0;
  unsigned long lockedUntil_ = 0;

  // Oldest session is dropped when all slots are taken.
  String newSession() {
    uint8_t raw[16];
    esp_fill_random(raw, sizeof(raw));
    String token;
    for (uint8_t b : raw) {
      char hex[3];
      snprintf(hex, sizeof(hex), "%02x", b);
      token += hex;
    }
    sessions_[next_] = token;
    next_ = (next_ + 1) % MAX_SESSIONS;
    return token;
  }

  // PBKDF2-HMAC-SHA256 with one 32-byte block. mbedtls 4 keeps its PBKDF2 and HMAC
  // private, so HMAC is built from plain SHA-256: H(K^opad || H(K^ipad || m)).
  void derive(const String &pass, uint8_t out[32]) {
    uint8_t ipad[64] = {0}, opad[64] = {0}, u[36];
    memcpy(ipad, pass.c_str(), min((size_t)pass.length(), sizeof(ipad)));  // passwords are at most 64 bytes
    memcpy(opad, ipad, sizeof(opad));
    for (int i = 0; i < 64; i++) {
      ipad[i] ^= 0x36;
      opad[i] ^= 0x5c;
    }
    memcpy(u, salt_, sizeof(salt_));
    const uint8_t block[4] = {0, 0, 0, 1};
    memcpy(u + sizeof(salt_), block, 4);
    hmac(ipad, opad, u, sizeof(salt_) + 4, u);
    memcpy(out, u, 32);
    for (int i = 1; i < ITERATIONS; i++) {
      hmac(ipad, opad, u, 32, u);
      for (int j = 0; j < 32; j++) out[j] ^= u[j];
    }
  }

  static void hmac(const uint8_t *ipad, const uint8_t *opad, const uint8_t *msg, size_t len, uint8_t *out) {
    const mbedtls_md_info_t *sha = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    uint8_t inner[32];
    mbedtls_md_context_t ctx;
    mbedtls_md_init(&ctx);
    mbedtls_md_setup(&ctx, sha, 0);
    mbedtls_md_starts(&ctx);
    mbedtls_md_update(&ctx, ipad, 64);
    mbedtls_md_update(&ctx, msg, len);
    mbedtls_md_finish(&ctx, inner);
    mbedtls_md_starts(&ctx);
    mbedtls_md_update(&ctx, opad, 64);
    mbedtls_md_update(&ctx, inner, 32);
    mbedtls_md_finish(&ctx, out);
    mbedtls_md_free(&ctx);
  }

  static String tokenFrom(const String &cookies) {
    int at = cookies.indexOf("tkvm=");
    if (at < 0) return "";
    int end = cookies.indexOf(';', at);
    return cookies.substring(at + 5, end < 0 ? cookies.length() : end);
  }

  // Constant time, so the compare does not leak how many bytes matched.
  static bool sameBytes(const uint8_t *a, const uint8_t *b, size_t n) {
    uint8_t diff = 0;
    for (size_t i = 0; i < n; i++) diff |= a[i] ^ b[i];
    return diff == 0;
  }
};
