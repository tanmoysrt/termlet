/**
 * Minimal WebAuthn passkey verification for Cloudflare Workers (WebCrypto only).
 * Supports ES256 (COSE alg -7) and RS256 (COSE alg -257), requires user presence and
 * user verification, and omits attestation checks ("attestation: none").
 */

const textEncoder = new TextEncoder();
const textDecoder = new TextDecoder();

const FLAG_USER_PRESENT = 0x01;
const FLAG_USER_VERIFIED = 0x04;
const FLAG_ATTESTED_CREDENTIAL = 0x40;

export const base64Url = {
  encode(bytes) {
    let binary = "";
    for (const byte of new Uint8Array(bytes)) {
      binary += String.fromCharCode(byte);
    }
    return btoa(binary).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
  },

  decode(text) {
    const padded = text.replace(/-/g, "+").replace(/_/g, "/") + "===".slice((text.length + 3) % 4);
    const binary = atob(padded);
    return Uint8Array.from(binary, (char) => char.charCodeAt(0));
  },
};

export function randomToken(byteLength = 32) {
  return base64Url.encode(crypto.getRandomValues(new Uint8Array(byteLength)));
}

export async function sha256(data) {
  const input = typeof data === "string" ? textEncoder.encode(data) : data;
  return new Uint8Array(await crypto.subtle.digest("SHA-256", input));
}

export async function sha256Hex(text) {
  const digest = await sha256(text);
  return [...digest].map((byte) => byte.toString(16).padStart(2, "0")).join("");
}

export function extractChallenge(clientDataJsonBase64) {
  const decoded = JSON.parse(textDecoder.decode(base64Url.decode(clientDataJsonBase64)));
  return decoded.challenge;
}

export async function verifyRegistration(response, expected) {
  verifyClientData(response.clientDataJSON, "webauthn.create", expected);
  const attestation = decodeCbor(base64Url.decode(response.attestationObject));
  if (!(attestation instanceof Map)) {
    throw new Error("Bad attestation");
  }
  const authData = attestation.get("authData");
  if (!(authData instanceof Uint8Array)) {
    throw new Error("Missing authenticator data");
  }
  const auth = await parseAuthenticatorData(authData, expected.rpId);

  if (!auth.credential) {
    throw new Error("No credential in the response");
  }
  return { ...auth.credential, count: auth.signCount };
}

export async function verifyAssertion(response, passkey, expected) {
  const clientDataBytes = verifyClientData(response.clientDataJSON, "webauthn.get", expected);
  const authenticatorDataBytes = base64Url.decode(response.authenticatorData);
  const auth = await parseAuthenticatorData(authenticatorDataBytes, expected.rpId);

  const signedPayload = concatBytes(authenticatorDataBytes, await sha256(clientDataBytes));
  const signatureBytes = base64Url.decode(response.signature);
  const isValid = await verifySignature(passkey, signatureBytes, signedPayload);
  if (!isValid) {
    throw new Error("Bad signature");
  }

  // A decreasing non-zero sign count indicates a cloned authenticator (many passkeys stay at 0).
  if (auth.signCount > 0 && passkey.count > 0 && auth.signCount <= passkey.count) {
    throw new Error("Passkey counter went back");
  }

  return auth.signCount;
}

function verifyClientData(clientDataJsonBase64, expectedType, expected) {
  const bytes = base64Url.decode(clientDataJsonBase64);
  const clientData = JSON.parse(textDecoder.decode(bytes));

  if (clientData.type !== expectedType) {
    throw new Error("Wrong response type");
  }
  if (clientData.challenge !== expected.challenge) {
    throw new Error("Wrong challenge");
  }
  if (clientData.origin !== expected.origin) {
    throw new Error("Wrong origin");
  }

  return bytes;
}

