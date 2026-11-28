import { DurableObject } from "cloudflare:workers";
import { T, FIRST_HTTP_STREAM, encode, decode, dataFrames } from "./frames.js";
import { requestBytes, ResponseReader } from "./http1.js";
import { Auth, json } from "./auth.js";
import { signInPage, addPasskeyPage, offlinePage } from "./pages.js";

const HTTP_TIMEOUT_MS = 20000;
// The board's web server answers one request at a time. Keep a few in flight, queue the rest.
const MAX_HTTP_STREAMS = 4;
const MAX_BODY = 16 * 1024;
const OFFLINE = "tiny-kvm is offline";

// One board and the browsers that talk to it. The board and each terminal are hibernatable
// WebSockets: the board's socket has the tag "board", terminals have "term", their stream id and
// session in the attachment. Pending HTTP requests live in memory; they keep the object awake.
export class Relay extends DurableObject {
  constructor(ctx, env) {
    super(ctx, env);
    this.auth = new Auth(ctx.storage, this);
    this.http = new Map();
    this.active = 0;
    this.waiting = [];
    this.nextHttp = FIRST_HTTP_STREAM;
  }

  async fetch(req) {
    const url = new URL(req.url);
    if (url.pathname === "/_board") return this.acceptBoard();
    if (url.pathname.startsWith("/_auth/")) return this.auth.handle(req, url);
    // The target's installer holds no secrets: it is fetched with curl, without a session.
    if (url.pathname === "/target.sh" && req.method === "GET") return this.board() ? this.proxy(req, url) : offline(url);
    const session = await this.auth.session(req);
    if (!session) return this.signedOut(req, url);
    if (!this.board()) return offline(url);
    if (url.pathname === "/ws") return this.openTerminal(req, url, session);
    return this.proxy(req, url);
  }

  // Pages get the sign-in page, or Add a passkey while there is none yet. Everything else gets 401.
  async signedOut(req, url) {
    const wantsPage = req.method === "GET" && !url.pathname.startsWith("/api/") && url.pathname !== "/ws";
    if (!wantsPage) return json({ error: "Sign in first" }, 401);
    const add = url.pathname === "/add" || !(await this.auth.hasPasskeys());
    return html(add ? addPasskeyPage() : signInPage());
  }

  // A new board connection replaces the old one: the board rebooted or reconnected.
  acceptBoard() {
    for (const old of this.ctx.getWebSockets("board")) safeClose(old, 1012, "replaced");
    this.dropAll();
    const { 0: client, 1: server } = new WebSocketPair();
    this.ctx.acceptWebSocket(server, ["board"]);
    return new Response(null, { status: 101, webSocket: client });
  }

  openTerminal(req, url, session) {
    if (req.headers.get("Upgrade") !== "websocket") return new Response("Expected a WebSocket", { status: 426 });
    if (req.headers.get("Origin") !== url.origin) return new Response("Bad origin", { status: 403 });
    const id = this.freeTerminalId();
    const { 0: client, 1: server } = new WebSocketPair();
    this.ctx.acceptWebSocket(server, ["term"]);
    server.serializeAttachment({ id, session: session.key });
    this.board().send(encode(T.TERM_OPEN, id));
    return new Response(null, { status: 101, webSocket: client });
  }

  async proxy(req, url) {
    if (Number(req.headers.get("Content-Length") || 0) > MAX_BODY) return new Response("Too large", { status: 413 });
    const bytes = await requestBytes(req, url);
    if (bytes.length > MAX_BODY + 4096) return new Response("Too large", { status: 413 });
    await this.slot();
    const board = this.board();
    if (!board) {
      this.release();
      return offline(url);
    }
    const id = this.newHttpId();
    const reader = new ResponseReader();
    const reply = new Promise((resolve) => {
      const finish = (res) => {
        clearTimeout(timer);
        this.http.delete(id);
        this.release();
        resolve(res);
      };
      const timer = setTimeout(() => {
        this.board()?.send(encode(T.CLOSE, id));
        finish(new Response("tiny-kvm did not answer", { status: 504 }));
      }, HTTP_TIMEOUT_MS);
      this.http.set(id, {
        frame: (f) => {
          if (f.type === T.DATA && reader.push(f.payload)) {
            this.board()?.send(encode(T.CLOSE, id));
            finish(reader.response());
          } else if (f.type === T.CLOSE) {
            finish(reader.started ? reader.response() : new Response("tiny-kvm closed the request", { status: 502 }));
          }
        },
        drop: () => finish(offline(url)),
      });
    });
    board.send(encode(T.HTTP_OPEN, id));
    for (const frame of dataFrames(id, bytes)) board.send(frame);
    return reply;
  }

