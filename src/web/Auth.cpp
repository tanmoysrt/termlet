#include "Auth.h"
#include <esp_random.h>
#include <mbedtls/md.h>
#include "../core/Config.h"
#include "../core/HttpCookies.h"

void Auth::begin() {
  preferences_.begin(Config::NVS_NAMESPACE, true);
  hasPassword_ = preferences_.getBytes("salt", salt_, sizeof(salt_)) == sizeof(salt_) &&
                 preferences_.getBytes("hash", hash_, sizeof(hash_)) == sizeof(hash_);
  preferences_.end();
}

String Auth::setPassword(const String &password) {
  esp_fill_random(salt_, sizeof(salt_));
  deriveKey(password, hash_);

  preferences_.begin(Config::NVS_NAMESPACE, false);
  preferences_.putBytes("salt", salt_, sizeof(salt_));
  preferences_.putBytes("hash", hash_, sizeof(hash_));
  preferences_.end();

  hasPassword_ = true;
  logoutAll();
  return createSession();
}

Auth::VerifyResult Auth::verifyPassword(const String &password) {
  if (lockedRemainingSeconds() > 0) {
    return VerifyResult::Locked;
  }

  uint8_t candidate[32];
  deriveKey(password, candidate);
  if (constantTimeEquals(candidate, hash_, sizeof(hash_))) {
    failedAttempts_ = 0;
    lockoutCount_ = 0;
    return VerifyResult::Ok;
  }

  failedAttempts_++;
  if (failedAttempts_ < MAX_FAILED_ATTEMPTS) {
    return VerifyResult::Wrong;
  }

  failedAttempts_ = 0;
  const unsigned long lockoutMs = min(BASE_LOCKOUT_MS << min(lockoutCount_, 7), MAX_LOCKOUT_MS);
  lockedUntilMs_ = millis() + lockoutMs;
  lockoutCount_++;
  return VerifyResult::Locked;
}

String Auth::createSession() {
  uint8_t raw[16];
  esp_fill_random(raw, sizeof(raw));

  String token;
  token.reserve(32);
  for (uint8_t byte : raw) {
    char hex[3];
    snprintf(hex, sizeof(hex), "%02x", byte);
    token += hex;
  }

  // Ring buffer: evicts the oldest session when all slots are occupied.
  sessions_[nextSessionSlot_] = token;
  nextSessionSlot_ = (nextSessionSlot_ + 1) % MAX_SESSIONS;
  return token;
}

void Auth::logout(const String &cookieHeader) {
  const String token = HttpCookies::extract(cookieHeader, SESSION_COOKIE_NAME);
  if (token.isEmpty()) {
    return;
  }

  for (auto &session : sessions_) {
    if (session == token) {
      session = "";
    }
  }
}

void Auth::logoutAll() {
  for (auto &session : sessions_) {
    session = "";
  }
}

bool Auth::isSignedIn(const String &cookieHeader) const {
  const String token = HttpCookies::extract(cookieHeader, SESSION_COOKIE_NAME);
  if (token.length() != 32) {
    return false;
  }

  for (const auto &session : sessions_) {
    if (session == token) {
      return true;
    }
  }
  return false;
}

unsigned long Auth::lockedRemainingSeconds() const {
  if (!lockedUntilMs_ || static_cast<long>(millis() - lockedUntilMs_) >= 0) {
    return 0;
  }
  return (lockedUntilMs_ - millis() + 999) / 1000;
}

String Auth::cookieHeaderFor(const String &token) {
  return String(SESSION_COOKIE_NAME) + "=" + token + "; Path=/; HttpOnly; SameSite=Strict; Max-Age=2592000";
}

String Auth::clearCookieHeader() {
  return String(SESSION_COOKIE_NAME) + "=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0";
}

// PBKDF2-HMAC-SHA256 (single 32-byte block). mbedTLS 4 hides its PBKDF2 and HMAC helpers,
// so HMAC is constructed directly from SHA-256: H(K^opad || H(K^ipad || m)).
void Auth::deriveKey(const String &password, uint8_t output[32]) const {
  uint8_t ipad[64] = {};
  uint8_t opad[64] = {};
  const size_t keyLength = min(static_cast<size_t>(password.length()), sizeof(ipad));
  memcpy(ipad, password.c_str(), keyLength);
  memcpy(opad, ipad, sizeof(opad));

  for (int index = 0; index < 64; index++) {
    ipad[index] ^= 0x36;
    opad[index] ^= 0x5c;
  }

  uint8_t block[36];
  memcpy(block, salt_, sizeof(salt_));
  static constexpr uint8_t BLOCK_INDEX[4] = {0, 0, 0, 1};
  memcpy(block + sizeof(salt_), BLOCK_INDEX, sizeof(BLOCK_INDEX));

  computeHmacSha256(ipad, opad, block, sizeof(salt_) + sizeof(BLOCK_INDEX), block);
  memcpy(output, block, 32);

  for (int iteration = 1; iteration < PBKDF2_ITERATIONS; iteration++) {
    computeHmacSha256(ipad, opad, block, 32, block);
    for (int byte = 0; byte < 32; byte++) {
      output[byte] ^= block[byte];
    }
  }
}

void Auth::computeHmacSha256(const uint8_t ipad[64], const uint8_t opad[64],
                             const uint8_t *message, size_t length, uint8_t output[32]) {
  const mbedtls_md_info_t *sha256 = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  uint8_t innerDigest[32];
  mbedtls_md_context_t context;

  mbedtls_md_init(&context);
  mbedtls_md_setup(&context, sha256, 0);

  mbedtls_md_starts(&context);
  mbedtls_md_update(&context, ipad, 64);
  mbedtls_md_update(&context, message, length);
  mbedtls_md_finish(&context, innerDigest);

  mbedtls_md_starts(&context);
  mbedtls_md_update(&context, opad, 64);
  mbedtls_md_update(&context, innerDigest, sizeof(innerDigest));
  mbedtls_md_finish(&context, output);

  mbedtls_md_free(&context);
}

bool Auth::constantTimeEquals(const uint8_t *left, const uint8_t *right, size_t length) {
  uint8_t diff = 0;
  for (size_t index = 0; index < length; index++) {
    diff |= left[index] ^ right[index];
  }
  return diff == 0;
}