async function parseAuthenticatorData(bytes, rpId) {
  if (bytes.length < 37) {
    throw new Error("Short authenticator data");
  }

  const expectedRpHash = await sha256(rpId);
  if (!constantTimeEquals(bytes.subarray(0, 32), expectedRpHash)) {
    throw new Error("Wrong relying party");
  }

  const flags = bytes[32];
  if (!(flags & FLAG_USER_PRESENT) || !(flags & FLAG_USER_VERIFIED)) {
    throw new Error("User was not verified");
  }

  const signCount = new DataView(bytes.buffer, bytes.byteOffset + 33, 4).getUint32(0);
  if (!(flags & FLAG_ATTESTED_CREDENTIAL)) {
    return { signCount };
  }

  if (bytes.length < 55) {
    throw new Error("Short authenticator data");
  }
  const credentialIdLength = (bytes[53] << 8) | bytes[54];
  if (credentialIdLength === 0 || 55 + credentialIdLength >= bytes.length) {
    throw new Error("Bad credential length");
  }
  const credentialId = bytes.subarray(55, 55 + credentialIdLength);
  const [coseMap] = decodeCborItem(bytes, 55 + credentialIdLength, 0);

  return {
    signCount,
    credential: {
      id: base64Url.encode(credentialId),
      ...coseToJwk(coseMap),
    },
  };
}

function coseToJwk(coseMap) {
  if (!(coseMap instanceof Map)) {
    throw new Error("Bad public key");
  }
  const keyType = coseMap.get(1);
  const algorithm = coseMap.get(3);

  if (keyType === 2 && algorithm === -7 && coseMap.get(-1) === 1) {
    const x = coseMap.get(-2);
    const y = coseMap.get(-3);
    if (!(x instanceof Uint8Array) || !(y instanceof Uint8Array) || x.length !== 32 || y.length !== 32) {
      throw new Error("Bad EC key");
    }
    return {
      alg: algorithm,
      jwk: {
        kty: "EC",
        crv: "P-256",
        x: base64Url.encode(x),
        y: base64Url.encode(y),
      },
    };
  }

  if (keyType === 3 && algorithm === -257) {
    const n = coseMap.get(-1);
    const e = coseMap.get(-2);
    if (!(n instanceof Uint8Array) || !(e instanceof Uint8Array) || n.length < 128 || e.length === 0) {
      throw new Error("Bad RSA key");
    }
    return {
      alg: algorithm,
      jwk: {
        kty: "RSA",
        alg: "RS256",
        n: base64Url.encode(n),
        e: base64Url.encode(e),
      },
    };
  }

  throw new Error("This passkey type is not supported");
}

async function verifySignature(passkey, signature, payload) {
  if (passkey.alg === -7) {
    const cryptoKey = await crypto.subtle.importKey(
      "jwk",
      passkey.jwk,
      { name: "ECDSA", namedCurve: "P-256" },
      false,
      ["verify"],
    );
    return crypto.subtle.verify(
      { name: "ECDSA", hash: "SHA-256" },
      cryptoKey,
      derSignatureToRaw(signature),
      payload,
    );
  }

  const cryptoKey = await crypto.subtle.importKey(
    "jwk",
    passkey.jwk,
    { name: "RSASSA-PKCS1-v1_5", hash: "SHA-256" },
    false,
    ["verify"],
  );
  return crypto.subtle.verify("RSASSA-PKCS1-v1_5", cryptoKey, signature, payload);
}

// WebAuthn returns ASN.1 DER-encoded ECDSA signatures; WebCrypto expects raw 64-byte (r || s).
function derSignatureToRaw(der) {
  if (der.length < 8 || der[0] !== 0x30 || der[1] + 2 !== der.length) {
    throw new Error("Bad signature encoding");
  }

  let cursor = 2;
  const readCoordinate = () => {
    if (cursor + 2 > der.length || der[cursor] !== 0x02) {
      throw new Error("Bad signature encoding");
    }

    const length = der[cursor + 1];
    if (length === 0 || cursor + 2 + length > der.length) {
      throw new Error("Bad signature encoding");
    }
    let integerBytes = der.subarray(cursor + 2, cursor + 2 + length);
    cursor += 2 + length;

    while (integerBytes.length > 32 && integerBytes[0] === 0) {
      integerBytes = integerBytes.subarray(1);
    }
    if (integerBytes.length > 32) {
      throw new Error("Bad signature encoding");
    }

    const padded = new Uint8Array(32);
    padded.set(integerBytes, 32 - integerBytes.length);
    return padded;
  };

  const raw = concatBytes(readCoordinate(), readCoordinate());
  if (cursor !== der.length) {
    throw new Error("Bad signature encoding");
  }
  return raw;
}

