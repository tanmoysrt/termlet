// Pages the relay serves itself: sign in, add a passkey with a code, and board offline.
// The look matches data/ui.css on the board.

const LOGO = `<svg class="logo" viewBox="0 0 512 512" aria-label="tiny-kvm"><rect class="tile" width="512" height="512" rx="104"/><path class="mark" d="M148 164 L244 256 L148 348"/><path class="go" d="M288 348 H372"/></svg>`;
const FAVICON = `data:image/svg+xml,${encodeURIComponent('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 512 512"><rect width="512" height="512" rx="104" fill="#18181B"/><path d="M148 164 L244 256 L148 348" fill="none" stroke="#F6F6F4" stroke-width="56" stroke-linecap="round" stroke-linejoin="round"/><path d="M288 348 H372" fill="none" stroke="#22C55E" stroke-width="56" stroke-linecap="round"/></svg>')}`;
const KEY = `<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4" stroke-linecap="round"><path d="M4.2 11.5c.6-1 .8-2.1.8-3.5a3 3 0 0 1 6 0c0 1.2-.1 2.4-.4 3.5"/><path d="M8 8c0 2-.4 3.8-1.3 5.3M3 6.2A5.5 5.5 0 0 1 13.3 6.6M13.4 9.5c-.1 1.3-.4 2.5-.8 3.5"/></svg>`;

const CSS = `
:root{--bg:#f6f6f4;--panel:#fff;--raise:#fff;--field:#fff;--text:#18181b;--muted:#71717a;--faint:#a1a1aa;--dim:#d4d4d8;--border:#e7e7e4;--btn:#efefec;--ring:rgba(24,24,27,.08);--bad:#dc2626;--bad-bg:#fee2e2;--go:#22c55e;
--shadow:0 1px 2px rgba(0,0,0,.04),0 10px 30px rgba(0,0,0,.10);color-scheme:light dark;font:14px/1.45 system-ui,-apple-system,"Segoe UI",Roboto,sans-serif;color:var(--text);-webkit-font-smoothing:antialiased}
@media (prefers-color-scheme:dark){:root{--bg:#111113;--panel:#1a1a1c;--raise:#1f1f22;--field:#1a1a1c;--text:#ececee;--muted:#9a9aa2;--faint:#6b6b73;--dim:#3f3f46;--border:#2a2a2e;--btn:#27272b;--ring:rgba(255,255,255,.08);--bad:#f87171;--bad-bg:#3a1717;--go:#16a34a;
--shadow:0 1px 2px rgba(0,0,0,.4),0 14px 36px rgba(0,0,0,.55)}}
*{box-sizing:border-box}html,body{margin:0}body{min-height:100dvh;background:var(--bg)}button,input{font:inherit;color:inherit}[hidden]{display:none!important}
.col{max-width:400px;margin:0 auto;padding:12vh 16px 64px;display:flex;flex-direction:column;gap:16px}@media (max-width:640px){.col{padding-top:48px}}
h1{margin:0;font-size:18px;line-height:24px;font-weight:600;letter-spacing:-.01em}h2{margin:0;font-size:16px;font-weight:600}p{margin:0}.muted{color:var(--muted)}
.head{display:flex;flex-direction:column;gap:4px}.logo{display:block;width:40px;height:40px;margin-bottom:12px}.logo .tile{fill:var(--text)}
.logo .mark,.logo .go{fill:none;stroke-width:56;stroke-linecap:round;stroke-linejoin:round}.logo .mark{stroke:var(--bg)}.logo .go{stroke:var(--go)}
.stack{display:flex;flex-direction:column;gap:8px}
.btn{display:inline-flex;align-items:center;justify-content:center;gap:6px;height:32px;padding:0 12px;border:0;border-radius:8px;background:var(--btn);font-size:13px;font-weight:500;cursor:pointer;width:100%;white-space:nowrap}
.btn.primary{background:var(--text);color:var(--bg)}.btn svg{width:16px;height:16px}.btn[disabled]{opacity:.55;cursor:default}.btn:focus-visible,.link:focus-visible{outline:2px solid var(--muted);outline-offset:2px}
.code{height:44px;font:600 22px ui-monospace,Menlo,Consolas,monospace;letter-spacing:.3em;text-align:center;border:1px solid var(--border);border-radius:8px;background:var(--field);width:100%;outline:0;font-variant-numeric:tabular-nums}
.code:focus{border-color:var(--muted);box-shadow:0 0 0 2px var(--ring)}.code.err{border-color:var(--bad);box-shadow:0 0 0 2px var(--bad-bg)}
.err-text{color:var(--bad);font-size:12px}.hint{font-size:12px;color:var(--muted)}.wait{display:flex;align-items:center;gap:8px;font-size:13px;color:var(--muted)}
.link{align-self:flex-start;margin-top:-4px;border:0;background:none;padding:0;font-size:13px;color:var(--muted);cursor:pointer;text-decoration:underline;text-underline-offset:3px;text-decoration-color:var(--dim)}
.scrim{position:fixed;inset:0;background:rgba(0,0,0,.45);display:grid;place-items:center;padding:16px}
.modal{width:100%;max-width:360px;background:var(--raise);border:1px solid var(--border);border-radius:14px;box-shadow:var(--shadow);padding:18px;display:flex;flex-direction:column;gap:12px;animation:in .14s ease-out}
.steps{background:var(--panel);border:1px solid var(--border);border-radius:14px;overflow:hidden;margin:0;padding:0;list-style:none;counter-reset:n}
.steps li{display:flex;align-items:center;gap:12px;min-height:44px;padding:10px 14px;counter-increment:n}.steps li+li{border-top:1px solid var(--border)}
.steps li::before{content:counter(n);width:20px;height:20px;border-radius:50%;background:var(--btn);font-size:12px;font-weight:600;display:grid;place-items:center;flex:none;font-variant-numeric:tabular-nums}
@media (max-width:640px){.scrim{place-items:end center;padding:0}.modal{max-width:none;border-radius:16px 16px 0 0;padding:20px 16px 24px}.modal .btn{height:40px}}
@keyframes in{from{opacity:0;transform:translateY(4px)}}
.spin{width:12px;height:12px;border:1.6px solid currentColor;border-right-color:transparent;border-radius:50%;animation:spin .7s linear infinite;flex:none}@keyframes spin{to{transform:rotate(360deg)}}`;

