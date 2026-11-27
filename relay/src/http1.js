// The board speaks plain HTTP/1.1 on port 80. These turn a browser request into
// raw request bytes, and the board's raw reply back into a Response.

const FORWARD = ["cookie", "content-type", "accept-encoding"];
const DROP = new Set(["connection", "keep-alive", "content-length", "transfer-encoding"]);
const encoder = new TextEncoder();

export async function requestBytes(req, url) {
  const body = new Uint8Array(await req.arrayBuffer());
  let head = `${req.method} ${url.pathname}${url.search} HTTP/1.1\r\nHost: tiny-kvm\r\nConnection: close\r\n`;
  for (const name of FORWARD) {
    const value = req.headers.get(name);
    if (value) head += `${name}: ${value}\r\n`;
  }
  if (body.length || req.method === "POST") head += `Content-Length: ${body.length}\r\n`;
  return concat(encoder.encode(head + "\r\n"), body);
}

// Collects the board's reply. The board keeps the connection open after it answers,
// so the reply is complete when Content-Length bytes of body have arrived.
export class ResponseReader {
  constructor() {
    this.buf = new Uint8Array(0);
    this.status = 0;
  }

  // Returns true when the whole reply is in.
  push(chunk) {
    this.buf = concat(this.buf, chunk);
    if (!this.status) this.readHead();
    return this.status > 0 && this.length !== null && this.buf.length - this.bodyAt >= this.length;
  }

  get started() {
    return this.status > 0;
  }

  // The cookie gets Secure: through the relay the page is always HTTPS.
  response() {
    const end = this.length === null ? this.buf.length : this.bodyAt + this.length;
    const empty = this.status === 204 || this.status === 304;
    const headers = new Headers();
    for (const [name, value] of this.headers) {
      headers.append(name, name.toLowerCase() === "set-cookie" ? `${value}; Secure` : value);
    }
    return new Response(empty ? null : this.buf.slice(this.bodyAt, end), {
      status: this.status,
      headers,
      // The board sends some files gzipped already. Pass them through as they are.
      encodeBody: headers.has("content-encoding") ? "manual" : "automatic",
    });
  }

  readHead() {
    const end = indexOfBlankLine(this.buf);
    if (end < 0) return;
    const [statusLine, ...lines] = new TextDecoder().decode(this.buf.subarray(0, end)).split("\r\n");
    this.headers = [];
    let length = null;
    for (const line of lines) {
      const colon = line.indexOf(":");
      if (colon <= 0) continue;
      const name = line.slice(0, colon).trim();
      const value = line.slice(colon + 1).trim();
      if (name.toLowerCase() === "content-length") length = parseInt(value, 10);
      if (!DROP.has(name.toLowerCase())) this.headers.push([name, value]);
    }
    this.length = Number.isFinite(length) ? length : null;
    this.bodyAt = end + 4;
    this.status = parseInt(statusLine.split(" ")[1], 10) || 502;
  }
}

function indexOfBlankLine(b) {
  for (let i = 0; i + 3 < b.length; i++) {
    if (b[i] === 13 && b[i + 1] === 10 && b[i + 2] === 13 && b[i + 3] === 10) return i;
  }
  return -1;
}

function concat(a, b) {
  const out = new Uint8Array(a.length + b.length);
  out.set(a, 0);
  out.set(b, a.length);
  return out;
}
