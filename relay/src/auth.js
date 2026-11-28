import { randomId, sha256hex, challengeOf, verifyRegistration, verifyAssertion } from "./webauthn.js";
import { PASSKEY_JS } from "./pages.js";

const COOKIE = "__Host-tkvm";
const SESSION_MS = 30 * 24 * 3600e3;
const CHALLENGE_MS = 5 * 60e3;
const CODE_TRIES = 5;
const RATE_LIMIT = 30; // POSTs to /_auth/ per IP per minute

// Passkeys and sessions, kept in the Durable Object's storage:
//   pk:<credential id>  { id, jwk, alg, count, name, created, used }
//   s:<sha256(token)>   { pk, expires }
//   c:<challenge>       { kind, expires, code }
//   code                { hash, expires, tries }   one setup or "add a device" code at a time
//   user                the WebAuthn user handle
// Nothing reaches the board before a passkey sign-in.
export class Auth {
  constructor(storage, relay) {
    this.storage = storage;
    this.relay = relay; // notify(msg) and closeTerminals(sessionKey?)
    this.hits = new Map();
  }

  // The signed-in session behind the request, or null.
  async session(req) {
    const token = readCookie(req);
    if (!token) return null;
    const key = `s:${await sha256hex(token)}`;
    const s = await this.storage.get(key);
    return s && s.expires > Date.now() ? { key, ...s } : null;
  }

  async hasPasskeys() {
    return (await this.storage.list({ prefix: "pk:", limit: 1 })).size > 0;
  }

  async handle(req, url) {
    if (url.pathname === "/_auth/passkey.js") {
      return new Response(PASSKEY_JS, { headers: { "Content-Type": "text/javascript; charset=utf-8", "Cache-Control": "no-cache" } });
    }
    const session = await this.session(req);
    if (req.method === "GET" && url.pathname === "/_auth/state") return json({ signedIn: !!session, online: this.relay.online() });
    if (req.method === "GET" && url.pathname === "/_auth/passkeys") return session ? this.list(session) : signIn();
    if (req.method !== "POST") return json({ error: "Not found" }, 404);
    if (req.headers.get("Origin") !== url.origin) return json({ error: "Bad origin" }, 403);
    if (this.limited(req)) return json({ error: "Too many tries. Wait a minute." }, 429);
    const body = await req.json().catch(() => ({}));
    const expect = { origin: url.origin, rpId: url.hostname };
    try {
      return await this.post(url.pathname, body, session, expect, req);
    } catch (e) {
      return json({ error: e.message || "Failed" }, 400);
    }
  }

  async post(path, body, session, expect, req) {
    switch (path) {
      case "/_auth/login/begin": return json({ challenge: await this.challenge("login"), rpId: expect.rpId, timeout: 120000 });
      case "/_auth/login/finish": return this.login(body, expect);
      case "/_auth/enroll/begin": return this.enrollBegin(body, session, expect);
      case "/_auth/enroll/finish": return this.enrollFinish(body, session, expect, req);
      case "/_auth/logout": return this.logout(session);
      case "/_auth/logout-all": return session ? this.logoutAll() : signIn();
      case "/_auth/passkeys/remove": return session ? this.remove(body.id) : signIn();
      case "/_auth/code": return session ? json({ ...(await this.newCode(10)), host: expect.rpId }) : signIn();
    }
    return json({ error: "Not found" }, 404);
  }

  async login(body, expect) {
    const c = await this.takeChallenge(body.clientDataJSON, "login");
    const pk = await this.storage.get(`pk:${body.id}`);
    if (!pk) throw new Error("This passkey was removed. Use another one.");
    pk.count = await verifyAssertion(body, pk, { ...expect, challenge: c.challenge });
    pk.used = Date.now();
    await this.storage.put(`pk:${pk.id}`, pk);
    await this.sweep();
    return this.startSession(pk.id);
  }

  // A signed-in browser adds a passkey on its own device. Anyone else needs a code.
  async enrollBegin(body, session, expect) {
    let code = null;
    if (!session) {
      const err = await this.checkCode(String(body.code || "").replace(/\D/g, ""));
      if (err) return json({ error: err }, 401);
      code = (await this.storage.get("code")).hash;
    }
    const exclude = [...(await this.storage.list({ prefix: "pk:" })).values()].map((pk) => ({ type: "public-key", id: pk.id }));
    return json({
      publicKey: {
        challenge: await this.challenge("enroll", code),
        rp: { id: expect.rpId, name: "tiny-kvm" },
        user: { id: await this.userHandle(), name: "tiny-kvm", displayName: "tiny-kvm" },
        pubKeyCredParams: [{ type: "public-key", alg: -7 }, { type: "public-key", alg: -257 }],
        authenticatorSelection: { residentKey: "required", userVerification: "required" },
        attestation: "none",
        excludeCredentials: exclude,
        timeout: 120000,
      },
    });
  }

  async enrollFinish(body, session, expect, req) {
    const c = await this.takeChallenge(body.clientDataJSON, "enroll");
    if (!c.code && !session) return signIn();
    if (c.code && (await this.storage.get("code"))?.hash !== c.code) throw new Error("The code was used or expired. Get a new one.");
    const key = await verifyRegistration(body, { ...expect, challenge: c.challenge });
    const now = Date.now();
    const pk = { ...key, name: deviceName(req.headers.get("User-Agent") || ""), created: now, used: now };
    await this.storage.put(`pk:${pk.id}`, pk);
    if (!c.code) return json({ name: pk.name });
    await this.storage.delete("code");
    this.relay.notify({ event: "enrolled", name: pk.name });
    return this.startSession(pk.id);
  }

