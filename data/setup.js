// The setup page. The board says which step we are on (GET /api/setup); each view renders one
// step and posts what the owner chose. Waiting steps poll.
const root = document.getElementById("root");
const POLL = { deploy: 1500, passkey: 2000 };
const ROWS = ["Check the token", "Upload the relay", "Turn on the address", "Connect tiny-kvm"];
// Cloudflare's token form, filled in: the name and the one permission the deploy needs.
const TOKENS = "https://dash.cloudflare.com/profile/api-tokens";
// The token from the paste: the token alone, or Cloudflare's test curl line with it. The token's
// ID and the Global API Key are hex, and Cloudflare answers "Invalid request headers" to them.
const tokenOf = (text) => {
  const token = (text.match(/Bearer\s+([\w-]+)/) || [, text.trim()])[1];
  if (/^[0-9a-f]{32,37}$/i.test(token)) return { error: "That is an ID or key. Paste the token shown after Create Token" };
  if (!/^[\w-]{20,200}$/.test(token)) return { error: "Paste only the token" };
  return { token };
};
const NEW_TOKEN = `${TOKENS}?permissionGroupKeys=${encodeURIComponent(JSON.stringify([{ key: "workers_scripts", type: "edit" }]))}&accountId=*&zoneId=all&name=tiny-kvm`;

const pageHead = (title, sub = "") => `<div class="page-head">${LOGO}<h1>${title}</h1>${sub ? `<p class="muted">${sub}</p>` : ""}</div>`;
const backHead = (title, sub = "") =>
  `<div class="head"><button class="btn icon ghost" data-back aria-label="Back">${I.back}</button><div class="grow"><h1>${title}</h1>${sub ? `<p class="muted">${sub}</p>` : ""}</div></div>`;
const busyLabel = (label) => `<span class="spin"></span>${label}`;

class SetupPage {
  constructor() {
    bindCopy(root);
    root.addEventListener("click", (e) => e.target.closest("[data-back]") && this.post("mode", { mode: "" }));
  }

  async refresh() {
    clearTimeout(this.timer);
    const st = await Net.setup().catch(() => null);
    if (!st) return (this.timer = setTimeout(() => this.refresh(), 2000));
    this.show(st);
    if (POLL[st.step]) this.timer = setTimeout(() => this.refresh(), POLL[st.step]);
  }

  // Waiting steps redraw on every poll; the others only when the step changes, so typing survives.
  show(st) {
    const same = st.step === this.st?.step;
    const prev = this.st;
    this.st = st;
    if (same && !POLL[st.step]) return;
    if (same && st.step === "passkey" && st.code === prev.code) return;
    const view = this[st.step];
    if (view) view.call(this, st);
  }

  async post(what, data, button) {
    const label = button?.innerHTML;
    if (button) (button.disabled = true), (button.innerHTML = busyLabel("Saving"));
    const res = await Net.setupPost(what, data).catch(() => ({ error: "Could not reach tiny-kvm" }));
    if (button) (button.disabled = false), (button.innerHTML = label);
    if (res.status === 200) await this.refresh();
    return res;
  }

  showError(msg, field) {
    const err = root.querySelector(".errtxt");
    err.textContent = msg;
    err.hidden = !msg;
    root.querySelectorAll(".input").forEach((f) => f.classList.toggle("err", !!msg && (!field || f === field)));
  }

  busy() {
    root.innerHTML = pageHead("Setup is open on another device", "It frees up after 5 idle minutes, or when tiny-kvm restarts");
  }

  wifi() {
    root.innerHTML = `<div class="head"><div class="grow"><h1>Connect to Wi-Fi</h1><p class="muted">2.4 GHz networks only</p></div><button class="btn icon ghost" id="scan" aria-label="Scan">${I.refresh}</button></div><div class="panel" id="list"></div>`;
    this.list = new NetList(document.getElementById("list"), { onJoin: (ssid, pass) => this.join(ssid, pass) });
    document.getElementById("scan").onclick = () => this.scan(true);
    this.scan(false);
  }

  async scan(fresh) {
    const btn = document.getElementById("scan");
    if (!btn || btn.classList.contains("busy")) return;
    btn.classList.add("busy");
    this.list.showScanning();
    await Net.scanAll(fresh, (res) => this.list.setNetworks(res.networks)).catch(() => {});
    btn.classList.remove("busy");
  }

