// The console: the terminal, its WebSocket, and the status chip with its menu.
const $ = (id) => document.getElementById(id);
const encoder = new TextEncoder();
const KEYS = { esc: "\x1b", tab: "\t", "ctrl-c": "\x03", "ctrl-d": "\x04", up: "\x1b[A", down: "\x1b[B", right: "\x1b[C", left: "\x1b[D" };

class Console {
  constructor() {
    const phone = matchMedia("(max-width: 640px)").matches;
    this.term = new Terminal({
      cursorBlink: true,
      fontSize: phone ? 12 : 14,
      fontFamily: getComputedStyle(document.documentElement).getPropertyValue("--mono"),
      scrollback: 5000,
      theme: { background: getComputedStyle(document.body).backgroundColor, selectionBackground: "rgba(255,255,255,.22)" },
    });
    this.fit = new FitAddon.FitAddon();
    this.term.loadAddon(this.fit);
    this.term.open($("term"));
    this.fit.fit();
    this.term.focus();
    this.ctrl = false;
    this.status = new Status(this);
    this.bindTerminal();
    this.bindKeys();
    addEventListener("resize", () => this.fit.fit());
  }

  connect() {
    // On the LAN the board serves the terminal on port 81. Through the HTTPS relay it is /ws on the same host.
    const url = location.protocol === "https:" ? `wss://${location.host}/ws` : `ws://${location.hostname}:81/`;
    this.ws = new WebSocket(url);
    this.ws.binaryType = "arraybuffer";
    this.ws.onopen = () => {
      this.term.reset();
      this.sendSize();
      this.status.online();
    };
    this.ws.onmessage = (e) => (typeof e.data === "string" ? this.status.message(JSON.parse(e.data)) : this.term.write(new Uint8Array(e.data)));
    // The socket is refused without a session: then go sign in.
    this.ws.onclose = async () => {
      this.status.offline();
      const auth = await Net.auth().catch(() => null);
      if (auth && !auth.session) return location.replace("/");
      setTimeout(() => this.connect(), 2000);
    };
  }

  send(text) {
    if (this.ws?.readyState === WebSocket.OPEN) this.ws.send(encoder.encode(text));
  }

  control(text) {
    if (this.ws?.readyState === WebSocket.OPEN) this.ws.send(text);
  }

  // The target bridge turns this into the pty size.
  sendSize() {
    this.send(`\x1b_termlet;resize;${this.term.rows};${this.term.cols}\x1b\\`);
  }

  clear() {
    this.term.clear();
    this.term.focus();
  }

  bindTerminal() {
    this.term.onResize(() => this.sendSize());
    this.term.onData((data) => this.send(this.applyCtrl(data)));
    // Ctrl+Shift+V: let the browser paste, xterm sends the pasted text.
    this.term.attachCustomKeyEventHandler((e) => !(e.ctrlKey && e.shiftKey && e.code === "KeyV"));
    // Copy on select, like ttyd.
    $("term").addEventListener("mouseup", () => {
      if (!this.term.hasSelection()) return;
      if (copyText(this.term.getSelection())) toast("Copied");
      this.term.focus();
    });
  }

  applyCtrl(data) {
    if (!this.ctrl || data.length !== 1 || !/[a-z@\[\\\]^_]/i.test(data)) return data;
    this.setCtrl(false);
    return String.fromCharCode(data.toUpperCase().charCodeAt(0) & 0x1f);
  }

  setCtrl(on) {
    this.ctrl = on;
    document.querySelector('[data-key="ctrl"]').classList.toggle("on", on);
  }

  // pointerdown + preventDefault keeps focus (and the phone keyboard) on the terminal.
  bindKeys() {
    $("keys").addEventListener("pointerdown", (e) => {
      const key = e.target.closest("button");
      if (!key) return;
      e.preventDefault();
      if (key.dataset.key === "ctrl") this.setCtrl(!this.ctrl);
      else this.send(KEYS[key.dataset.key]);
      this.term.focus();
    });
  }
}

