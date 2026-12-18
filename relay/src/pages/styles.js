/**
 * Shared styles for pages served directly by the Cloudflare Relay
 * (sign-in, add-passkey, and board-offline). Matches data/ui.css on the board.
 */
export const RELAY_PAGE_CSS = `
:root {
  --bg: #f6f6f4;
  --panel: #fff;
  --raise: #fff;
  --field: #fff;
  --text: #18181b;
  --muted: #71717a;
  --faint: #a1a1aa;
  --dim: #d4d4d8;
  --border: #e7e7e4;
  --btn: #efefec;
  --ring: rgba(24, 24, 27, .08);
  --bad: #dc2626;
  --bad-bg: #fee2e2;
  --go: #22c55e;
  --shadow: 0 1px 2px rgba(0, 0, 0, .04), 0 10px 30px rgba(0, 0, 0, .10);
  color-scheme: light dark;
  font: 14px/1.45 system-ui, -apple-system, "Segoe UI", Roboto, sans-serif;
  color: var(--text);
  -webkit-font-smoothing: antialiased;
}

@media (prefers-color-scheme: dark) {
  :root {
    --bg: #111113;
    --panel: #1a1a1c;
    --raise: #1f1f22;
    --field: #1a1a1c;
    --text: #ececee;
    --muted: #9a9aa2;
    --faint: #6b6b73;
    --dim: #3f3f46;
    --border: #2a2a2e;
    --btn: #27272b;
    --ring: rgba(255, 255, 255, .08);
    --bad: #f87171;
    --bad-bg: #3a1717;
    --go: #16a34a;
    --shadow: 0 1px 2px rgba(0, 0, 0, .4), 0 14px 36px rgba(0, 0, 0, .55);
  }
}

* { box-sizing: border-box; }
html, body { margin: 0; }
body { min-height: 100dvh; background: var(--bg); }
button, input { font: inherit; color: inherit; }
[hidden] { display: none !important; }

.col {
  max-width: 400px;
  margin: 0 auto;
  padding: 12vh 16px 64px;
  display: flex;
  flex-direction: column;
  gap: 16px;
}

h1 { margin: 0; font-size: 18px; line-height: 24px; font-weight: 600; letter-spacing: -.01em; }
h2 { margin: 0; font-size: 16px; font-weight: 600; }
p { margin: 0; }
.muted { color: var(--muted); }

.head { display: flex; flex-direction: column; gap: 4px; }
.logo { display: block; width: 40px; height: 40px; margin-bottom: 12px; }
.logo .tile { fill: var(--text); }
.logo .mark, .logo .go { fill: none; stroke-width: 56; stroke-linecap: round; stroke-linejoin: round; }
.logo .mark { stroke: var(--bg); }
.logo .go { stroke: var(--go); }

.stack { display: flex; flex-direction: column; gap: 8px; }
.btn {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  gap: 6px;
  height: 32px;
  padding: 0 12px;
  border: 0;
  border-radius: 8px;
  background: var(--btn);
  font-size: 13px;
  font-weight: 500;
  cursor: pointer;
  width: 100%;
  white-space: nowrap;
}
.btn.primary { background: var(--text); color: var(--bg); }
.btn svg { width: 16px; height: 16px; }
.btn[disabled] { opacity: .55; cursor: default; }
.btn:focus-visible, .link:focus-visible { outline: 2px solid var(--muted); outline-offset: 2px; }

.code {
  height: 44px;
  width: 100%;
  font: 600 22px ui-monospace, Menlo, Consolas, monospace;
  letter-spacing: .3em;
  text-align: center;
  border: 1px solid var(--border);
  border-radius: 8px;
  background: var(--field);
  outline: 0;
  font-variant-numeric: tabular-nums;
}
.code:focus { border-color: var(--muted); box-shadow: 0 0 0 2px var(--ring); }
.code.err { border-color: var(--bad); box-shadow: 0 0 0 2px var(--bad-bg); }

.err-text { color: var(--bad); font-size: 12px; }
.hint { font-size: 12px; color: var(--muted); }
.wait { display: flex; align-items: center; gap: 8px; font-size: 13px; color: var(--muted); }

.link {
  align-self: flex-start;
  margin-top: -4px;
  border: 0;
  background: none;
  padding: 0;
  font-size: 13px;
  color: var(--muted);
  cursor: pointer;
  text-decoration: underline;
  text-underline-offset: 3px;
  text-decoration-color: var(--dim);
}

.scrim {
  position: fixed;
  inset: 0;
  background: rgba(0, 0, 0, .45);
  display: grid;
  place-items: center;
  padding: 16px;
}

.modal {
  width: 100%;
  max-width: 360px;
  background: var(--raise);
  border: 1px solid var(--border);
  border-radius: 14px;
  box-shadow: var(--shadow);
  padding: 18px;
  display: flex;
  flex-direction: column;
  gap: 12px;
  animation: in .14s ease-out;
}

.steps {
  background: var(--panel);
  border: 1px solid var(--border);
  border-radius: 14px;
  overflow: hidden;
  margin: 0;
  padding: 0;
  list-style: none;
  counter-reset: n;
}
.steps li {
  display: flex;
  align-items: center;
  gap: 12px;
  min-height: 44px;
  padding: 10px 14px;
  counter-increment: n;
}
.steps li + li { border-top: 1px solid var(--border); }
.steps li::before {
  content: counter(n);
  width: 20px;
  height: 20px;
  border-radius: 50%;
  background: var(--btn);
  font-size: 12px;
  font-weight: 600;
  display: grid;
  place-items: center;
  flex: none;
  font-variant-numeric: tabular-nums;
}

.spin {
  width: 12px;
  height: 12px;
  border: 1.6px solid currentColor;
  border-right-color: transparent;
  border-radius: 50%;
  animation: spin .7s linear infinite;
  flex: none;
}

@media (max-width: 640px) {
  .col { padding-top: 48px; }
  .scrim { place-items: end center; padding: 0; }
  .modal { max-width: none; border-radius: 16px 16px 0 0; padding: 20px 16px 24px; }
  .modal .btn { height: 40px; }
}

@keyframes in { from { opacity: 0; transform: translateY(4px); } }
@keyframes spin { to { transform: rotate(360deg); } }
`.trim();