function page(title, body, extraHead = "") {
  return `<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>${title}</title><link rel="icon" href="${FAVICON}">${extraHead}<style>${CSS}</style></head><body><div class="col">${body}</div></body></html>`;
}

// Shows a busy button while a passkey prompt is open, and the error it ends with.
const FORM_JS = `
const $ = (id) => document.getElementById(id);
async function run(label, action) {
  const btn = $("go"), err = $("err");
  btn.disabled = true; err.hidden = true;
  btn.innerHTML = '<span class="spin"></span>Waiting for the passkey';
  const res = await action().catch((e) => ({ error: Passkey.message(e) }));
  if (res && res.status === 200) return location.replace("/");
  btn.disabled = false; btn.innerHTML = label;
  err.textContent = res.error || "Something went wrong. Try again.";
  err.hidden = false;
  return res;
}`;

// How to get back in without a passkey. It names no address: this page is public.
const HELP = `<div class="scrim" id="help" hidden><div class="modal" role="dialog" aria-modal="true" aria-labelledby="help-title"><h2 id="help-title">Lost your passkey?</h2>
<ol class="steps"><li>Hold BOOT on the board for 10 s</li><li>Wait for the light to blink slowly</li><li>Open tiny-kvm.local and set it up again</li></ol>
<p class="hint">Setup removes the old passkeys. Wi-Fi stays saved.</p><button class="btn" id="help-close">Close</button></div></div>`;

const HELP_JS = `
const help = $("help");
const showHelp = (on) => { help.hidden = !on; (on ? $("help-close") : $("lost")).focus(); };
$("lost").onclick = () => showHelp(true);
$("help-close").onclick = () => showHelp(false);
help.onclick = (e) => e.target === help && showHelp(false);
addEventListener("keydown", (e) => e.key === "Escape" && !help.hidden && showHelp(false));`;

