import {
  constantTimeEquals,
  extractChallenge,
  randomToken,
  sha256Hex,
  verifyAssertion,
  verifyRegistration,
} from "./webauthn.js";
import { PASSKEY_CLIENT_JS } from "./pages/passkey-client.js";

const SESSION_COOKIE_NAME = "__Host-termlet";
const SESSION_LIFETIME_MS = 30 * 24 * 3600 * 1000;
const CHALLENGE_LIFETIME_MS = 5 * 60 * 1000;
const MAX_CODE_ATTEMPTS = 5;
const RATE_LIMIT_PER_MINUTE = 30;

/**
 * Manages WebAuthn passkeys, browser sessions, and one-time enrollment codes inside
 * Durable Object storage.
 *
 * Storage schema:
 *   pk:<credentialId>  { id, jwk, alg, count, name, created, used }
 *   s:<sha256(token)>  { pk, expires }
 *   c:<challenge>      { kind, expires, code }
 *   code               { hash, expires, tries }
 *   user               WebAuthn user handle
 */
export class RelayAuth {
  constructor(storage, relay) {
    this.storage = storage;
    this.relay = relay;
    this.rateLimits = new Map();
  }

  async resolveSession(request) {
    const token = readSessionCookie(request);
    if (!token) {
      return null;
    }

    const key = `s:${await sha256Hex(token)}`;
    const session = await this.storage.get(key);
    if (!session || session.expires <= Date.now()) {
      return null;
    }
    return { key, ...session };
  }

  async hasPasskeys() {
    const entries = await this.storage.list({ prefix: "pk:", limit: 1 });
    return entries.size > 0;
  }

  async handleRequest(request, url) {
    if (url.pathname === "/_auth/passkey.js") {
      return new Response(PASSKEY_CLIENT_JS, {
        headers: {
          "Content-Type": "text/javascript; charset=utf-8",
          "Cache-Control": "no-cache",
        },
      });
    }

    const session = await this.resolveSession(request);

    if (request.method === "GET" && url.pathname === "/_auth/state") {
      return jsonResponse({ signedIn: Boolean(session), online: this.relay.isBoardOnline() });
    }
    if (request.method === "GET" && url.pathname === "/_auth/passkeys") {
      return session ? this.listPasskeys(session) : unauthorizedResponse();
    }
    if (request.method !== "POST") {
      return jsonResponse({ error: "Not found" }, 404);
    }
    if (request.headers.get("Origin") !== url.origin) {
      return jsonResponse({ error: "Bad origin" }, 403);
    }
    if (this.isRateLimited(request)) {
      return jsonResponse({ error: "Too many tries. Wait a minute." }, 429);
    }

    const body = await request.json().catch(() => ({}));
    const expected = { origin: url.origin, rpId: url.hostname };

    try {
      return await this.dispatchPost(url.pathname, body, session, expected, request);
    } catch (error) {
      return jsonResponse({ error: error.message || "Failed" }, 400);
    }
  }

  async dispatchPost(pathname, body, session, expected, request) {
    switch (pathname) {
      case "/_auth/login/begin":
        return jsonResponse({
          challenge: await this.issueChallenge("login"),
          rpId: expected.rpId,
          timeout: 120000,
        });
      case "/_auth/login/finish":
        return this.finishLogin(body, expected);
      case "/_auth/enroll/begin":
        return this.beginEnrollment(body, session, expected);
      case "/_auth/enroll/finish":
        return this.finishEnrollment(body, session, expected, request);
      case "/_auth/logout":
        return this.logout(session);
      case "/_auth/logout-all":
        return session ? this.logoutAll() : unauthorizedResponse();
      case "/_auth/passkeys/remove":
        return session ? this.removePasskey(body.id) : unauthorizedResponse();
      case "/_auth/code":
        return session
          ? jsonResponse({ ...(await this.createEnrollmentCode(10)), host: expected.rpId })
          : unauthorizedResponse();
      default:
        return jsonResponse({ error: "Not found" }, 404);
    }
  }

  async finishLogin(body, expected) {
    const challengeRecord = await this.consumeChallenge(body.clientDataJSON, "login");
    const passkey = await this.storage.get(`pk:${body.id}`);
    if (!passkey) {
      throw new Error("This passkey was removed. Use another one.");
    }

    passkey.count = await verifyAssertion(body, passkey, {
      ...expected,
      challenge: challengeRecord.challenge,
    });
    passkey.used = Date.now();

    await this.storage.put(`pk:${passkey.id}`, passkey);
    await this.pruneExpiredRecords();
    return this.createSessionResponse(passkey.id);
  }