// Three chips: the network one (facts, change network, clear screen), the target one (target.js)
// and the account one (sign-in setting, sign out), plus latency pings over the WebSocket. menu is
// the chip that is open; view is null (closed), "details" (its menu, redrawn on each ping) or
// "sub" (a page from account.js or target.js). sure is the action that asks for a second tap.
class Status {
  constructor(con) {
    this.con = con;
    this.info = null;
    this.rtts = [];
    this.sent = new Map();
    this.seq = 0;
    this.view = null;
    this.menu = "net";
    this.passkeys = null;
    $("chip").onclick = () => this.toggle("net");
    $("acct").onclick = () => this.toggle("account");
    $("tgt").onclick = () => this.toggle("target");
    this.card = new TargetCard(this);
    $("pop").addEventListener("click", (e) => this.click(e));
    document.addEventListener("pointerdown", (e) => this.view && !$("anchor").contains(e.target) && this.close());
    document.addEventListener("keydown", (e) => e.key === "Escape" && this.view && this.close());
    setInterval(() => this.ping(), 2000);
    this.render();
  }

  online() {
    this.up = true;
    this.rtts = [];
    this.render();
  }

  offline() {
    this.up = false;
    this.sent.clear();
    this.render();
  }

  ping() {
    if (!this.up) return;
    const n = ++this.seq;
    this.sent.set(n, performance.now());
    this.con.control(`p${n}`);
  }

  message(info) {
    const start = this.sent.get(info.n);
    if (start) {
      this.sent.delete(info.n);
      this.rtts = [...this.rtts, Math.round(performance.now() - start)].slice(-30);
    }
    if (!this.info) Account.init(info.mode);
    this.info = info;
    if (info.act) this.acted(info);
    this.render();
  }

  // The board's answer to a target action.
  acted(info) {
    const done = { r: "Restarting", o: "Powering off", w: "Wake sent" }[info.act];
    if (!done) return;
    if (!info.ok) return toast(info.act === "w" ? "Could not send the wake packet" : `${Target.name(info)} isn't connected`, true);
    toast(done);
    if (this.menu === "target" && this.view === "details") this.close();
  }

  latency() {
    const last = this.rtts.slice(-3).sort((a, b) => a - b);
    return last.length ? last[Math.floor(last.length / 2)] : null;
  }

  // The relay adds a round trip through Cloudflare, so it gets a higher bar.
  slow() {
    return this.latency() > (Account.anywhere ? 400 : 150);
  }

  render() {
    document.body.classList.toggle("off", !this.up);
    $("chip").classList.toggle("on", !!this.view && this.menu === "net");
    $("acct").classList.toggle("on", !!this.view && this.menu === "account");
    $("tgt").classList.toggle("on", !!this.view && this.menu === "target");
    $("acct").hidden = !this.info;
    $("tgt").hidden = !this.info || Target.of(this.info).seen < 0;
    $("pop").classList.toggle("small", this.menu === "account" && this.view === "details");
    $("chip").innerHTML = this.chip();
    if (this.view === "details") $("pop").innerHTML = { net: () => this.details(), account: () => this.account(), target: () => Target.menu(this) }[this.menu]();
    this.card.render();
  }

  chip() {
    if (!this.up) return `<span class="spin"></span><span class="lbl">${this.info ? "Reconnecting" : "Connecting"}</span>`;
    const label = this.slow() ? `Slow · ${this.latency()} ms` : esc(this.info?.ssid || "termlet");
    return `<span class="dot ${this.slow() ? "warn" : ""}"></span><span class="lbl">${label}</span>`;
  }

  details() {
    const i = this.info || {};
    const lat = this.latency();
    const warn = this.slow() ? "warn" : "";
    const latency = lat == null ? "" : `${this.spark(warn)}<span class="${warn}">${lat} ms</span>`;
    const where = Account.anywhere ? kvRow("Address", `<span class="trunc">${esc(i.host || "")}</span>`, i.host && `https://${i.host}`) : kvRow("Address", esc(i.host || ""), i.host) + kvRow("IP", esc(i.ip || ""), i.ip);
    return `<div class="pop-head">${wifi(i.rssi ?? -100)}<span class="grow">${esc(i.ssid || "")}</span><span class="muted">${this.up ? `${i.rssi} dBm` : ""}</span></div>
      <div class="group kv">${kvRow("Latency", latency)}${where}${kvRow("Uptime", i.up == null ? "" : uptime(i.up))}</div>
      <div class="group menu">${menuRow("change", I.swap, "Change network", I.chev)}${menuRow("clear", I.trash, "Clear screen")}</div>`;
  }

