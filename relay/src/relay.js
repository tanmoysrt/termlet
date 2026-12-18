import { DurableObject } from "cloudflare:workers";
import { RelayAuth, jsonResponse } from "./auth.js";
import {
  FIRST_HTTP_STREAM,
  FRAME_TYPE,
  decodeFrame,
  encodeFrame,
  splitDataFrames,
} from "./frames.js";
import { HttpResponseReader, serializeHttpRequest } from "./http1.js";
import { renderAddPasskeyPage, renderOfflinePage, renderSignInPage } from "./pages/templates.js";

const HTTP_TIMEOUT_MS = 20_000;
const MAX_CONCURRENT_HTTP_STREAMS = 4;
const MAX_REQUEST_BODY_BYTES = 16 * 1024;
const OFFLINE_MESSAGE = "termlet is offline";

const textDecoder = new TextDecoder();

/**
 * Durable Object pairing one ESP32 board WebSocket ("board") with authenticated browser
 * terminal WebSockets ("term") and tunneled HTTP/1.1 requests.
 */
export class Relay extends DurableObject {
  constructor(ctx, env) {
    super(ctx, env);
    this.auth = new RelayAuth(ctx.storage, this);
    this.pendingHttp = new Map();
    this.activeHttpCount = 0;
    this.httpWaitQueue = [];
    this.nextHttpStreamId = FIRST_HTTP_STREAM;
  }

  async fetch(request) {
    const url = new URL(request.url);

    if (url.pathname === "/_board") {
      return this.acceptBoardConnection();
    }
    if (url.pathname.startsWith("/_auth/")) {
      return this.auth.handleRequest(request, url);
    }

    // The target installer script contains no secrets so it can be fetched directly via curl.
    if (url.pathname === "/target.sh" && request.method === "GET") {
      return this.getBoardSocket() ? this.proxyHttpRequest(request, url) : buildOfflineResponse(url);
    }

    const session = await this.auth.resolveSession(request);
    if (!session) {
      return this.handleUnauthenticatedRequest(request, url);
    }
    if (!this.getBoardSocket()) {
      return buildOfflineResponse(url);
    }
    if (url.pathname === "/ws") {
      return this.acceptTerminalConnection(request, url, session);
    }
    if (request.method !== "GET" && request.method !== "HEAD" && request.headers.get("Origin") !== url.origin) {
      return jsonResponse({ error: "Bad origin" }, 403);
    }

    return this.proxyHttpRequest(request, url);
  }

  async handleUnauthenticatedRequest(request, url) {
    const wantsHtmlPage =
      request.method === "GET" && !url.pathname.startsWith("/api/") && url.pathname !== "/ws";
    if (!wantsHtmlPage) {
      return jsonResponse({ error: "Sign in first" }, 401);
    }

    const showEnrollment = url.pathname === "/add" || !(await this.auth.hasPasskeys());
    return buildHtmlResponse(showEnrollment ? renderAddPasskeyPage() : renderSignInPage());
  }

  acceptBoardConnection() {
    for (const previous of this.ctx.getWebSockets("board")) {
      safeCloseWebSocket(previous, 1012, "replaced");
    }
    this.dropAllClientStreams();

    const { 0: client, 1: server } = new WebSocketPair();
    this.ctx.acceptWebSocket(server, ["board"]);
    return new Response(null, { status: 101, webSocket: client });
  }

  acceptTerminalConnection(request, url, session) {
    if (request.headers.get("Upgrade") !== "websocket") {
      return new Response("Expected a WebSocket", { status: 426 });
    }
    if (request.headers.get("Origin") !== url.origin) {
      return new Response("Bad origin", { status: 403 });
    }

    const streamId = this.allocateTerminalStreamId();
    const { 0: client, 1: server } = new WebSocketPair();
    this.ctx.acceptWebSocket(server, ["term"]);
    server.serializeAttachment({ id: streamId, session: session.key });

    this.getBoardSocket().send(encodeFrame(FRAME_TYPE.TERM_OPEN, streamId));
    return new Response(null, { status: 101, webSocket: client });
  }

