// Shared by the console and the setup page: icons, the board's Wi-Fi API, the network list.

const svg = (d) => `<svg class="ico" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round">${d}</svg>`;
const I = {
  lock: svg('<rect x="3.5" y="7" width="9" height="6.5" rx="1.5"/><path d="M5.5 7V5a2.5 2.5 0 0 1 5 0v2"/>'),
  check: svg('<path d="M3.5 8.5l3 3 6-6.5"/>'),
  back: svg('<path d="M10 3.5L5.5 8l4.5 4.5"/>'),
  chev: svg('<path d="M6 3.5L10.5 8 6 12.5"/>'),
  eye: svg('<path d="M1.5 8s2.4-4.5 6.5-4.5S14.5 8 14.5 8 12.1 12.5 8 12.5 1.5 8 1.5 8z"/><circle cx="8" cy="8" r="2"/>'),
  refresh: svg('<path d="M13.5 8a5.5 5.5 0 1 1-1.6-3.9"/><path d="M13.5 2.5V6H10"/>'),
  plus: svg('<path d="M8 3.5v9M3.5 8h9"/>'),
  trash: svg('<path d="M3 4.5h10M6.5 4.5V3h3v1.5M4.5 4.5l.6 8.1a1 1 0 0 0 1 .9h3.8a1 1 0 0 0 1-.9l.6-8.1"/>'),
  copy: svg('<rect x="5.5" y="5.5" width="8" height="8" rx="1.5"/><path d="M10.5 5.5v-2a1 1 0 0 0-1-1h-6a1 1 0 0 0-1 1v6a1 1 0 0 0 1 1h2"/>'),
  out: svg('<path d="M9.5 3H4.5a1 1 0 0 0-1 1v8a1 1 0 0 0 1 1h5M7 8h6.5M11 5.5L13.5 8 11 10.5"/>'),
  swap: svg('<path d="M3 5.5h9.5M10 3l2.5 2.5L10 8M13 10.5H3.5M6 8l-2.5 2.5L6 13"/>'),
  home: svg('<path d="M2.5 7.5L8 3l5.5 4.5"/><path d="M4 6.5v6.5h8V6.5"/><path d="M6.8 13v-3h2.4v3"/>'),
  globe: svg('<circle cx="8" cy="8" r="5.8"/><path d="M2.2 8h11.6M8 2.2c1.7 1.6 2.5 3.6 2.5 5.8S9.7 12.2 8 13.8C6.3 12.2 5.5 10.2 5.5 8S6.3 3.8 8 2.2z"/>'),
  finger: svg('<path d="M4.2 11.5c.6-1 .8-2.1.8-3.5a3 3 0 0 1 6 0c0 1.2-.1 2.4-.4 3.5"/><path d="M8 8c0 2-.4 3.8-1.3 5.3M3 6.2A5.5 5.5 0 0 1 13.3 6.6M13.4 9.5c-.1 1.3-.4 2.5-.8 3.5"/>'),
  ext: svg('<path d="M9.5 2.5h4v4M13.5 2.5L7.5 8.5M11.5 9.5v3a1 1 0 0 1-1 1h-6a1 1 0 0 1-1-1v-6a1 1 0 0 1 1-1h3"/>'),
  x: svg('<path d="M4.5 4.5l7 7M11.5 4.5l-7 7"/>'),
  phone: svg('<rect x="4.5" y="1.8" width="7" height="12.4" rx="1.5"/><path d="M7.3 12h1.4"/>'),
  key: svg('<circle cx="5.5" cy="10.5" r="3"/><path d="M7.6 8.4L13 3M11 5l1.5 1.5M9.5 6.5L11 8"/>'),
  power: svg('<path d="M8 2.5v5"/><path d="M4.6 4.6a5 5 0 1 0 6.8 0"/>'),
  restart: svg('<path d="M2.5 8a5.5 5.5 0 1 0 1.6-3.9"/><path d="M2.5 2.5V6H6"/>'),
  wake: svg('<circle cx="8" cy="8" r="2.6"/><path d="M8 1.8v1.4M8 12.8v1.4M1.8 8h1.4M12.8 8h1.4M3.6 3.6l1 1M11.4 11.4l1 1M3.6 12.4l1-1M11.4 4.6l1-1"/>'),
  term: svg('<rect x="2" y="3" width="12" height="10" rx="1.5"/><path d="M4.8 6.5L6.8 8l-2 1.5M8.3 10h3"/>'),
  wired: svg('<path d="M5 2.5v3M11 2.5v3M3.5 5.5h9v4a2 2 0 0 1-2 2h-5a2 2 0 0 1-2-2zM8 11.5v2"/>'),
  device: svg('<rect x="2.5" y="4" width="11" height="8" rx="1.5"/><path d="M5 9.5h.01"/>'),
  laptop: svg('<rect x="3" y="3.5" width="10" height="7" rx="1"/><path d="M1.5 12.5h13"/>'),
};