  async join(ssid, pass) {
    this.list.setBusy(true);
    const res = await Net.join(ssid, pass).catch(() => ({ error: "Could not reach tiny-kvm" }));
    const st = res.error ? { state: "failed", reason: res.error } : await Net.waitForJoin(ssid);
    if (st.state === "joined") return this.refresh();
    this.list.setBusy(false);
    this.list.setError(st.reason);
  }

  mode() {
    const row = (id, icon, title, line) =>
      `<div class="item" data-mode="${id}"><div class="row" tabindex="0" role="radio"><span class="tile-ico">${icon}</span><span class="txt"><b>${title}</b><span>${line}</span></span><span class="radio"></span></div></div>`;
    root.innerHTML = `${pageHead("How will you reach tiny-kvm?")}<div class="stack">
      <div class="panel choice">${row("home", I.home, "Home network only", "Sign in with a password at tiny-kvm.local")}${row("anywhere", I.globe, "From anywhere", "With a passkey, through Cloudflare")}</div>
      <p class="errtxt" hidden></p><button class="btn primary" id="go">Continue</button></div>`;
    let picked = "anywhere";
    const mark = () => root.querySelectorAll("[data-mode]").forEach((el) => el.classList.toggle("picked", el.dataset.mode === picked));
    root.querySelectorAll("[data-mode]").forEach((el) => (el.onclick = () => ((picked = el.dataset.mode), mark())));
    mark();
    document.getElementById("go").onclick = (e) => this.post("mode", { mode: picked }, e.currentTarget);
  }

  password() {
    const field = (id, ph) => `<label class="input"><input id="${id}" type="password" placeholder="${ph}" aria-label="${ph}" maxlength="64" autocomplete="new-password"><button class="btn icon ghost eye" type="button" aria-label="Show password">${I.eye}</button></label>`;
    root.innerHTML = `${backHead("Create a password")}<div class="stack">${field("new-pass", "New password")}${field("confirm-pass", "Confirm password")}
      <p class="errtxt" hidden></p><button class="btn primary" id="go">Continue</button></div>`;
    root.querySelectorAll(".eye").forEach((eye) => (eye.onclick = () => {
      const input = eye.previousElementSibling;
      input.type = input.type === "password" ? "text" : "password";
      input.focus();
    }));
    const [first, second] = root.querySelectorAll("input");
    const save = async () => {
      if (first.value.length < 8) return this.showError("Use at least 8 characters", first.parentNode);
      if (first.value !== second.value) return this.showError("Passwords don't match", second.parentNode);
      this.showError("");
      const res = await this.post("password", { pass: first.value }, document.getElementById("go"));
      if (res.status !== 200) this.showError(res.error || "Could not save the password", first.parentNode);
    };
    first.addEventListener("keydown", (e) => e.key === "Enter" && second.focus());
    second.addEventListener("keydown", (e) => e.key === "Enter" && save());
    document.getElementById("go").onclick = save;
    first.focus();
  }

  cloudflare() {
    root.innerHTML = `${backHead("Connect Cloudflare")}
      <div class="panel steps">
        <div class="item"><div class="row"><span class="num">1</span><span class="name">Open Cloudflare</span><a class="btn" href="${NEW_TOKEN}" target="_blank" rel="noopener">Open${I.ext}</a></div></div>
        <div class="item"><div class="row"><span class="num">2</span><span class="name">Click Continue, then Create Token</span></div></div>
        <div class="item"><div class="row"><span class="num">3</span><span class="name">Paste the token below</span></div></div>
      </div>
      <div class="stack">
        <label class="input"><input id="token" type="password" placeholder="API token" aria-label="API token" autocomplete="off" spellcheck="false"><button class="btn icon ghost eye" type="button" aria-label="Show token">${I.eye}</button></label>
        <p class="errtxt" hidden></p><button class="btn primary" id="go">Continue</button>
        <p class="hint">${I.lock}Used once. Delete it after setup.</p>
      </div>`;
    const input = document.getElementById("token");
    root.querySelector(".eye").onclick = () => ((input.type = input.type === "password" ? "text" : "password"), input.focus());
    const go = async () => {
      const { token, error } = tokenOf(input.value);
      if (error) return this.showError(error);
      const res = await this.post("cloudflare", { token }, document.getElementById("go"));
      if (res.status !== 200) this.showError(res.error || "Could not start");
    };
    input.addEventListener("keydown", (e) => e.key === "Enter" && go());
    document.getElementById("go").onclick = go;
    input.focus();
  }