  async proxyHttpRequest(request, url) {
    if (Number(request.headers.get("Content-Length") || 0) > MAX_REQUEST_BODY_BYTES) {
      return new Response("Too large", { status: 413 });
    }

    const rawRequest = await serializeHttpRequest(request, url);
    if (rawRequest.length > MAX_REQUEST_BODY_BYTES + 4096) {
      return new Response("Too large", { status: 413 });
    }

    await this.acquireHttpSlot();
    const board = this.getBoardSocket();
    if (!board) {
      this.releaseHttpSlot();
      return buildOfflineResponse(url);
    }

    const streamId = this.allocateHttpStreamId();
    const reader = new HttpResponseReader();

    const responsePromise = new Promise((resolve) => {
      let finished = false;
      const complete = (response) => {
        if (finished) {
          return;
        }
        finished = true;
        clearTimeout(timeoutId);
        this.pendingHttp.delete(streamId);
        this.releaseHttpSlot();
        resolve(response);
      };

      const timeoutId = setTimeout(() => {
        this.getBoardSocket()?.send(encodeFrame(FRAME_TYPE.CLOSE, streamId));
        complete(new Response("termlet did not answer", { status: 504 }));
      }, HTTP_TIMEOUT_MS);

      this.pendingHttp.set(streamId, {
        onFrame: (frame) => {
          if (frame.type === FRAME_TYPE.DATA && reader.push(frame.payload)) {
            this.getBoardSocket()?.send(encodeFrame(FRAME_TYPE.CLOSE, streamId));
            complete(reader.toResponse());
          } else if (frame.type === FRAME_TYPE.CLOSE) {
            complete(
              reader.hasHeaders
                ? reader.toResponse()
                : new Response("termlet closed the request", { status: 502 }),
            );
          }
        },
        onBoardDisconnected: () => complete(buildOfflineResponse(url)),
      });
    });

    board.send(encodeFrame(FRAME_TYPE.HTTP_OPEN, streamId));
    for (const frame of splitDataFrames(streamId, rawRequest)) {
      board.send(frame);
    }

    return responsePromise;
  }

  webSocketMessage(socket, message) {
    if (this.isBoardSocket(socket)) {
      this.handleBoardMessage(message);
      return;
    }

    const board = this.getBoardSocket();
    if (!board) {
      safeCloseWebSocket(socket, 4503, OFFLINE_MESSAGE);
      return;
    }

    const { id } = socket.deserializeAttachment();
    const frameType = typeof message === "string" ? FRAME_TYPE.TERM_TEXT : FRAME_TYPE.TERM_BIN;
    board.send(encodeFrame(frameType, id, message));
  }

  webSocketClose(socket, code, reason) {
    safeCloseWebSocket(socket, code, reason);
    this.handleSocketClosed(socket);
  }

  webSocketError(socket) {
    this.handleSocketClosed(socket);
  }

  handleSocketClosed(socket) {
    if (!this.isBoardSocket(socket)) {
      const { id } = socket.deserializeAttachment();
      this.getBoardSocket()?.send(encodeFrame(FRAME_TYPE.CLOSE, id));
      return;
    }

    if (!this.getBoardSocket(socket)) {
      this.dropAllClientStreams();
    }
  }

  handleBoardMessage(message) {
    if (typeof message === "string") {
      return;
    }

    const frame = decodeFrame(message);
    if (!frame) {
      return;
    }

    if (frame.type === FRAME_TYPE.CONTROL) {
      try {
        this.handleBoardControl(JSON.parse(textDecoder.decode(frame.payload)));
      } catch {
        // Ignore malformed control payloads.
      }
      return;
    }

    if (frame.streamId >= FIRST_HTTP_STREAM) {
      this.pendingHttp.get(frame.streamId)?.onFrame(frame);
      return;
    }

    const terminalSocket = this.findTerminalSocket(frame.streamId);
    if (!terminalSocket) {
      if (frame.type !== FRAME_TYPE.CLOSE) {
        this.getBoardSocket()?.send(encodeFrame(FRAME_TYPE.CLOSE, frame.streamId));
      }
      return;
    }

    if (frame.type === FRAME_TYPE.TERM_BIN) {
      terminalSocket.send(frame.payload);
    } else if (frame.type === FRAME_TYPE.TERM_TEXT) {
      terminalSocket.send(textDecoder.decode(frame.payload));
    } else if (frame.type === FRAME_TYPE.CLOSE) {
      safeCloseWebSocket(terminalSocket, 4401, textDecoder.decode(frame.payload) || "closed");
    }
  }

