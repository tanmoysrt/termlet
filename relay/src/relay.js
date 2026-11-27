import { DurableObject } from "cloudflare:workers";
import { T, FIRST_HTTP_STREAM, encode, decode, dataFrames } from "./frames.js";
import { requestBytes, ResponseReader } from "./http1.js";

const HTTP_TIMEOUT_MS = 20000;
// The board's web server answers one request at a time. Keep a few in flight, queue the rest.
const MAX_HTTP_STREAMS = 4;
const OFFLINE = "tiny-kvm is offline";

// One board and the browsers that talk to it. The board and each terminal are hibernatable
// WebSockets: the board's socket has the tag "board", terminals have "term" and their stream id
// in the attachment. Pending HTTP requests live in memory; they keep the object awake.
export class Relay extends DurableObject {
  constructor(ctx, env) {
    super(ctx, env);
    this.http = new Map();
    this.active = 0;
    this.waiting = [];
    this.nextHttp = FIRST_HTTP_STREAM;
  }

  async fetch(req) {
    const url = new URL(req.url);
    if (url.pathname === "/_board") return this.acceptBoard();
    if (!this.board()) return offline(url);
    if (url.pathname === "/ws") return this.openTerminal(req);
    return this.proxy(req, url);
  }

  // A new board connection replaces the old one: the board rebooted or reconnected.
  acceptBoard() {
    for (const old of this.ctx.getWebSockets("board")) safeClose(old, 1012, "replaced");
    this.dropAll();
    const { 0: client, 1: server } = new WebSocketPair();
    this.ctx.acceptWebSocket(server, ["board"]);
    return new Response(null, { status: 101, webSocket: client });
  }

  openTerminal(req) {
    if (req.headers.get("Upgrade") !== "websocket") return new Response("Expected a WebSocket", { status: 426 });
    const id = this.freeTerminalId();
    const { 0: client, 1: server } = new WebSocketPair();
    this.ctx.acceptWebSocket(server, ["term"]);
    server.serializeAttachment({ id });
    this.board().send(encode(T.TERM_OPEN, id, req.headers.get("Cookie") || ""));
    return new Response(null, { status: 101, webSocket: client });
  }

  async proxy(req, url) {
    const bytes = await requestBytes(req, url);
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
    if (f.stream >= FIRST_HTTP_STREAM) return this.http.get(f.stream)?.frame(f);
    const ws = this.terminal(f.stream);
    if (!ws) {
      if (f.type !== T.CLOSE) this.board()?.send(encode(T.CLOSE, f.stream));
      return;
    }
    if (f.type === T.TERM_BIN) ws.send(f.payload);
    else if (f.type === T.TERM_TEXT) ws.send(new TextDecoder().decode(f.payload));
    // The board refused the terminal, most likely because the session is not signed in.
    else if (f.type === T.CLOSE) safeClose(ws, 4401, new TextDecoder().decode(f.payload) || "closed");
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
  if (url.pathname.startsWith("/api/")) return Response.json({ error: OFFLINE }, { status: 503 });
  return new Response(`<!doctype html><meta name="viewport" content="width=device-width,initial-scale=1"><meta http-equiv="refresh" content="10"><title>tiny-kvm</title><p style="font:15px system-ui;margin:48px 16px">${OFFLINE}. It reconnects on its own when it is back on Wi-Fi.</p>`, {
    status: 503,
    headers: { "Content-Type": "text/html; charset=utf-8", "Retry-After": "10" },
  });
}

function safeClose(ws, code, reason) {
  try {
    ws.close(code, reason);
  } catch {
    // Already closed.
  }
}
