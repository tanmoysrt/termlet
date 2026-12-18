/**
 * Translates between Fetch API Request/Response objects and raw HTTP/1.1 byte streams
 * understood by the ESP32 loopback WebServer on port 80.
 *
 * Session cookies stay on the relay: the board trusts every request arriving over loopback.
 */

const FORWARDED_REQUEST_HEADERS = ["content-type", "accept-encoding", "if-none-match"];
const STRIPPED_RESPONSE_HEADERS = new Set([
  "connection",
  "keep-alive",
  "content-length",
  "transfer-encoding",
  "set-cookie",
]);

const textEncoder = new TextEncoder();
const textDecoder = new TextDecoder();

export async function serializeHttpRequest(request, url) {
  const body = new Uint8Array(await request.arrayBuffer());
  let headerLines = `${request.method} ${url.pathname}${url.search} HTTP/1.1\r\n`;
  headerLines += "Host: termlet\r\n";
  headerLines += "Connection: close\r\n";

  for (const name of FORWARDED_REQUEST_HEADERS) {
    const value = request.headers.get(name);
    if (value) {
      headerLines += `${name}: ${value}\r\n`;
    }
  }

  if (body.length > 0 || request.method === "POST") {
    headerLines += `Content-Length: ${body.length}\r\n`;
  }

  return concatBytes(textEncoder.encode(`${headerLines}\r\n`), body);
}

/**
 * Incrementally parses a raw HTTP/1.1 response streamed from the board.
 * Signals completion as soon as Content-Length body bytes arrive so the stream can close
 * without waiting for the ESP32 WebServer's keep-alive timeout.
 */
export class HttpResponseReader {
  constructor() {
    this.buffer = new Uint8Array(0);
    this.status = 0;
    this.headers = [];
    this.contentLength = null;
    this.bodyOffset = 0;
  }

  get hasHeaders() {
    return this.status > 0;
  }

  push(chunk) {
    this.buffer = concatBytes(this.buffer, chunk);
    if (!this.hasHeaders) {
      this.parseHeaders();
    }

    return (
      this.hasHeaders &&
      this.contentLength !== null &&
      this.buffer.length - this.bodyOffset >= this.contentLength
    );
  }

  toResponse() {
    const bodyEnd =
      this.contentLength === null ? this.buffer.length : this.bodyOffset + this.contentLength;
    const isEmptyBody = this.status === 204 || this.status === 304;
    const responseHeaders = new Headers();

    for (const [name, value] of this.headers) {
      responseHeaders.append(name, value);
    }

    return new Response(isEmptyBody ? null : this.buffer.slice(this.bodyOffset, bodyEnd), {
      status: this.status,
      headers: responseHeaders,
      // Preserve pre-compressed gzip assets served directly from LittleFS.
      encodeBody: responseHeaders.has("content-encoding") ? "manual" : "automatic",
    });
  }

  parseHeaders() {
    const headerEnd = findHeaderTerminator(this.buffer);
    if (headerEnd < 0) {
      return;
    }

    const headerText = textDecoder.decode(this.buffer.subarray(0, headerEnd));
    const [statusLine, ...headerLines] = headerText.split("\r\n");

    this.headers = [];
    let parsedLength = null;

    for (const line of headerLines) {
      const colonIndex = line.indexOf(":");
      if (colonIndex <= 0) {
        continue;
      }

      const name = line.slice(0, colonIndex).trim();
      const value = line.slice(colonIndex + 1).trim();
      const lowerName = name.toLowerCase();

      if (lowerName === "content-length") {
        parsedLength = Number.parseInt(value, 10);
      }
      if (!STRIPPED_RESPONSE_HEADERS.has(lowerName)) {
        this.headers.push([name, value]);
      }
    }

    this.contentLength = Number.isFinite(parsedLength) ? parsedLength : null;
    this.bodyOffset = headerEnd + 4;
    this.status = Number.parseInt(statusLine.split(" ")[1], 10) || 502;
  }
}

function findHeaderTerminator(bytes) {
  for (let index = 0; index + 3 < bytes.length; index++) {
    if (
      bytes[index] === 13 &&
      bytes[index + 1] === 10 &&
      bytes[index + 2] === 13 &&
      bytes[index + 3] === 10
    ) {
      return index;
    }
  }
  return -1;
}

function concatBytes(left, right) {
  const combined = new Uint8Array(left.length + right.length);
  combined.set(left, 0);
  combined.set(right, left.length);
  return combined;
}