  async beginEnrollment(body, session, expected) {
    let codeHash = null;
    if (!session) {
      const normalizedCode = String(body.code || "").replace(/\D/g, "");
      const codeError = await this.verifyEnrollmentCode(normalizedCode);
      if (codeError) {
        return jsonResponse({ error: codeError }, 401);
      }
      codeHash = (await this.storage.get("code")).hash;
    }

    const existingPasskeys = [...(await this.storage.list({ prefix: "pk:" })).values()];
    const excludeCredentials = existingPasskeys.map((passkey) => ({
      type: "public-key",
      id: passkey.id,
    }));

    return jsonResponse({
      publicKey: {
        challenge: await this.issueChallenge("enroll", codeHash),
        rp: { id: expected.rpId, name: "termlet" },
        user: { id: await this.getOrCreateUserHandle(), name: "termlet", displayName: "termlet" },
        pubKeyCredParams: [
          { type: "public-key", alg: -7 },
          { type: "public-key", alg: -257 },
        ],
        authenticatorSelection: { residentKey: "required", userVerification: "required" },
        attestation: "none",
        excludeCredentials,
        timeout: 120000,
      },
    });
  }

  async finishEnrollment(body, session, expected, request) {
    const challengeRecord = await this.consumeChallenge(body.clientDataJSON, "enroll");
    if (!challengeRecord.code && !session) {
      return unauthorizedResponse();
    }

    if (challengeRecord.code) {
      const currentCode = await this.storage.get("code");
      if (
        !currentCode ||
        currentCode.expires < Date.now() ||
        currentCode.tries >= MAX_CODE_ATTEMPTS ||
        !constantTimeHexEquals(currentCode.hash, challengeRecord.code)
      ) {
        throw new Error("The code was used or expired. Get a new one.");
      }
    }

    const verifiedKey = await verifyRegistration(body, {
      ...expected,
      challenge: challengeRecord.challenge,
    });

    if (challengeRecord.code) {
      const currentCode = await this.storage.get("code");
      if (!currentCode || !constantTimeHexEquals(currentCode.hash, challengeRecord.code)) {
        throw new Error("The code was used or expired. Get a new one.");
      }
      await this.storage.delete("code");
    }

    const now = Date.now();
    const passkey = {
      ...verifiedKey,
      name: inferDeviceName(request.headers.get("User-Agent") || ""),
      created: now,
      used: now,
    };

    await this.storage.put(`pk:${passkey.id}`, passkey);

    if (!challengeRecord.code) {
      return jsonResponse({ name: passkey.name });
    }

    this.relay.notifyBoard({ event: "enrolled", name: passkey.name });
    return this.createSessionResponse(passkey.id);
  }

  async listPasskeys(session) {
    const passkeys = [...(await this.storage.list({ prefix: "pk:" })).values()];
    passkeys.sort((left, right) => left.created - right.created);

    return jsonResponse(
      passkeys.map((passkey) => ({
        id: passkey.id,
        name: passkey.name,
        created: passkey.created,
        used: passkey.used,
        current: passkey.id === session.pk,
      })),
    );
  }

  async removePasskey(credentialId) {
    const allPasskeys = await this.storage.list({ prefix: "pk:" });
    if (!allPasskeys.has(`pk:${credentialId}`)) {
      return jsonResponse({ error: "No such passkey" }, 404);
    }
    // Always preserve at least one passkey so the owner is not locked out remotely.
    if (allPasskeys.size <= 1) {
      return jsonResponse({ error: "Keep at least one passkey" }, 400);
    }

    await this.storage.delete(`pk:${credentialId}`);
    for (const [sessionKey, sessionRecord] of await this.storage.list({ prefix: "s:" })) {
      if (sessionRecord.pk !== credentialId) {
        continue;
      }
      await this.storage.delete(sessionKey);
      this.relay.closeTerminals(sessionKey);
    }

    return jsonResponse({});
  }

  async logout(session) {
    if (session) {
      await this.storage.delete(session.key);
      this.relay.closeTerminals(session.key);
    }
    return jsonResponse({}, 200, { "Set-Cookie": buildClearCookieHeader() });
  }

  async logoutAll() {
    const sessionKeys = [...(await this.storage.list({ prefix: "s:" })).keys()];
    await this.storage.delete(sessionKeys);
    this.relay.closeTerminals();
    return jsonResponse({}, 200, { "Set-Cookie": buildClearCookieHeader() });
  }

  async createEnrollmentCode(validMinutes) {
    const randomValue = crypto.getRandomValues(new Uint32Array(1))[0] % 1_000_000;
    const code = String(randomValue).padStart(6, "0");

    await this.storage.put("code", {
      hash: await sha256Hex(code),
      expires: Date.now() + validMinutes * 60 * 1000,
      tries: 0,
    });
    return { code, ttl: validMinutes * 60 };
  }

