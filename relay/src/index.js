import { Relay } from "./relay.js";

export { Relay };

// Every request goes to the one Relay object. Only the board, with its token, may open /_board.
export default {
  async fetch(req, env) {
    const url = new URL(req.url);
    if (url.pathname === "/_board" && !(await isBoard(req, env))) return new Response("Unauthorized", { status: 401 });
    return env.RELAY.get(env.RELAY.idFromName("board")).fetch(req);
  },
};

async function isBoard(req, env) {
  if (!env.BOARD_TOKEN || req.headers.get("Upgrade") !== "websocket") return false;
  const got = new TextEncoder().encode(req.headers.get("Authorization") || "");
  const want = new TextEncoder().encode(`Bearer ${env.BOARD_TOKEN}`);
  return got.length === want.length && crypto.subtle.timingSafeEqual(got, want);
}