  async list(session) {
    const all = [...(await this.storage.list({ prefix: "pk:" })).values()];
    all.sort((a, b) => a.created - b.created);
    return json(all.map((pk) => ({ id: pk.id, name: pk.name, created: pk.created, used: pk.used, current: pk.id === session.pk })));
  }

  // The last passkey stays: without one, only a reset on the board gets back in.
  async remove(id) {
    const all = await this.storage.list({ prefix: "pk:" });
    if (!all.has(`pk:${id}`)) return json({ error: "No such passkey" }, 404);
    if (all.size <= 1) return json({ error: "Keep at least one passkey" }, 400);
    await this.storage.delete(`pk:${id}`);
    for (const [key, s] of await this.storage.list({ prefix: "s:" })) {
      if (s.pk !== id) continue;
      await this.storage.delete(key);
      this.relay.closeTerminals(key);
    }
    return json({});
  }

  async logout(session) {
    if (session) {
      await this.storage.delete(session.key);
      this.relay.closeTerminals(session.key);
    }
    return json({}, 200, { "Set-Cookie": `${COOKIE}=; Path=/; Secure; HttpOnly; SameSite=Lax; Max-Age=0` });
  }

  async logoutAll() {
    await this.storage.delete([...(await this.storage.list({ prefix: "s:" })).keys()]);
    this.relay.closeTerminals();
    return json({}, 200, { "Set-Cookie": `${COOKIE}=; Path=/; Secure; HttpOnly; SameSite=Lax; Max-Age=0` });
  }

  // A 6-digit code that lets one new device add a passkey. A new code replaces the old one.
  async newCode(minutes) {
    const n = crypto.getRandomValues(new Uint32Array(1))[0] % 1e6;
    const code = String(n).padStart(6, "0");
    await this.storage.put("code", { hash: await sha256hex(code), expires: Date.now() + minutes * 60e3, tries: 0 });
    return { code, ttl: minutes * 60 };
  }

  async checkCode(code) {
    const c = await this.storage.get("code");
    if (!c || c.expires < Date.now() || c.tries >= CODE_TRIES) return "The code expired. Get a new one on tiny-kvm.";
    if ((await sha256hex(code)) === c.hash) return null;
    c.tries++;
    await this.storage.put("code", c);
    const left = CODE_TRIES - c.tries;
    return left > 0 ? `Wrong code. ${left} ${left === 1 ? "try" : "tries"} left.` : "Wrong code. Get a new one on tiny-kvm.";
  }

  // Forget every passkey and session: the board was set up again.
  async reset() {
    await this.storage.deleteAll();
    this.relay.closeTerminals();
  }

  async challenge(kind, code = null) {
    const challenge = randomId();
    await this.storage.put(`c:${challenge}`, { kind, code, expires: Date.now() + CHALLENGE_MS });
    return challenge;
  }

  async takeChallenge(clientDataJSON, kind) {
    const challenge = challengeOf(clientDataJSON);
    const c = await this.storage.get(`c:${challenge}`);
    if (!c || c.kind !== kind || c.expires < Date.now()) throw new Error("The request expired. Try again.");
    await this.storage.delete(`c:${challenge}`);
    return { ...c, challenge };
  }

  async startSession(pk) {
    const token = randomId();
    await this.storage.put(`s:${await sha256hex(token)}`, { pk, expires: Date.now() + SESSION_MS });
    return json({}, 200, { "Set-Cookie": `${COOKIE}=${token}; Path=/; Secure; HttpOnly; SameSite=Lax; Max-Age=${SESSION_MS / 1000}` });
  }

  async userHandle() {
    let id = await this.storage.get("user");
    if (!id) await this.storage.put("user", (id = randomId(16)));
    return id;
  }

  // Drop expired challenges and sessions.
  async sweep() {
    const now = Date.now();
    for (const prefix of ["c:", "s:"]) {
      const old = [...(await this.storage.list({ prefix }))].filter(([, v]) => v.expires < now).map(([k]) => k);
      if (old.length) await this.storage.delete(old);
    }
  }

  // In memory, so it resets when the object sleeps. Enough to slow down guessing.
  limited(req) {
    const ip = req.headers.get("CF-Connecting-IP") || "local";
    const now = Date.now();
    const hit = this.hits.get(ip);
    if (!hit || hit.reset < now) {
      if (this.hits.size > 1000) this.hits.clear();
      this.hits.set(ip, { n: 1, reset: now + 60e3 });
      return false;
    }
    return ++hit.n > RATE_LIMIT;
  }
}

function readCookie(req) {
  const m = (req.headers.get("Cookie") || "").match(new RegExp(`(?:^|;\\s*)${COOKIE}=([^;]+)`));
  return m ? m[1] : null;
}

function deviceName(ua) {
  if (/iPhone/.test(ua)) return "iPhone";
  if (/iPad/.test(ua)) return "iPad";
  if (/Android/.test(ua)) return "Android phone";
  if (/CrOS/.test(ua)) return "Chromebook";
  if (/Mac OS X|Macintosh/.test(ua)) return "Mac";
  if (/Windows/.test(ua)) return "Windows PC";
  if (/Linux/.test(ua)) return "Linux PC";
  return "Passkey";
}

const signIn = () => json({ error: "Sign in first" }, 401);

export function json(body, status = 200, headers = {}) {
  return Response.json(body, { status, headers: { "Cache-Control": "no-store", ...headers } });
}