  async verifyEnrollmentCode(candidateCode) {
    const record = await this.storage.get("code");
    if (!record || record.expires < Date.now() || record.tries >= MAX_CODE_ATTEMPTS) {
      return "The code expired. Get a new one on termlet.";
    }

    if (constantTimeHexEquals(await sha256Hex(candidateCode), record.hash)) {
      return null;
    }

    record.tries += 1;
    await this.storage.put("code", record);
    const remaining = MAX_CODE_ATTEMPTS - record.tries;
    if (remaining <= 0) {
      return "Wrong code. Get a new one on termlet.";
    }
    return `Wrong code. ${remaining} ${remaining === 1 ? "try" : "tries"} left.`;
  }

  async resetAll() {
    await this.storage.deleteAll();
    this.relay.closeTerminals();
  }

  async issueChallenge(kind, codeHash = null) {
    const challenge = randomToken();
    await this.storage.put(`c:${challenge}`, {
      kind,
      code: codeHash,
      expires: Date.now() + CHALLENGE_LIFETIME_MS,
    });
    return challenge;
  }

  async consumeChallenge(clientDataJsonBase64, expectedKind) {
    const challenge = extractChallenge(clientDataJsonBase64);
    const record = await this.storage.get(`c:${challenge}`);
    if (!record || record.kind !== expectedKind || record.expires < Date.now()) {
      throw new Error("The request expired. Try again.");
    }

    await this.storage.delete(`c:${challenge}`);
    return { ...record, challenge };
  }

  async createSessionResponse(passkeyId) {
    const token = randomToken();
    await this.storage.put(`s:${await sha256Hex(token)}`, {
      pk: passkeyId,
      expires: Date.now() + SESSION_LIFETIME_MS,
    });

    const maxAgeSeconds = SESSION_LIFETIME_MS / 1000;
    return jsonResponse({}, 200, {
      "Set-Cookie": `${SESSION_COOKIE_NAME}=${token}; Path=/; Secure; HttpOnly; SameSite=Lax; Max-Age=${maxAgeSeconds}`,
    });
  }

  async getOrCreateUserHandle() {
    let handle = await this.storage.get("user");
    if (!handle) {
      handle = randomToken(16);
      await this.storage.put("user", handle);
    }
    return handle;
  }

  async pruneExpiredRecords() {
    const now = Date.now();
    for (const prefix of ["c:", "s:"]) {
      const entries = await this.storage.list({ prefix });
      const expiredKeys = [...entries].filter(([, value]) => value.expires < now).map(([key]) => key);
      if (expiredKeys.length > 0) {
        await this.storage.delete(expiredKeys);
      }
    }
  }

  isRateLimited(request) {
    const clientIp = request.headers.get("CF-Connecting-IP") || "local";
    const now = Date.now();
    const bucket = this.rateLimits.get(clientIp);

    if (!bucket || bucket.resetAt < now) {
      if (this.rateLimits.size > 1000) {
        this.rateLimits.clear();
      }
      this.rateLimits.set(clientIp, { count: 1, resetAt: now + 60_000 });
      return false;
    }

    bucket.count += 1;
    return bucket.count > RATE_LIMIT_PER_MINUTE;
  }
}

const textEncoder = new TextEncoder();

function constantTimeHexEquals(left, right) {
  return constantTimeEquals(textEncoder.encode(String(left || "")), textEncoder.encode(String(right || "")));
}

function readSessionCookie(request) {
  const header = request.headers.get("Cookie") || "";
  const match = header.match(new RegExp(`(?:^|;\\s*)${SESSION_COOKIE_NAME}=([^;]+)`));
  return match ? match[1] : null;
}

function buildClearCookieHeader() {
  return `${SESSION_COOKIE_NAME}=; Path=/; Secure; HttpOnly; SameSite=Lax; Max-Age=0`;
}

function inferDeviceName(userAgent) {
  if (/iPhone/.test(userAgent)) return "iPhone";
  if (/iPad/.test(userAgent)) return "iPad";
  if (/Android/.test(userAgent)) return "Android phone";
  if (/CrOS/.test(userAgent)) return "Chromebook";
  if (/Mac OS X|Macintosh/.test(userAgent)) return "Mac";
  if (/Windows/.test(userAgent)) return "Windows PC";
  if (/Linux/.test(userAgent)) return "Linux PC";
  return "Passkey";
}

function unauthorizedResponse() {
  return jsonResponse({ error: "Sign in first" }, 401);
}

export function jsonResponse(body, status = 200, extraHeaders = {}) {
  return Response.json(body, {
    status,
    headers: { "Cache-Control": "no-store", ...extraHeaders },
  });
}