const LOGO = '<svg class="logo" viewBox="0 0 512 512" role="img" aria-label="tiny-kvm"><rect class="tile" width="512" height="512" rx="104"/><path class="mark" d="M148 164 L244 256 L148 348"/><path class="go" d="M288 348 H372"/></svg>';

// A key/value row with an optional copy button, as in the console menu and on Setup complete.
function kvRow(k, v, copy) {
  const act = copy ? `<button class="btn icon ghost" data-copy="${esc(copy)}" aria-label="Copy ${k}">${I.copy}</button>` : "";
  return `<div class="item"><div class="row"><span class="k">${k}</span><span class="v">${v}</span><span class="act">${act}</span></div></div>`;
}

// Copy buttons anywhere under el: copy, then show a check for a moment.
function bindCopy(el) {
  el.addEventListener("click", (e) => {
    const btn = e.target.closest("[data-copy]");
    if (!btn || !copyText(btn.dataset.copy)) return;
    btn.innerHTML = I.check;
    setTimeout(() => (btn.innerHTML = I.copy), 1200);
  });
}

function wifi(rssi) {
  const n = rssi >= -55 ? 3 : rssi >= -67 ? 2 : rssi >= -78 ? 1 : 0;
  const arcs = ["M5.7 10.3a3.2 3.2 0 0 1 4.6 0", "M3.7 8.3a6 6 0 0 1 8.6 0", "M1.7 6.3a8.8 8.8 0 0 1 12.6 0"];
  return `<svg class="ico wifi" viewBox="0 0 16 16" fill="none" stroke-width="1.4" stroke-linecap="round">${arcs
    .map((d, i) => `<path d="${d}" stroke="${i < n ? "currentColor" : "var(--dim)"}"/>`)
    .join("")}<circle cx="8" cy="12.6" r="1" fill="currentColor"/></svg>`;
}

