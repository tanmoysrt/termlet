import test from "node:test";
import assert from "node:assert/strict";
import {
  FIRST_HTTP_STREAM,
  FRAME_TYPE,
  MAX_PAYLOAD_BYTES,
  decodeFrame,
  encodeFrame,
  splitDataFrames,
} from "../src/frames.js";
import { HttpResponseReader, serializeHttpRequest } from "../src/http1.js";
import {
  base64Url,
  decodeCbor,
  derSignatureToRaw,
  extractChallenge,
  sha256,
  verifyAssertion,
} from "../src/webauthn.js";

test("frames: round-trip encoding preserves big-endian stream ID and payload", () => {
  const frame = encodeFrame(FRAME_TYPE.TERM_TEXT, 0x0402, "p42");
  const decoded = decodeFrame(frame);

  assert.equal(decoded.type, FRAME_TYPE.TERM_TEXT);
  assert.equal(decoded.streamId, 0x0402);
  assert.equal(new TextDecoder().decode(decoded.payload), "p42");
  assert.equal(decodeFrame(new Uint8Array([1, 2])), null);
});

test("frames: splitDataFrames chunks large payloads into MAX_PAYLOAD_BYTES frames", () => {
  const payload = new Uint8Array(MAX_PAYLOAD_BYTES * 2 + 17).fill(0x5a);
  const frames = [...splitDataFrames(FIRST_HTTP_STREAM, payload)];

  assert.equal(frames.length, 3);
  const decoded = frames.map(decodeFrame);
  assert.deepEqual(
    decoded.map((frame) => frame.payload.length),
    [MAX_PAYLOAD_BYTES, MAX_PAYLOAD_BYTES, 17],
  );
  assert.ok(decoded.every((frame) => frame.streamId === FIRST_HTTP_STREAM && frame.type === FRAME_TYPE.DATA));
});

test("http1: serializeHttpRequest forwards safe headers and strips cookies", async () => {
  const request = new Request("https://termlet.workers.dev/api/wol?x=1", {
    method: "POST",
    headers: {
      "Content-Type": "application/x-www-form-urlencoded",
      "Accept-Encoding": "gzip",
      Cookie: "__Host-termlet=secret",
      Authorization: "Bearer nope",
    },
    body: "mac=aa:bb:cc:dd:ee:ff",
  });

  const serialized = new TextDecoder().decode(await serializeHttpRequest(request, new URL(request.url)));
  assert.match(serialized, /^POST \/api\/wol\?x=1 HTTP\/1\.1\r\n/);
  assert.match(serialized, /content-type: application\/x-www-form-urlencoded\r\n/i);
  assert.match(serialized, /Content-Length: 21\r\n/);
  assert.ok(!serialized.includes("secret"));
  assert.ok(!serialized.includes("nope"));
  assert.ok(serialized.endsWith("\r\n\r\nmac=aa:bb:cc:dd:ee:ff"));
});

test("http1: HttpResponseReader completes incrementally and strips hop-by-hop headers", async () => {
  const reader = new HttpResponseReader();
  const encoder = new TextEncoder();

  const rawPart1 =
    "HTTP/1.1 200 OK\r\n" +
    "Content-Type: application/json\r\n" +
    "Connection: keep-alive\r\n" +
    "Set-Cookie: should=drop\r\n" +
    "Content-Length: 11\r\n\r\n" +
    '{"ok":';
  const rawPart2 = "true}";

  assert.equal(reader.push(encoder.encode(rawPart1)), false);
  assert.equal(reader.hasHeaders, true);
  assert.equal(reader.push(encoder.encode(rawPart2)), true);

  const response = reader.toResponse();
  assert.equal(response.status, 200);
  assert.equal(response.headers.get("content-type"), "application/json");
  assert.equal(response.headers.get("set-cookie"), null);
  assert.equal(response.headers.get("connection"), null);
  assert.equal(await response.text(), '{"ok":true}');
});

test("webauthn: decodeCbor parses maps, negative integers, byte strings, and booleans", () => {
  // CBOR map { 1: 2, 3: -7, "ok": true }
  const cborBytes = new Uint8Array([
    0xa3, // map(3)
    0x01, 0x02, // 1: 2
    0x03, 0x26, // 3: -7
    0x62, 0x6f, 0x6b, 0xf5, // "ok": true
  ]);

  const decoded = decodeCbor(cborBytes);
  assert.equal(decoded.get(1), 2);
  assert.equal(decoded.get(3), -7);
  assert.equal(decoded.get("ok"), true);
});

test("webauthn: verifyAssertion accepts a valid P-256 assertion and rejects counter rollback", async () => {
  const keyPair = await crypto.subtle.generateKey(
    { name: "ECDSA", namedCurve: "P-256" },
    true,
    ["sign", "verify"],
  );
  const publicJwk = await crypto.subtle.exportKey("jwk", keyPair.publicKey);
  const rpId = "termlet.example.workers.dev";
  const origin = `https://${rpId}`;
  const challenge = "test-challenge-123";

  const clientDataBytes = new TextEncoder().encode(
    JSON.stringify({ type: "webauthn.get", challenge, origin }),
  );
  const clientDataJSON = base64Url.encode(clientDataBytes);
  assert.equal(extractChallenge(clientDataJSON), challenge);

  const rpHash = await sha256(rpId);
  const authenticatorData = new Uint8Array(37);
  authenticatorData.set(rpHash, 0);
  authenticatorData[32] = 0x05; // UP | UV
  new DataView(authenticatorData.buffer).setUint32(33, 42);

  const signedPayload = new Uint8Array(authenticatorData.length + 32);
  signedPayload.set(authenticatorData, 0);
  signedPayload.set(await sha256(clientDataBytes), authenticatorData.length);

  const rawSignature = new Uint8Array(
    await crypto.subtle.sign({ name: "ECDSA", hash: "SHA-256" }, keyPair.privateKey, signedPayload),
  );
  const derSignature = encodeRawSignatureToDer(rawSignature);
  assert.deepEqual(derSignatureToRaw(derSignature), rawSignature);

  const passkey = { alg: -7, jwk: publicJwk, count: 10 };
  const assertion = {
    clientDataJSON,
    authenticatorData: base64Url.encode(authenticatorData),
    signature: base64Url.encode(derSignature),
  };

  const nextCount = await verifyAssertion(assertion, passkey, { challenge, origin, rpId });
  assert.equal(nextCount, 42);

  await assert.rejects(
    () => verifyAssertion(assertion, { ...passkey, count: 42 }, { challenge, origin, rpId }),
    /counter went back/i,
  );
});

function encodeRawSignatureToDer(raw64) {
  const encodeInteger = (bytes) => {
    let start = 0;
    while (start < bytes.length - 1 && bytes[start] === 0) start += 1;
    const trimmed = bytes.subarray(start);
    const needsPad = (trimmed[0] & 0x80) !== 0;
    const out = new Uint8Array(2 + (needsPad ? 1 : 0) + trimmed.length);
    out[0] = 0x02;
    out[1] = trimmed.length + (needsPad ? 1 : 0);
    out.set(trimmed, needsPad ? 3 : 2);
    return out;
  };

  const r = encodeInteger(raw64.subarray(0, 32));
  const s = encodeInteger(raw64.subarray(32, 64));
  const der = new Uint8Array(2 + r.length + s.length);
  der[0] = 0x30;
  der[1] = r.length + s.length;
  der.set(r, 2);
  der.set(s, 2 + r.length);
  return der;
}
