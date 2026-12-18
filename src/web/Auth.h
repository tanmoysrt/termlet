#pragma once
#include <Arduino.h>
#include <Preferences.h>

// Home-mode authentication: a single salted PBKDF2-HMAC-SHA256 password hash persisted in NVS,
// exponential lockout after repeated failures, and RAM-only session tokens (cleared on reboot).
// Main loop task only.
class Auth {
 public:
  enum class VerifyResult { Ok, Wrong, Locked };

  void begin();

  bool hasPassword() const { return hasPassword_; }

  // Persists a new salted hash, invalidates all existing sessions, and returns a fresh token.
  String setPassword(const String &password);

  VerifyResult verifyPassword(const String &password);
  String createSession();
  void logout(const String &cookieHeader);
  void logoutAll();

  bool isSignedIn(const String &cookieHeader) const;
  unsigned long lockedRemainingSeconds() const;

  static String cookieHeaderFor(const String &token);
  static String clearCookieHeader();

 private:
  static constexpr const char *SESSION_COOKIE_NAME = "termlet";
  static constexpr int PBKDF2_ITERATIONS = 10000;
  static constexpr int MAX_FAILED_ATTEMPTS = 5;
  static constexpr unsigned long BASE_LOCKOUT_MS = 30000;
  static constexpr unsigned long MAX_LOCKOUT_MS = 3600000;
  static constexpr int MAX_SESSIONS = 8;

  void deriveKey(const String &password, uint8_t output[32]) const;
  static void computeHmacSha256(const uint8_t ipad[64], const uint8_t opad[64],
                                const uint8_t *message, size_t length, uint8_t output[32]);
  static bool constantTimeEquals(const uint8_t *left, const uint8_t *right, size_t length);

  Preferences preferences_;
  uint8_t salt_[16] = {};
  uint8_t hash_[32] = {};
  bool hasPassword_ = false;
  String sessions_[MAX_SESSIONS];
  int nextSessionSlot_ = 0;
  int failedAttempts_ = 0;
  int lockoutCount_ = 0;
  unsigned long lockedUntilMs_ = 0;
};
