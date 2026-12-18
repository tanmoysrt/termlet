/**
 * Binary multiplexing protocol between the Cloudflare Relay and the ESP32 board.
 *
 * Wire format per WebSocket binary message:
 *   [type: uint8][streamId: uint16 big-endian][payload: bytes]
 *
 * Stream ID partitioning:
 *   0           Relay/board control JSON frames
 *   1..1023     Interactive terminal streams
 *   1024..65535 Tunneled HTTP/1.1 request/response streams
 */

export const FRAME_TYPE = Object.freeze({
  HTTP_OPEN: 1,
  DATA: 2,
  CLOSE: 3,
  TERM_OPEN: 4,
  TERM_BIN: 5,
  TERM_TEXT: 6,
  CONTROL: 7,
});

export const FIRST_HTTP_STREAM = 1024;
export const MAX_PAYLOAD_BYTES = 1024;

const FRAME_HEADER_BYTES = 3;
const textEncoder = new TextEncoder();

export function encodeFrame(type, streamId, payload = new Uint8Array(0)) {
  const bytes = typeof payload === "string" ? textEncoder.encode(payload) : new Uint8Array(payload);
  const frame = new Uint8Array(FRAME_HEADER_BYTES + bytes.length);
  frame[0] = type;
  frame[1] = (streamId >> 8) & 0xff;
  frame[2] = streamId & 0xff;
  frame.set(bytes, FRAME_HEADER_BYTES);
  return frame;
}

export function decodeFrame(message) {
  const bytes = new Uint8Array(message);
  if (bytes.length < FRAME_HEADER_BYTES) {
    return null;
  }

  return {
    type: bytes[0],
    streamId: (bytes[1] << 8) | bytes[2],
    payload: bytes.subarray(FRAME_HEADER_BYTES),
  };
}

export function* splitDataFrames(streamId, bytes) {
  for (let offset = 0; offset < bytes.length; offset += MAX_PAYLOAD_BYTES) {
    yield encodeFrame(FRAME_TYPE.DATA, streamId, bytes.subarray(offset, offset + MAX_PAYLOAD_BYTES));
  }
}