export function signInPage() {
  const label = `${KEY}Sign in with a passkey`;
  return page("tiny-kvm", `<div class="head">${LOGO}<h1>Sign in to tiny-kvm</h1></div>
<div class="stack"><button class="btn primary" id="go">${label}</button><p class="err-text" id="err" hidden></p></div>
<button class="link" id="lost">Lost your passkey?</button>${HELP}
<script src="/_auth/passkey.js"></script><script>${FORM_JS}${HELP_JS}
$("go").onclick = () => run(${JSON.stringify(label)}, () => Passkey.signIn());
</script>`);
}

export function addPasskeyPage() {
  const label = `${KEY}Create passkey`;
  return page("tiny-kvm", `<div class="head">${LOGO}<h1>Add a passkey</h1><p class="muted">Enter the code from tiny-kvm</p></div>
<div class="stack"><input class="code" id="code" inputmode="numeric" autocomplete="one-time-code" maxlength="7" aria-label="Code">
<p class="err-text" id="err" hidden></p><button class="btn primary" id="go">${label}</button></div>
<script src="/_auth/passkey.js"></script><script>${FORM_JS}
$("code").value = location.hash.slice(1).replace(/\\D/g, "").slice(0, 6);
$("code").focus();
const submit = async () => {
  const code = $("code").value.replace(/\\D/g, "");
  if (code.length !== 6) { $("err").textContent = "Enter the 6-digit code"; $("err").hidden = false; return; }
  const res = await run(${JSON.stringify(label)}, () => Passkey.add(code));
  $("code").classList.toggle("err", !!(res && res.status === 401));
};
$("go").onclick = submit;
$("code").addEventListener("keydown", (e) => { if (e.key === "Enter") submit(); });
</script>`);
}

export function offlinePage() {
  return page("tiny-kvm", `<div class="head">${LOGO}<h1>tiny-kvm is offline</h1><p class="muted">It reconnects on its own when it is back on Wi-Fi</p></div>
<div class="wait"><span class="spin"></span>Checking every 10 s</div>`, '<meta http-equiv="refresh" content="10">');
}

// Served at /_auth/passkey.js for these pages and for the console's Passkeys menu.
export const PASSKEY_JS = `// Passkeys for tiny-kvm, through the relay.
const Passkey = (() => {
  const enc = (buf) => btoa(String.fromCharCode(...new Uint8Array(buf))).replace(/\\+/g, "-").replace(/\\//g, "_").replace(/=+$/, "");
  const dec = (s) => Uint8Array.from(atob(s.replace(/-/g, "+").replace(/_/g, "/")), (c) => c.charCodeAt(0));
  const post = (path, body = {}) =>
    fetch(path, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) })
      .then(async (r) => ({ ...(await r.json().catch(() => ({}))), status: r.status }));

  async function signIn() {
    const o = await post("/_auth/login/begin");
    if (o.status !== 200) return o;
    const cred = await navigator.credentials.get({ publicKey: { challenge: dec(o.challenge), rpId: o.rpId, userVerification: "required", timeout: o.timeout } });
    const r = cred.response;
    return post("/_auth/login/finish", { id: cred.id, clientDataJSON: enc(r.clientDataJSON), authenticatorData: enc(r.authenticatorData), signature: enc(r.signature) });
  }

  // With a code on a new device, or without one when this browser is signed in.
  async function add(code) {
    const o = await post("/_auth/enroll/begin", code ? { code } : {});
    if (o.status !== 200) return o;
    const pk = o.publicKey;
    pk.challenge = dec(pk.challenge);
    pk.user.id = dec(pk.user.id);
    pk.excludeCredentials = pk.excludeCredentials.map((c) => ({ ...c, id: dec(c.id) }));
    const cred = await navigator.credentials.create({ publicKey: pk });
    const r = cred.response;
    return post("/_auth/enroll/finish", { clientDataJSON: enc(r.clientDataJSON), attestationObject: enc(r.attestationObject) });
  }

  function message(e) {
    if (e && e.name === "NotAllowedError") return "The passkey prompt was closed. Try again.";
    if (e && e.name === "InvalidStateError") return "This device already has a passkey for tiny-kvm.";
    return (e && e.message) || "Could not reach tiny-kvm";
  }

  return { signIn, add, post, message };
})();
`;
