import { Relay } from "./relay.js";

export { Relay };

const SECURITY_HEADERS = {
  "X-Frame-Options": "DENY",
  "Content-Security-Policy": "frame-ancestors 'none'",
  "X-Content-Type-Options": "nosniff",
  "Referrer-Policy": "no-referrer",
};

const textEncoder = new TextEncoder();

export default {
  async fetch(request, env) {
    const url = new URL(request.url);
    if (url.pathname === "/_board" && !(await isAuthorizedBoard(request, env))) {
      return new Response("Unauthorized", { status: 401 });
    }

    const relayStub = env.RELAY.get(env.RELAY.idFromName("board"));
    const response = await relayStub.fetch(request);
    if (response.status === 101) {
      return response;
    }

    const securedResponse = new Response(response.body, response);
    for (const [name, value] of Object.entries(SECURITY_HEADERS)) {
      securedResponse.headers.set(name, value);
    }
    return securedResponse;
  },
};

async function isAuthorizedBoard(request, env) {
  if (!env.BOARD_TOKEN || request.headers.get("Upgrade") !== "websocket") {
    return false;
  }

  const provided = textEncoder.encode(request.headers.get("Authorization") || "");
  const expected = textEncoder.encode(`Bearer ${env.BOARD_TOKEN}`);
  return provided.length === expected.length && crypto.subtle.timingSafeEqual(provided, expected);
}
