// Frames between the relay and the board, sent as binary WebSocket messages:
// [type u8][stream u16, big endian][payload]
// HTTP streams use ids 1024 and up. Terminal streams use 1 to 1023.
export const T = {
  HTTP_OPEN: 1, // relay -> board: open a loopback connection to port 80
  DATA: 2, // both ways: raw HTTP bytes of a stream
  CLOSE: 3, // both ways: the stream is done; payload is an optional reason
  TERM_OPEN: 4, // relay -> board: a signed-in browser opened the terminal
  TERM_BIN: 5, // both ways: terminal bytes
  TERM_TEXT: 6, // both ways: control messages (latency pings and replies)
  CONTROL: 7, // both ways, stream 0: setup messages as JSON (see Relay.control)
};

export const FIRST_HTTP_STREAM = 1024;
// The board reads frames into RAM, so keep each one small.
export const MAX_PAYLOAD = 1024;

const encoder = new TextEncoder();

export function encode(type, stream, payload = new Uint8Array(0)) {
  const bytes = typeof payload === "string" ? encoder.encode(payload) : new Uint8Array(payload);
  const out = new Uint8Array(3 + bytes.length);
  out[0] = type;
  out[1] = stream >> 8;
  out[2] = stream & 0xff;
  out.set(bytes, 3);
  return out;
}

export function decode(message) {
  const b = new Uint8Array(message);
  if (b.length < 3) return null;
  return { type: b[0], stream: (b[1] << 8) | b[2], payload: b.subarray(3) };
}

// Split bytes into DATA frames of at most MAX_PAYLOAD.
export function* dataFrames(stream, bytes) {
  for (let at = 0; at < bytes.length; at += MAX_PAYLOAD) {
    yield encode(T.DATA, stream, bytes.subarray(at, at + MAX_PAYLOAD));
  }
}