  // The sign-in setting of the mode, then sign out. Sign out everywhere asks with a second tap.
  account() {
    const keys = this.passkeys ? `<span class="end">${this.passkeys.length}<span class="lane">${I.chev}</span></span>` : `<span class="lane">${I.chev}</span>`;
    const signIn = Account.anywhere
      ? `<div class="item"><div class="row" data-act="passkeys" tabindex="0" role="button">${I.finger}<span class="name">Passkeys</span>${keys}</div></div>`
      : menuRow("password", I.lock, "Change password", I.chev);
    const everywhere = this.sure !== "everywhere"
      ? menuRow("everywhere", I.out, "Sign out everywhere")
      : `<div class="item"><div class="row danger" data-act="everywhere" tabindex="0" role="button">${this.leaving ? '<span class="spin"></span>' : I.out}<span class="name">${this.leaving ? "Signing out" : "Tap again to sign out every browser"}</span></div></div>`;
    return `<div class="menu">${signIn}</div><div class="group menu">${menuRow("logout", I.out, "Sign out")}${everywhere}</div>`;
  }

  spark(cls) {
    const v = this.rtts, w = 48, h = 12, max = Math.max(...v, 60);
    if (v.length < 2) return "";
    const pts = v.map((y, i) => `${((i * w) / (v.length - 1)).toFixed(1)},${(h - (Math.min(y, max) / max) * h).toFixed(1)}`);
    return `<svg class="spark ${cls}" viewBox="0 0 ${w} ${h}"><polyline points="${pts.join(" ")}"/></svg>`;
  }

  toggle(menu) {
    if (this.view && this.menu === menu) return this.close();
    if (this.active?.blocked()) return;
    this.menu = menu;
    this.showDetails();
    if (menu === "account" && Account.anywhere) Account.passkeys().then((list) => ((this.passkeys = list), this.render()));
  }

  showDetails() {
    this.view = "details";
    this.active = null;
    this.sure = null;
    $("pop").hidden = false;
    this.render();
  }

  close() {
    if (this.leaving) return;
    this.view = this.active = null;
    $("pop").hidden = true;
    this.render();
    this.con.term.focus();
  }

  click(e) {
    const copyBtn = e.target.closest("[data-copy]");
    if (copyBtn) return copyText(copyBtn.dataset.copy) && toast("Copied");
    const act = e.target.closest("[data-act]")?.dataset.act;
    if (this.view !== "details" || !act) return;
    if (act === "clear") return this.close(), this.con.clear();
    if (act === "logout") return Account.post("logout").finally(() => location.replace("/"));
    if (act === "everywhere") return this.everywhere();
    if (act === "restart" || act === "off") return this.confirm(act, () => this.con.control(act === "restart" ? "r" : "o"));
    if (act === "wake") return this.con.control("w");
    const View = { change: ChangeView, passkeys: PasskeysView, password: PasswordView, wol: WolView }[act];
    if (View) new View(this).open();
  }

  // The first tap asks, the second acts.
  confirm(act, fn) {
    if (this.sure !== act) return (this.sure = act), this.render();
    this.sure = null;
    fn();
  }

  everywhere() {
    if (this.leaving) return;
    this.confirm("everywhere", () => {
      this.leaving = true;
      this.sure = "everywhere";
      this.render();
      Account.post("logout-all").finally(() => location.replace("/"));
    });
  }
}

const menuRow = (act, icon, label, end = "") =>
  `<div class="item"><div class="row" data-act="${act}" tabindex="0" role="button">${icon}<span class="name">${label}</span><span class="lane">${end}</span></div></div>`;

function uptime(s) {
  const d = Math.floor(s / 86400), h = Math.floor((s % 86400) / 3600), m = Math.floor((s % 3600) / 60);
  if (d) return `${d}d ${h}h`;
  if (h) return `${h}h ${m}m`;
  return m ? `${m}m` : `${s}s`;
}

function toast(text, error = false) {
  const el = $("toast");
  el.innerHTML = `${error ? I.x : I.check}${esc(text)}`;
  el.classList.toggle("bad", error);
  el.hidden = false;
  clearTimeout(toast.timer);
  toast.timer = setTimeout(() => (el.hidden = true), 1400);
  return true;
}

addEventListener("DOMContentLoaded", () => new Console().connect());