const MAX_CBOR_DEPTH = 8;
const MAX_CBOR_ITEMS = 128;

function decodeCbor(bytes) {
  return decodeCborItem(bytes, 0, 0)[0];
}

function decodeCborItem(bytes, offset, depth) {
  if (depth > MAX_CBOR_DEPTH || offset >= bytes.length) {
    throw new Error("Malformed CBOR");
  }
  const majorType = bytes[offset] >> 5;
  const additionalInfo = bytes[offset] & 0x1f;
  let cursor = offset + 1;

  let value = additionalInfo;
  if (additionalInfo === 24) {
    if (cursor + 1 > bytes.length) throw new Error("Malformed CBOR");
    value = bytes[cursor];
    cursor += 1;
  } else if (additionalInfo === 25) {
    if (cursor + 2 > bytes.length) throw new Error("Malformed CBOR");
    value = (bytes[cursor] << 8) | bytes[cursor + 1];
    cursor += 2;
  } else if (additionalInfo === 26) {
    if (cursor + 4 > bytes.length) throw new Error("Malformed CBOR");
    value = new DataView(bytes.buffer, bytes.byteOffset + cursor, 4).getUint32(0);
    cursor += 4;
  } else if (additionalInfo === 27) {
    if (cursor + 8 > bytes.length) throw new Error("Malformed CBOR");
    value = Number(new DataView(bytes.buffer, bytes.byteOffset + cursor, 8).getBigUint64(0));
    cursor += 8;
  } else if (additionalInfo > 27) {
    throw new Error("Unsupported CBOR");
  }

  switch (majorType) {
    case 0:
      return [value, cursor];
    case 1:
      return [-1 - value, cursor];
    case 2:
      if (value > bytes.length - cursor) throw new Error("Malformed CBOR");
      return [bytes.subarray(cursor, cursor + value), cursor + value];
    case 3:
      if (value > bytes.length - cursor) throw new Error("Malformed CBOR");
      return [textDecoder.decode(bytes.subarray(cursor, cursor + value)), cursor + value];
    case 4: {
      if (value > MAX_CBOR_ITEMS) throw new Error("CBOR too large");
      const array = [];
      for (let index = 0; index < value; index++) {
        let element;
        [element, cursor] = decodeCborItem(bytes, cursor, depth + 1);
        array.push(element);
      }
      return [array, cursor];
    }
    case 5: {
      if (value > MAX_CBOR_ITEMS) throw new Error("CBOR too large");
      const map = new Map();
      for (let index = 0; index < value; index++) {
        let key;
        let entryValue;
        [key, cursor] = decodeCborItem(bytes, cursor, depth + 1);
        [entryValue, cursor] = decodeCborItem(bytes, cursor, depth + 1);
        map.set(key, entryValue);
      }
      return [map, cursor];
    }
    case 7:
      return [additionalInfo === 21 ? true : additionalInfo === 20 ? false : null, cursor];
    default:
      throw new Error("Unsupported CBOR");
  }
}

function concatBytes(left, right) {
  const combined = new Uint8Array(left.length + right.length);
  combined.set(left, 0);
  combined.set(right, left.length);
  return combined;
}

export function constantTimeEquals(left, right) {
  if (left.length !== right.length) {
    return false;
  }
  let diff = 0;
  for (let index = 0; index < left.length; index++) {
    diff |= left[index] ^ right[index];
  }
  return diff === 0;
}