  account(st) {
    root.innerHTML = `${backHead("Pick an account")}<div class="stack"><div class="panel choice">${st.accounts
      .map((a) => `<div class="item" data-id="${esc(a.id)}"><div class="row" tabindex="0" role="radio"><span class="txt"><b>${esc(a.name)}</b></span><span class="radio"></span></div></div>`)
      .join("")}</div><button class="btn primary" id="go">Continue</button></div>`;
    let picked = st.accounts[0].id;
    const mark = () => root.querySelectorAll("[data-id]").forEach((el) => el.classList.toggle("picked", el.dataset.id === picked));
    root.querySelectorAll("[data-id]").forEach((el) => (el.onclick = () => ((picked = el.dataset.id), mark())));
    mark();
    document.getElementById("go").onclick = (e) => this.post("cloudflare", { account: picked }, e.currentTarget);
  }

  subdomain() {
    root.innerHTML = `${backHead("Choose an address", "This account has no workers.dev address yet")}<div class="stack">
      <label class="input"><input id="sub" placeholder="your-name" aria-label="Address" maxlength="63" autocomplete="off" spellcheck="false"><span class="suffix">.workers.dev</span></label>
      <p class="hint" id="where"></p><p class="errtxt" hidden></p><button class="btn primary" id="go">Continue</button></div>`;
    const input = document.getElementById("sub");
    const where = () => (document.getElementById("where").textContent = input.value ? `Your Workers will be at name.${input.value.toLowerCase()}.workers.dev` : "");
    input.oninput = where;
    document.getElementById("go").onclick = async (e) => {
      const res = await this.post("cloudflare", { subdomain: input.value.trim() }, e.currentTarget);
      if (res.status !== 200) this.showError(res.error || "Could not save");
    };
    input.focus();
  }

  // Reuse a Worker that tiny-kvm made, or name a new one. A refused name comes back as st.error.
  worker(st) {
    const mine = st.workers;
    const typed = this.workerName ?? (mine.length ? "" : "tiny-kvm");
    let picked = st.error || !mine.length ? "" : mine[0].name;
    const field = `<label class="input${st.error ? " err" : ""}"><input id="name" value="${esc(typed)}" placeholder="tiny-kvm" aria-label="Worker name" maxlength="63" autocomplete="off" spellcheck="false"><span class="suffix">.${esc(st.sub)}.workers.dev</span></label>`;
    const row = (name, line) =>
      `<div class="item" data-name="${esc(name)}"><div class="row slim" tabindex="0" role="radio"><span class="txt"><b>${esc(name || "New Worker")}</b>${line ? `<span>${line}</span>` : ""}</span><span class="radio"></span></div>${name ? "" : `<div class="inrow">${field}</div>`}</div>`;
    const list = mine.length ? `<div class="panel choice">${mine.map((w) => row(w.name, used(w.modified))).join("")}${row("", "")}</div>` : field;
    root.innerHTML = `${backHead("Pick a Worker")}<div class="stack">${list}<p class="errtxt"${st.error ? "" : " hidden"}>${esc(st.error)}</p>
      <p class="hint" id="replaces" hidden>Replacing it removes its passkeys.</p><button class="btn primary" id="go">Continue</button></div>`;
    const input = document.getElementById("name");
    const mark = () => {
      root.querySelectorAll("[data-name]").forEach((el) => el.classList.toggle("picked", el.dataset.name === picked));
      root.querySelector(".inrow")?.toggleAttribute("hidden", !!picked);
      document.getElementById("replaces").hidden = !picked;
    };
    root.querySelectorAll("[data-name] .row").forEach((el) => (el.onclick = () => {
      picked = el.parentNode.dataset.name;
      mark();
      if (!picked) input.focus();
    }));
    mark();
    const go = async () => {
      const name = picked || input.value.trim().toLowerCase();
      if (!/^[a-z0-9]([a-z0-9-]*[a-z0-9])?$/.test(name)) return this.showError("Use letters, numbers and dashes", input.parentNode);
      this.workerName = picked ? undefined : name;
      const res = await this.post("cloudflare", { worker: name }, document.getElementById("go"));
      if (res.status !== 200) this.showError(res.error || "Could not save", input.parentNode);
    };
    input.addEventListener("keydown", (e) => e.key === "Enter" && go());
    document.getElementById("go").onclick = go;
    if (!picked) input.focus();
  }

