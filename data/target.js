// The target: the computer on the serial cable. Its chip menu (Restart, Power off, Wake,
// Wake-on-LAN), the card over the terminal when it isn't answering, and the Wake-on-LAN page.
// The board reports it in each status as target {name, cards, seen} and wol {mac, label}.

const Target = {
  ONLINE_S: 15,
  of: (info) => info?.target || { name: "", cards: "", seen: -1 },
  online: (info) => Target.of(info).seen >= 0 && Target.of(info).seen < Target.ONLINE_S,
  name: (info) => Target.of(info).name || "The target",

  // "wired-aabbccddeeff,wifi-..." as [{kind, mac}].
  cards: (info) =>
    Target.of(info)
      .cards.split(",")
      .filter(Boolean)
      .map((c) => ({ kind: c.split("-")[0], mac: c.split("-")[1].match(/../g).join(":") })),

  // The chip menu: state, then actions that fit it, then the Wake-on-LAN row.
  menu(status) {
    const info = status.info, on = Target.online(info), wol = info.wol || {};
    const state = on ? '<span class="muted state"><span class="ok-dot"></span>Online</span>' : '<span class="muted">Off or asleep</span>';
    const ask = (act, icon, label, sure) =>
      status.sure === act ? `<div class="item"><div class="row danger" data-act="${act}" tabindex="0" role="button">${icon}<span class="name">${sure}</span></div></div>` : menuRow(act, icon, label);
    const dim = (icon, label) => `<div class="item"><div class="row dim">${icon}<span class="name">${label}</span></div></div>`;
    const actions = on
      ? ask("restart", I.restart, "Restart", `Tap again to restart ${esc(Target.name(info))}`) + ask("off", I.power, "Power off", "Tap again to power off")
      : (wol.mac ? menuRow("wake", I.wake, "Wake") : "") + dim(I.restart, "Restart") + dim(I.power, "Power off");
    const wolEnd = `<span class="end">${esc(wol.mac ? wol.label || "On" : "Off")}<span class="lane">${I.chev}</span></span>`;
    return `<div class="pop-head">${I.laptop}<span class="grow">${esc(Target.name(info))}</span>${state}</div>
      <div class="group menu">${actions}</div>
      <div class="group menu"><div class="item"><div class="row" data-act="wol" tabindex="0" role="button">${I.wake}<span class="name">Wake-on-LAN</span>${wolEnd}</div></div></div>`;
  },
};

// Over the terminal while the board is up but the target isn't answering: how to set it up, or
// that it stopped, with Connect (ask its bridge to answer now) and Wake when that is set.
class TargetCard {
  constructor(status) {
    this.status = status;
    this.el = $("over");
    this.el.addEventListener("click", (e) => this.click(e));
  }

  render() {
    const info = this.status.info;
    const show = this.status.up && info && !Target.online(info);
    document.body.classList.toggle("lost", !!show);
    if (!show) this.trying = this.failed = false;
    const html = show ? this.card(info) : "";
    if (html === this.html) return;
    this.html = html;
    this.el.innerHTML = html;
    this.el.hidden = !show;
  }

  card(info) {
    if (Target.of(info).seen < 0) {
      const cmd = `curl -fsSL ${info.mode === "anywhere" ? "https" : "http"}://${info.host}/target.sh | sudo bash`;
      return `<div class="card">${tile(I.term)}<h2>Set up the target</h2><p class="muted">Run this on the computer tiny-kvm is plugged into.</p>
        <div class="cmd"><code>${esc(cmd)}</code><button class="btn icon ghost" data-copy="${esc(cmd)}" aria-label="Copy command">${I.copy}</button></div></div>`;
    }
    const since = new Date(Date.now() - Target.of(info).seen * 1000).toLocaleTimeString(undefined, { hour: "2-digit", minute: "2-digit" });
    const line = this.failed ? '<p class="errtxt">No answer. Check that it is on and the USB cable is in.</p>' : `<p class="muted">Its console stopped answering at ${since}.</p>`;
    const connect = this.trying ? '<button class="btn primary" disabled><span class="spin"></span>Connecting</button>' : '<button class="btn primary" data-do="connect">Connect</button>';
    const wake = info.wol?.mac ? `<button class="btn" data-do="wake">${I.wake}Wake</button>` : "";
    return `<div class="card">${tile(I.laptop)}<h2>${esc(Target.name(info))} isn't connected</h2>${line}<div class="btns">${connect}${wake}</div></div>`;
  }

  click(e) {
    const copy = e.target.closest("[data-copy]");
    if (copy) return copyText(copy.dataset.copy) && toast("Copied");
    const act = e.target.closest("[data-do]")?.dataset.do;
    if (act === "wake") this.status.con.control("w");
    if (act !== "connect") return;
    this.trying = true;
    this.failed = false;
    this.render();
    this.status.con.control("c");
    clearTimeout(this.timer);
    this.timer = setTimeout(() => {
      this.trying = false;
      this.failed = !Target.online(this.status.info);
      this.render();
    }, 5000);
  }
}

