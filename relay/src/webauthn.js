// Just enough WebAuthn for passkeys: no attestation, ES256 and RS256 keys, user verification required.

const encoder = new TextEncoder();

export const b64url = {
  encode(bytes) {
    let s = "";
    for (const b of new Uint8Array(bytes)) s += String.fromCharCode(b);
    return btoa(s).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
  },
  decode(text) {
    const s = atob(text.replace(/-/g, "+").replace(/_/g, "/") + "===".slice((text.length + 3) % 4));
    return Uint8Array.from(s, (c) => c.charCodeAt(0));
  },
};

export const randomId = (bytes = 32) => b64url.encode(crypto.getRandomValues(new Uint8Array(bytes)));

export async function sha256(data) {
  return new Uint8Array(await crypto.subtle.digest("SHA-256", typeof data === "string" ? encoder.encode(data) : data));
}

export async function sha256hex(text) {
  return [...(await sha256(text))].map((b) => b.toString(16).padStart(2, "0")).join("");
}

// The challenge a response answers, read before it is checked, to find the matching request.
export function challengeOf(clientDataJSON) {
  return JSON.parse(new TextDecoder().decode(b64url.decode(clientDataJSON))).challenge;
}

// Returns the new passkey: { id, jwk, alg, count }.
export async function verifyRegistration(res, expect) {
  checkClientData(res.clientDataJSON, "webauthn.create", expect);
  const att = cbor(b64url.decode(res.attestationObject));
  const auth = await authData(att.get("authData"), expect.rpId);
  if (!auth.credential) throw new Error("No credential in the response");
  return { ...auth.credential, count: auth.count };
}

// Checks a sign-in against a stored passkey. Returns its new signature counter.
export async function verifyAssertion(res, passkey, expect) {
  const clientData = checkClientData(res.clientDataJSON, "webauthn.get", expect);
  const raw = b64url.decode(res.authenticatorData);
  const auth = await authData(raw, expect.rpId);
  const signed = concat(raw, await sha256(clientData));
  const ok = await verifySignature(passkey, b64url.decode(res.signature), signed);
  if (!ok) throw new Error("Bad signature");
  // A counter that goes back means a cloned key. Many passkeys always send 0.
  if (auth.count && passkey.count && auth.count <= passkey.count) throw new Error("Passkey counter went back");
  return auth.count;
}

function checkClientData(b64, type, expect) {
  const bytes = b64url.decode(b64);
  const data = JSON.parse(new TextDecoder().decode(bytes));
  if (data.type !== type) throw new Error("Wrong response type");
  if (data.challenge !== expect.challenge) throw new Error("Wrong challenge");
  if (data.origin !== expect.origin) throw new Error("Wrong origin");
  return bytes;
}

async function authData(bytes, rpId) {
  if (bytes.length < 37) throw new Error("Short authenticator data");
  if (!sameBytes(bytes.subarray(0, 32), await sha256(rpId))) throw new Error("Wrong relying party");
  const flags = bytes[32];
  if (!(flags & 0x01) || !(flags & 0x04)) throw new Error("User was not verified");
  const count = new DataView(bytes.buffer, bytes.byteOffset + 33, 4).getUint32(0);
  if (!(flags & 0x40)) return { count };
  const idLen = (bytes[53] << 8) | bytes[54];
  const id = bytes.subarray(55, 55 + idLen);
  const [cose] = decode(bytes, 55 + idLen);
  return { count, credential: { id: b64url.encode(id), ...coseKey(cose) } };
}

// COSE key -> JWK. EC2 P-256 (alg -7) or RSA (alg -257).
function coseKey(key) {
  const kty = key.get(1), alg = key.get(3);
  if (kty === 2 && alg === -7 && key.get(-1) === 1) {
    return { alg, jwk: { kty: "EC", crv: "P-256", x: b64url.encode(key.get(-2)), y: b64url.encode(key.get(-3)) } };
  }
  if (kty === 3 && alg === -257) {
    return { alg, jwk: { kty: "RSA", alg: "RS256", n: b64url.encode(key.get(-1)), e: b64url.encode(key.get(-2)) } };
  }
  throw new Error("This passkey type is not supported");
}

async function verifySignature(passkey, sig, data) {
  if (passkey.alg === -7) {
    const key = await crypto.subtle.importKey("jwk", passkey.jwk, { name: "ECDSA", namedCurve: "P-256" }, false, ["verify"]);
    return crypto.subtle.verify({ name: "ECDSA", hash: "SHA-256" }, key, derToRaw(sig), data);
  }
  const key = await crypto.subtle.importKey("jwk", passkey.jwk, { name: "RSASSA-PKCS1-v1_5", hash: "SHA-256" }, false, ["verify"]);
  return crypto.subtle.verify("RSASSA-PKCS1-v1_5", key, sig, data);
}

// ECDSA signatures come DER encoded; WebCrypto wants r and s as two 32-byte numbers.
function derToRaw(der) {
  if (der[0] !== 0x30) throw new Error("Bad signature encoding");
  let at = 2;
  const part = () => {
    if (der[at] !== 0x02) throw new Error("Bad signature encoding");
    const len = der[at + 1];
    let n = der.subarray(at + 2, at + 2 + len);
    at += 2 + len;
    while (n.length > 32 && n[0] === 0) n = n.subarray(1);
    const out = new Uint8Array(32);
    out.set(n, 32 - n.length);
    return out;
  };
  return concat(part(), part());
}

// A small CBOR reader: integers, byte and text strings, arrays, maps and simple values.
function cbor(bytes) {
  return decode(bytes, 0)[0];
}

function decode(b, at) {
  const major = b[at] >> 5, info = b[at] & 0x1f;
  at++;
  let n = info;
  if (info === 24) n = b[at++];
  else if (info === 25) (n = (b[at] << 8) | b[at + 1]), (at += 2);
  else if (info === 26) (n = new DataView(b.buffer, b.byteOffset + at, 4).getUint32(0)), (at += 4);
  else if (info === 27) (n = Number(new DataView(b.buffer, b.byteOffset + at, 8).getBigUint64(0))), (at += 8);
  else if (info > 27) throw new Error("Unsupported CBOR");
  switch (major) {
    case 0: return [n, at];
    case 1: return [-1 - n, at];
    case 2: return [b.subarray(at, at + n), at + n];
    case 3: return [new TextDecoder().decode(b.subarray(at, at + n)), at + n];
    case 4: {
      const out = [];
      for (let i = 0; i < n; i++) {
        let v;
        [v, at] = decode(b, at);
        out.push(v);
      }
      return [out, at];
    }
    case 5: {
      const out = new Map();
      for (let i = 0; i < n; i++) {
        let k, v;
        [k, at] = decode(b, at);
        [v, at] = decode(b, at);
        out.set(k, v);
      }
      return [out, at];
    }
    case 7: return [info === 21 ? true : info === 20 ? false : null, at];
    default: throw new Error("Unsupported CBOR");
  }
}

function concat(a, b) {
  const out = new Uint8Array(a.length + b.length);
  out.set(a, 0);
  out.set(b, a.length);
  return out;
}

function sameBytes(a, b) {
  if (a.length !== b.length) return false;
  let diff = 0;
  for (let i = 0; i < a.length; i++) diff |= a[i] ^ b[i];
  return diff === 0;
}