  deploy(st) {
    const p = st.progress;
    const icon = { done: I.check, busy: '<span class="spin"></span>', fail: I.x, todo: "" };
    const rows = ROWS.map((name, i) => {
      const label = i === 2 && st.relay ? `Turn on ${esc(st.relay)}` : name;
      const detail = p.rows[i] === "fail" && p.error ? `<p class="errtxt">${esc(p.error)}</p>` : "";
      return `<div class="item ${p.rows[i]}"><div class="row"><span class="state">${icon[p.rows[i]]}</span><span class="name">${label}</span></div>${detail}</div>`;
    }).join("");
    const failed = p.rows.includes("fail");
    root.innerHTML = `${pageHead("Setting up remote access")}<div class="panel prog">${rows}</div>${failed
      ? '<div class="stack"><button class="btn primary" id="retry">Try again</button><button class="btn" id="other">Use a different token</button></div>'
      : ""}`;
    if (!failed) return;
    document.getElementById("retry").onclick = (e) => this.post("cloudflare", { retry: 1 }, e.currentTarget);
    document.getElementById("other").onclick = (e) => this.post("cloudflare", {}, e.currentTarget);
  }

  // The passkey has to be made on the relay's HTTPS address, on the device that will sign in.
  async passkey(st) {
    const link = `https://${st.relay}/add#${st.code}`;
    const code = st.code ? `<span class="code">${st.code.slice(0, 3)} ${st.code.slice(3)}</span>` : '<span class="waiting"><span class="spin"></span>Getting a code</span>';
    root.innerHTML = `${pageHead("Add a passkey")}
      <div class="panel kv">${kvRow("Open", `<span class="trunc">${esc(st.relay)}</span>`, `https://${st.relay}`)}${kvRow("Code", code, st.code)}</div>
      ${st.code ? `<div class="panel qr-box"><span id="qr"></span><p>Scan with the phone you will sign in from. The code works once, for ${Math.ceil(st.ttl / 60)} minutes.</p></div>` : ""}
      <div class="waiting"><span class="spin"></span>Waiting for the passkey</div>`;
    if (!st.code) return;
    await loadScript("vendor/qrcode-1.4.4.js");
    const qr = qrcode(0, "L");
    qr.addData(link);
    qr.make();
    document.getElementById("qr").outerHTML = qr.createSvgTag({ cellSize: 3, margin: 0, scalable: true }).replace("<svg ", '<svg class="qr" ');
  }

  done(st) {
    const anywhere = !!st.relay;
    const rows = anywhere
      ? kvRow("Address", `<span class="trunc">${esc(st.relay)}</span>`, `https://${st.relay}`) + kvRow("Sign in", esc(st.passkey ? `Passkey on ${st.passkey}` : "Passkey"))
      : kvRow("Address", esc(st.host), st.host) + kvRow("IP", esc(st.ip), st.ip);
    root.innerHTML = `<div class="page-head"><span class="badge ok">${I.check}</span><h1>Setup complete</h1><p class="muted">Connected to ${esc(st.ssid)}</p></div>
      <div class="panel kv">${rows}</div>
      ${anywhere ? `<div class="panel todo"><div class="item"><div class="row">${I.key}<span class="name">Delete the API token</span><a class="btn" href="${TOKENS}" target="_blank" rel="noopener">Open${I.ext}</a></div></div></div>
      <p class="hint">Lost every passkey? Hold BOOT for 10 s to set up again.</p>` : ""}`;
  }
}

// "Updated 2 h ago" from Cloudflare's ISO time.
function used(iso) {
  const s = (Date.now() - Date.parse(iso)) / 1000;
  if (!(s >= 0)) return "";
  const [n, unit] = s < 3600 ? [Math.max(1, Math.round(s / 60)), "min"] : s < 86400 ? [Math.round(s / 3600), "h"] : [Math.round(s / 86400), "day"];
  return `Updated ${n} ${unit}${unit === "day" && n > 1 ? "s" : ""} ago`;
}

new SetupPage().refresh();