// Pick what Wake-on-LAN wakes: one of the target's cards, a device on the network, or a MAC.
class WolView extends MenuPage {
  open() {
    const wol = this.status.info.wol || {};
    this.cards = Target.cards(this.status.info);
    this.devices = [];
    this.picked = wol.mac || this.cards.find((c) => c.kind === "wired")?.mac || this.cards[0]?.mac || "manual";
    const buttons = wol.mac ? '<button class="btn primary" data-save>Save</button><button class="btn ghost danger" data-off>Turn off</button>' : '<button class="btn primary" data-save>Turn on</button>';
    this.show("Wake-on-LAN", `<div class="scroll" id="wol">${this.targetList()}<div id="wol-devs"></div>${this.manualRow(wol.mac)}</div>
      <p class="note" hidden></p><div class="foot">${buttons}</div>`, `<button class="btn icon ghost" data-scan aria-label="Scan">${I.refresh}</button>`);
    const pop = $("pop");
    pop.querySelector("[data-scan]").onclick = () => this.scan();
    pop.querySelector("[data-save]").onclick = (e) => this.save(e.currentTarget);
    pop.querySelector("[data-off]")?.addEventListener("click", (e) => this.turnOff(e.currentTarget));
    $("wol").onclick = (e) => this.pick(e.target.closest("[data-mac]"));
    this.mark();
    this.scan();
  }

  targetList() {
    if (!this.cards.length) return "";
    const kind = { wired: [I.wired, "Wired", ""], wifi: [wifi(-50), "Wi-Fi", " · from sleep only"] };
    return `<div class="label">${esc(Target.name(this.status.info))}</div><div class="pick">${this.cards
      .map((c) => this.option(c.mac, ...kind[c.kind].slice(0, 2), c.mac + kind[c.kind][2], kind[c.kind][1]))
      .join("")}</div>`;
  }

  option(mac, icon, name, sub, label) {
    return `<div class="item" data-mac="${esc(mac)}" data-label="${esc(label)}"><div class="row" tabindex="0" role="radio">${icon}<span class="txt"><b>${esc(name)}</b><span class="m">${esc(sub)}</span></span><span class="radio"></span></div></div>`;
  }

  manualRow(mac) {
    const known = !mac || this.cards.some((c) => c.mac === mac);
    if (!known) this.picked = "manual";
    return `<div class="pick"><div class="item" data-mac="manual"><div class="row" tabindex="0" role="radio">${I.plus}<span class="txt"><b>Enter a MAC address</b></span><span class="radio"></span></div>
      <div class="inrow"><label class="input"><input id="wol-mac" class="mono" value="${known ? "" : esc(mac)}" placeholder="aa:bb:cc:dd:ee:ff" aria-label="MAC address" spellcheck="false" autocomplete="off"></label></div></div></div>`;
  }

  // Devices from the board's ARP sweep, without the target's own cards.
  drawDevices(res) {
    const el = $("wol-devs");
    if (!el) return;
    const mine = new Set(this.cards.map((c) => c.mac));
    const list = res.devices.filter((d) => !mine.has(d.mac));
    const rows = list.map((d) => (d.ip === res.gateway ? this.option(d.mac, I.device, "Router", `${d.ip} · ${d.mac}`, "Router") : this.option(d.mac, I.device, d.ip, d.mac, d.ip)));
    const busy = res.scanning ? `<div class="item"><div class="row dim"><span class="spin"></span><span class="name">Scanning</span></div></div>` : "";
    el.innerHTML = rows.length || busy ? `<div class="label">On ${esc(this.status.info.ssid || "this network")}</div><div class="pick">${rows.join("")}${busy}</div>` : "";
    this.mark();
  }

  async scan() {
    const btn = $("pop").querySelector("[data-scan]");
    if (!btn || btn.classList.contains("busy")) return;
    btn.classList.add("busy");
    let res = await getJson("/api/devices?fresh=1");
    for (let i = 0; this.shown && res?.scanning && i < 40; i++) {
      this.drawDevices(res);
      await sleep(1000);
      res = await getJson("/api/devices");
    }
    if (this.shown && res) this.drawDevices(res);
    btn.classList.remove("busy");
  }

  pick(item) {
    if (!item) return;
    this.picked = item.dataset.mac;
    this.mark();
    if (this.picked === "manual") $("wol-mac").focus();
  }

  mark() {
    $("pop").querySelectorAll("[data-mac]").forEach((el) => el.classList.toggle("picked", el.dataset.mac === this.picked));
    $("pop").querySelector('[data-mac="manual"] .inrow').hidden = this.picked !== "manual";
  }

  async save(btn) {
    const manual = this.picked === "manual";
    const mac = manual ? $("wol-mac").value.trim() : this.picked;
    const label = manual ? "MAC" : $("pop").querySelector(`[data-mac="${this.picked}"]`)?.dataset.label || "";
    if (!mac) return this.note("Enter a MAC address", true);
    const res = await this.withBusy(btn, "Saving", () => post("/api/wol", { mac, label })).catch(() => ({ error: "Could not reach tiny-kvm" }));
    if (res.status !== 200) return this.note(esc(res.error || "Could not save"), true);
    this.status.info.wol = { mac: mac.toLowerCase(), label };
    if (this.shown) this.status.showDetails();
  }

  async turnOff(btn) {
    const res = await this.withBusy(btn, "Turning off", () => post("/api/wol", { mac: "" })).catch(() => ({}));
    if (res.status !== 200) return this.note("Could not turn it off", true);
    this.status.info.wol = { mac: "", label: "" };
    if (this.shown) this.status.showDetails();
  }
}

const tile = (icon) => `<span class="tile-ico">${icon}</span>`;
const getJson = (path) => fetch(path).then((r) => (r.ok ? r.json() : null)).catch(() => null);
