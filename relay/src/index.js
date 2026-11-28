import { Relay } from "./relay.js";

export { Relay };

const SECURITY_HEADERS = {
  "X-Frame-Options": "DENY",
  "Content-Security-Policy": "frame-ancestors 'none'",
  "X-Content-Type-Options": "nosniff",
  "Referrer-Policy": "no-referrer",
};

// Every request goes to the one Relay object. Only the board, with its token, may open /_board.
export default {
  async fetch(req, env) {
    const url = new URL(req.url);
    if (url.pathname === "/_board" && !(await isBoard(req, env))) return new Response("Unauthorized", { status: 401 });
    const res = await env.RELAY.get(env.RELAY.idFromName("board")).fetch(req);
    if (res.status === 101) return res;
    const out = new Response(res.body, res);
    for (const [name, value] of Object.entries(SECURITY_HEADERS)) out.headers.set(name, value);
    return out;
  },
};

async function isBoard(req, env) {
  if (!env.BOARD_TOKEN || req.headers.get("Upgrade") !== "websocket") return false;
  const got = new TextEncoder().encode(req.headers.get("Authorization") || "");
  const want = new TextEncoder().encode(`Bearer ${env.BOARD_TOKEN}`);
  return got.length === want.length && crypto.subtle.timingSafeEqual(got, want);
}