const esc = (s) => String(s).replace(/[&<>"']/g, (c) => `&#${c.charCodeAt(0)};`);
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

async function post(path, data) {
  const res = await fetch(path, { method: "POST", body: new URLSearchParams(data) });
  return { status: res.status, ...(await res.json().catch(() => ({}))) };
}

const Net = {
  // 401 means signed out (through the relay too). Other errors, such as 503 from the relay
  // while the board is offline, are failures to retry.
  auth: () => fetch("/api/auth").then((r) => (r.status === 401 ? { session: false } : r.ok ? r.json() : Promise.reject(new Error(r.status)))),
  login: (pass) => post("/api/login", { pass }),
  logout: () => post("/api/logout", {}),
  logoutAll: () => post("/api/logout-all", {}),
  changePassword: (current, pass) => post("/api/password/change", { current, pass }),
  setup: () => fetch("/api/setup").then((r) => r.json()),
  setupPost: (what, data = {}) => post(`/api/setup/${what}`, data),

  async scan(fresh) {
    const res = await fetch(`/api/scan${fresh ? "?fresh=1" : ""}`);
    return res.json();
  },

  async join(ssid, pass) {
    const res = await fetch("/api/join", { method: "POST", body: new URLSearchParams({ ssid, pass }) });
    return res.ok ? {} : res.json();
  },

  async status() {
    const res = await fetch("/api/join");
    return res.json();
  },

  // Poll until the join ends. Fetches fail while the radio switches; keep trying.
  async waitForJoin(ssid) {
    for (let i = 0; i < 40; i++) {
      await sleep(1000);
      const st = await this.status().catch(() => null);
      if (st && st.ssid === ssid && (st.state === "joined" || st.state === "failed")) return st;
    }
    return { state: "failed", reason: "Could not connect" };
  },

  // Scan, and call back with each result until the scan is done.
  async scanAll(fresh, onResult) {
    let res = await this.scan(fresh);
    if (!fresh && !res.scanning && !res.networks.length) res = await this.scan(true);
    onResult(res);
    while (res.scanning) {
      await sleep(800);
      res = await this.scan(false);
      onResult(res);
    }
  },
};

// Load a script once, when a page needs it.
function loadScript(src) {
  if (document.querySelector(`script[src="${src}"]`)) return Promise.resolve();
  return new Promise((resolve, reject) => {
    const s = document.createElement("script");
    s.src = src;
    s.onload = resolve;
    s.onerror = reject;
    document.head.append(s);
  });
}

// The page is plain HTTP, so navigator.clipboard is not there. execCommand still works.
function copyText(text) {
  const area = document.createElement("textarea");
  area.value = text;
  area.style.cssText = "position:fixed;opacity:0;top:0;left:0";
  document.body.append(area);
  area.select();
  const ok = document.execCommand("copy");
  area.remove();
  return ok;
}

// One password field with a show button, and a full-width submit button under it.
class PasswordForm {
  constructor(el, { label, busyLabel, onSubmit }) {
    this.label = label;
    this.busyLabel = busyLabel;
    el.innerHTML = `<label class="input"><input type="password" placeholder="Password" aria-label="Password" maxlength="64" autocomplete="current-password"><button class="btn icon ghost" type="button" aria-label="Show password">${I.eye}</button></label><p class="errtxt" hidden></p><button class="btn primary" type="button">${label}</button>`;
    this.input = el.querySelector("input");
    this.button = el.querySelector(".btn.primary");
    this.field = el.querySelector(".input");
    this.msg = el.querySelector(".errtxt");
    el.querySelector(".btn.icon").onclick = () => this.toggleEye();
    this.button.onclick = () => onSubmit(this.input.value);
    this.input.addEventListener("keydown", (e) => {
      if (e.key === "Enter" && !this.button.disabled) onSubmit(this.input.value);
    });
    this.input.focus();
  }

  setBusy(on) {
    this.input.disabled = this.button.disabled = on;
    this.button.innerHTML = on ? `<span class="spin"></span>${this.busyLabel}` : this.label;
    if (on) this.setError("");
  }

  setError(msg) {
    this.field.classList.toggle("err", !!msg);
    this.msg.textContent = msg;
    this.msg.hidden = !msg;
    if (msg && !this.input.disabled) this.input.focus();
  }

  // Too many tries: count down, then let the user try again.
  lock(secs) {
    this.input.value = "";
    this.input.disabled = this.button.disabled = true;
    this.button.innerHTML = this.label;
    const tick = () => {
      if (secs <= 0) {
        this.input.disabled = this.button.disabled = false;
        return this.setError("");
      }
      this.msg.textContent = `Too many tries. Try again in ${secs--} s`;
      this.msg.hidden = false;
      setTimeout(tick, 1000);
    };
    tick();
  }

  toggleEye() {
    this.input.type = this.input.type === "password" ? "text" : "password";
    this.input.focus();
  }
}

const OTHER = Symbol("other");

// A list of networks. Picking one opens a password row under it. Busy and error states
// patch the open row in place, so a typed password survives.
class NetList {
  constructor(el, { current = "", onJoin }) {
    this.el = el;
    this.current = current;
    this.onJoin = onJoin;
    this.nets = [];
    this.picked = null;
    this.busy = false;
    el.addEventListener("click", (e) => this.click(e));
    el.addEventListener("keydown", (e) => this.key(e));
  }

  showScanning() {
    if (this.nets.length) return;
    this.el.innerHTML = [58, 44, 66, 50]
      .map((w) => `<div class="item"><div class="row"><span class="skel" style="width:16px"></span><span class="skel" style="width:${w}%"></span></div></div>`)
      .join("");
  }

  setNetworks(nets) {
    if (this.busy) return;
    this.nets = nets;
    this.render();
  }

  setBusy(on) {
    this.busy = on;
    this.el.querySelectorAll(".item:not(.open)").forEach((item) => item.classList.toggle("dimmed", on));
    const open = this.el.querySelector(".item.open");
    if (!open) return;
    open.querySelectorAll("input").forEach((input) => (input.disabled = on));
    const btn = open.querySelector(".connect");
    btn.disabled = on;
    btn.innerHTML = on ? '<span class="spin"></span>Connecting' : "Connect";
    if (on) this.setError("");
  }

  setError(msg) {
    const open = this.el.querySelector(".item.open");
    if (!open) return;
    open.querySelector(".input")?.classList.toggle("err", !!msg);
    open.querySelector(".errtxt").textContent = msg;
    open.querySelector(".errtxt").hidden = !msg;
    if (msg) open.querySelector(".pass, .ssid")?.focus();
  }

  render(keepTyped = true) {
    const rows = this.nets.map((n) => this.row(n)).join("");
    const other = this.picked === OTHER
      ? `<div class="item picked open" data-other="1"><div class="row">${I.plus}<span class="name"><input class="ssid" placeholder="Network name" aria-label="Network name" maxlength="32" autocomplete="off"></span><span class="lane"></span></div>${this.passRow(true)}</div>`
      : `<div class="item" data-other="1"><div class="row muted" tabindex="0" role="button">${I.plus}<span class="name">Other network</span><span class="lane"></span></div></div>`;
    const typed = !keepTyped ? [] : [...this.el.querySelectorAll(".item.open input")].map((input) => [input.className, input.value]);
    this.el.innerHTML = rows + other;
    for (const [cls, value] of typed) {
      const input = this.el.querySelector(`.item.open input.${cls}`);
      if (input) input.value = value;
    }
  }

  row(n) {
    const current = n.ssid === this.current;
    const open = n.ssid === this.picked;
    const cls = current ? "current" : open ? "picked open" : "";
    const end = current ? `<span class="end">${I.check}Connected</span>` : "";
    const attrs = current ? "" : ' tabindex="0" role="button"';
    return `<div class="item ${cls}" data-ssid="${esc(n.ssid)}"><div class="row"${attrs}>${wifi(n.rssi)}<span class="name">${esc(n.ssid)}</span>${end}<span class="lane">${n.lock ? I.lock : ""}</span></div>${open ? this.passRow(n.lock) : ""}</div>`;
  }

  passRow(lock) {
    const input = lock
      ? `<label class="input"><input class="pass" type="password" aria-label="Password" maxlength="63" autocomplete="off"><button class="btn icon ghost eye" type="button" aria-label="Show password">${I.eye}</button></label>`
      : "";
    return `<div class="pw"><div class="pw-line">${input}<button class="btn primary connect" type="button"${lock ? "" : ' style="flex:1"'}>Connect</button></div><p class="errtxt" hidden></p></div>`;
  }

  pick(ssid) {
    if (this.busy || ssid === this.current) return;
    this.picked = this.picked === ssid ? null : ssid;
    this.render(false);
    this.el.querySelector(".item.open .ssid, .item.open .pass")?.focus();
  }

  submit() {
    const open = this.el.querySelector(".item.open");
    const ssid = this.picked === OTHER ? open.querySelector(".ssid").value.trim() : this.picked;
    const pass = open.querySelector(".pass")?.value || "";
    if (!ssid) return this.setError("Enter the network name");
    if (pass && pass.length < 8) return this.setError("Password is at least 8 characters");
    this.onJoin(ssid, pass);
  }

  click(e) {
    if (e.target.closest(".eye")) return this.toggleEye(e.target.closest(".input"));
    if (e.target.closest(".connect")) return this.submit();
    const row = e.target.closest(".row");
    if (row && !e.target.closest("input")) this.pick(this.ssidOf(row));
  }

  key(e) {
    if (e.key !== "Enter") return;
    if (e.target.matches("input")) return this.submit();
    if (e.target.matches(".row")) this.pick(this.ssidOf(e.target));
  }

  ssidOf(row) {
    const item = row.parentNode;
    return item.dataset.other ? OTHER : item.dataset.ssid;
  }

  toggleEye(field) {
    const input = field.querySelector("input");
    input.type = input.type === "password" ? "text" : "password";
    input.focus();
  }
}