  webSocketMessage(ws, message) {
    if (this.isBoard(ws)) return this.fromBoard(message);
    const board = this.board();
    if (!board) return safeClose(ws, 4503, OFFLINE);
    const { id } = ws.deserializeAttachment();
    const type = typeof message === "string" ? T.TERM_TEXT : T.TERM_BIN;
    board.send(encode(type, id, message));
  }

  webSocketClose(ws, code, reason) {
    safeClose(ws, code, reason);
    this.closed(ws);
  }

  webSocketError(ws) {
    this.closed(ws);
  }

  closed(ws) {
    if (!this.isBoard(ws)) return this.board()?.send(encode(T.CLOSE, ws.deserializeAttachment().id));
    if (!this.board(ws)) this.dropAll();
  }

  fromBoard(message) {
    if (typeof message === "string") return;
    const f = decode(message);
    if (!f) return;
    if (f.type === T.CONTROL) return this.control(JSON.parse(new TextDecoder().decode(f.payload)));
    if (f.stream >= FIRST_HTTP_STREAM) return this.http.get(f.stream)?.frame(f);
    const ws = this.terminal(f.stream);
    if (!ws) {
      if (f.type !== T.CLOSE) this.board()?.send(encode(T.CLOSE, f.stream));
      return;
    }
    if (f.type === T.TERM_BIN) ws.send(f.payload);
    else if (f.type === T.TERM_TEXT) ws.send(new TextDecoder().decode(f.payload));
    else if (f.type === T.CLOSE) safeClose(ws, 4401, new TextDecoder().decode(f.payload) || "closed");
  }

  // Setup messages from the board. "reset" after a fresh deploy; "code" while it waits for the
  // first passkey (or learns that one was already added).
  async control(msg) {
    if (msg.cmd === "reset") {
      await this.auth.reset();
      return this.notify({ event: "reset" });
    }
    if (msg.cmd === "code") {
      const first = (await this.ctx.storage.list({ prefix: "pk:", limit: 1 })).values().next().value;
      return this.notify(first ? { event: "enrolled", name: first.name } : await this.auth.newCode(30));
    }
  }

  notify(msg) {
    this.board()?.send(encode(T.CONTROL, 0, JSON.stringify(msg)));
  }

  online() {
    return !!this.board();
  }

  // Close the terminals of one session, or all of them.
  closeTerminals(sessionKey) {
    for (const ws of this.ctx.getWebSockets("term")) {
      if (!sessionKey || ws.deserializeAttachment()?.session === sessionKey) safeClose(ws, 4401, "Signed out");
    }
  }

  // The board is gone: end every terminal and pending request.
  dropAll() {
    for (const ws of this.ctx.getWebSockets("term")) safeClose(ws, 4503, OFFLINE);
    for (const pending of [...this.http.values()]) pending.drop();
  }

  // The open board socket, other than `except` (a socket that is closing).
  board(except) {
    return this.ctx.getWebSockets("board").find((ws) => ws !== except && ws.readyState === WebSocket.OPEN);
  }

  isBoard(ws) {
    return this.ctx.getTags(ws).includes("board");
  }

  terminal(id) {
    return this.ctx.getWebSockets("term").find((ws) => ws.deserializeAttachment()?.id === id);
  }

  freeTerminalId() {
    const used = new Set(this.ctx.getWebSockets("term").map((ws) => ws.deserializeAttachment()?.id));
    let id = 1;
    while (used.has(id)) id++;
    return id;
  }

  newHttpId() {
    const id = this.nextHttp;
    this.nextHttp = id >= 0xffff ? FIRST_HTTP_STREAM : id + 1;
    return id;
  }

  async slot() {
    while (this.active >= MAX_HTTP_STREAMS) await new Promise((r) => this.waiting.push(r));
    this.active++;
  }

  release() {
    this.active--;
    this.waiting.shift()?.();
  }
}

function offline(url) {
  if (url.pathname.startsWith("/api/")) return json({ error: OFFLINE }, 503);
  return html(offlinePage(), 503, { "Retry-After": "10" });
}

function html(body, status = 200, headers = {}) {
  return new Response(body, { status, headers: { "Content-Type": "text/html; charset=utf-8", "Cache-Control": "no-store", ...headers } });
}

function safeClose(ws, code, reason) {
  try {
    ws.close(code, reason);
  } catch {
    // Already closed.
  }
}