  async handleBoardControl(command) {
    if (command.cmd === "reset") {
      await this.auth.resetAll();
      this.notifyBoard({ event: "reset" });
      return;
    }

    if (command.cmd === "code") {
      const existing = await this.ctx.storage.list({ prefix: "pk:", limit: 1 });
      const firstPasskey = existing.values().next().value;
      const payload = firstPasskey
        ? { event: "enrolled", name: firstPasskey.name }
        : await this.auth.createEnrollmentCode(30);
      this.notifyBoard(payload);
    }
  }

  notifyBoard(payload) {
    this.getBoardSocket()?.send(encodeFrame(FRAME_TYPE.CONTROL, 0, JSON.stringify(payload)));
  }

  isBoardOnline() {
    return Boolean(this.getBoardSocket());
  }

  closeTerminals(sessionKey) {
    const board = this.getBoardSocket();
    for (const socket of this.ctx.getWebSockets("term")) {
      const attachment = socket.deserializeAttachment();
      if (!sessionKey || attachment?.session === sessionKey) {
        if (attachment?.id) {
          board?.send(encodeFrame(FRAME_TYPE.CLOSE, attachment.id));
        }
        safeCloseWebSocket(socket, 4401, "Signed out");
      }
    }
  }

  dropAllClientStreams() {
    for (const socket of this.ctx.getWebSockets("term")) {
      safeCloseWebSocket(socket, 4503, OFFLINE_MESSAGE);
    }
    for (const pending of [...this.pendingHttp.values()]) {
      pending.onBoardDisconnected();
    }
  }

  getBoardSocket(excludingSocket) {
    return this.ctx
      .getWebSockets("board")
      .find((socket) => socket !== excludingSocket && socket.readyState === WebSocket.OPEN);
  }

  isBoardSocket(socket) {
    return this.ctx.getTags(socket).includes("board");
  }

  findTerminalSocket(streamId) {
    return this.ctx
      .getWebSockets("term")
      .find((socket) => socket.deserializeAttachment()?.id === streamId);
  }

  allocateTerminalStreamId() {
    const usedIds = new Set(
      this.ctx.getWebSockets("term").map((socket) => socket.deserializeAttachment()?.id),
    );
    let streamId = 1;
    while (usedIds.has(streamId)) {
      streamId += 1;
    }
    return streamId;
  }

  allocateHttpStreamId() {
    const streamId = this.nextHttpStreamId;
    this.nextHttpStreamId = streamId >= 0xffff ? FIRST_HTTP_STREAM : streamId + 1;
    return streamId;
  }

  async acquireHttpSlot() {
    while (this.activeHttpCount >= MAX_CONCURRENT_HTTP_STREAMS) {
      await new Promise((resolve) => this.httpWaitQueue.push(resolve));
    }
    this.activeHttpCount += 1;
  }

  releaseHttpSlot() {
    this.activeHttpCount -= 1;
    this.httpWaitQueue.shift()?.();
  }
}

function buildOfflineResponse(url) {
  if (url.pathname.startsWith("/api/")) {
    return jsonResponse({ error: OFFLINE_MESSAGE }, 503);
  }
  return buildHtmlResponse(renderOfflinePage(), 503, { "Retry-After": "10" });
}

function buildHtmlResponse(html, status = 200, extraHeaders = {}) {
  return new Response(html, {
    status,
    headers: {
      "Content-Type": "text/html; charset=utf-8",
      "Cache-Control": "no-store",
      ...extraHeaders,
    },
  });
}

function safeCloseWebSocket(socket, code, reason) {
  try {
    socket.close(code, reason);
  } catch {
    // Socket already closed.
  }
}
