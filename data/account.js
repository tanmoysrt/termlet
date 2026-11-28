// Pages inside the console menu: Wi-Fi, passkeys, password, sign out everywhere.

// Sign-in differs by mode: passkeys on the relay (/_auth/...), or the board's password (/api/...).
const Account = {
  anywhere: false,

  init(mode) {
    this.anywhere = mode === "anywhere";
    this.ready = this.anywhere ? loadScript("/_auth/passkey.js") : Promise.resolve();
  },

  async post(path, data = {}) {
    if (!this.anywhere) return post(`/api/${path}`, data);
    await this.ready;
    return Passkey.post(`/_auth/${path}`, data);
  },

  passkeys: () => fetch("/_auth/passkeys").then((r) => (r.ok ? r.json() : [])),
};

// A page in the menu, with a back button to the details.
class MenuPage {
  constructor(status) {
    this.status = status;
  }

  show(title, body, headEnd = "") {
    this.status.view = "sub";
    this.status.active = this;
    $("pop").innerHTML = `<div class="pop-head"><button class="btn icon ghost" data-back aria-label="Back">${I.back}</button><span class="grow">${title}</span>${headEnd}</div>${body}`;
    $("pop").querySelector("[data-back]").onclick = (e) => {
      e.stopPropagation();
      if (!this.blocked()) this.status.showDetails();
    };
  }

  blocked() {
    return this.busy;
  }

  // Async work finishes after the owner may have left this page.
  get shown() {
    return this.status.active === this;
  }

  note(text, error = false) {
    const el = $("pop").querySelector(".note");
    el.classList.toggle("errtxt", error);
    el.innerHTML = text;
    el.hidden = !text;
  }

  // Mark the row's button as busy while fn runs.
  async withBusy(button, label, fn) {
    const old = button.innerHTML;
    button.disabled = this.busy = true;
    button.innerHTML = `<span class="spin"></span>${label}`;
    try {
      return await fn();
    } finally {
      button.disabled = this.busy = false;
      button.innerHTML = old;
    }
  }
}

class ChangeView extends MenuPage {
  open() {
    this.current = this.status.info?.ssid || "";
    this.show("Change network", '<div class="group net-list" id="nets"></div><p class="note" hidden></p>', `<button class="btn icon ghost" data-scan aria-label="Scan">${I.refresh}</button>`);
    $("pop").querySelector("[data-scan]").onclick = () => this.scan(true);
    this.list = new NetList($("nets"), { current: this.current, onJoin: (ssid, pass) => this.join(ssid, pass) });
    this.scan(true);
  }

  blocked() {
    return this.list.busy;
  }

  async scan(fresh) {
    const btn = $("pop").querySelector("[data-scan]");
    if (!btn || btn.classList.contains("busy")) return;
    btn.classList.add("busy");
    this.list.showScanning();
    const withCurrent = (res) => (res.networks.some((n) => n.ssid === this.current) ? res.networks : [{ ssid: this.current, rssi: this.status.info?.rssi ?? -60, lock: true }, ...res.networks]);
    await Net.scanAll(fresh, (res) => this.shown && this.list.setNetworks(withCurrent(res))).catch(() => {});
    btn.classList.remove("busy");
  }

  async join(ssid, pass) {
    this.list.setBusy(true);
    const res = await Net.join(ssid, pass).catch(() => ({ error: "Could not reach tiny-kvm" }));
    const st = res.error ? { state: "failed", reason: res.error } : await Net.waitForJoin(ssid);
    if (!this.shown) return;
    if (st.state === "joined") return this.note(Account.anywhere ? `tiny-kvm moved to ${esc(ssid)}. It reconnects in a moment.` : `tiny-kvm moved to ${esc(ssid)}. Open ${esc(st.host)} on that network.`);
    this.list.setBusy(false);
    this.list.setError(st.reason);
  }
}

class PasskeysView extends MenuPage {
  open() {
    this.show("Passkeys", `<div class="group pk" id="pks"><div class="item"><div class="row"><span class="skel grow"></span></div></div></div><p class="note" hidden></p>
      <div class="group menu">${menuRow("add", I.plus, "Add a passkey on this device")}${menuRow("another", I.phone, "Add one on another device", I.chev)}</div>`);
    $("pop").querySelector('[data-act="add"]').onclick = () => this.addHere();
    $("pop").querySelector('[data-act="another"]').onclick = () => new AnotherView(this.status).open();
    $("pks").onclick = (e) => this.removeClick(e.target.closest("[data-remove]"));
    this.load();
  }

  async load() {
    const list = await Account.passkeys();
    if (!this.shown) return;
    this.status.passkeys = list;
    $("pks").innerHTML = list.map((pk) => this.row(pk, list.length > 1)).join("");
  }

  row(pk, removable) {
    const icon = /phone|android|pixel|galaxy|ipad/i.test(pk.name) ? I.phone : I.laptop;
    const when = pk.current ? "This device" : `Added ${new Date(pk.created).toLocaleDateString(undefined, { day: "numeric", month: "short" })}`;
    const remove = removable ? `<button class="btn icon ghost" data-remove="${esc(pk.id)}" aria-label="Remove ${esc(pk.name)}">${I.trash}</button>` : "";
    return `<div class="item"><div class="row">${icon}<span class="name">${esc(pk.name)}<small>${when}</small></span><span class="act">${remove}</span></div></div>`;
  }

  // The first tap asks, the second removes. Removing this device's passkey signs it out.
  async removeClick(btn) {
    if (!btn) return;
    if (!btn.classList.contains("sure")) {
      btn.classList.add("sure");
      btn.classList.remove("icon");
      btn.textContent = "Remove";
      return;
    }
    const res = await this.withBusy(btn, "", () => Account.post("passkeys/remove", { id: btn.dataset.remove }));
    if (res.status !== 200) return this.note(esc(res.error || "Could not remove it"), true);
    this.load();
  }

  async addHere() {
    this.note("");
    try {
      await Account.ready;
      const res = await Passkey.add();
      if (res.status !== 200) return this.note(esc(res.error || "Could not add the passkey"), true);
      this.load();
    } catch (e) {
      this.note(esc(Passkey.message(e)), true);
    }
  }
}

// A code for a device that has no passkey yet. Polls until a new passkey shows up.
class AnotherView extends MenuPage {
  async open() {
    this.show("Add on another device", '<div class="group kv" id="another"></div><p class="note"><span class="waiting"><span class="spin"></span>Getting a code</span></p>');
    const before = (await Account.passkeys()).length;
    const res = await Account.post("code");
    if (!this.shown) return;
    if (res.status !== 200) return this.note(esc(res.error || "Could not get a code"), true);
    const code = `<span class="code">${res.code.slice(0, 3)} ${res.code.slice(3)}</span>`;
    $("another").innerHTML = kvRow("Open", `<span class="trunc">${esc(res.host)}</span>`, `https://${res.host}/add`) + kvRow("Code", code, res.code);
    this.note(`<span class="waiting"><span class="spin"></span>Waiting · the code works once, for ${res.ttl / 60} minutes</span>`);
    this.wait(before, Date.now() + res.ttl * 1000);
  }

  async wait(before, until) {
    while (this.shown && Date.now() < until) {
      await sleep(2000);
      const list = this.shown ? await Account.passkeys().catch(() => []) : [];
      if (list.length <= before) continue;
      this.status.passkeys = list;
      this.note(`${I.check} Added ${esc(list[list.length - 1].name)}`);
      await sleep(1500);
      if (this.shown) new PasskeysView(this.status).open();
      return;
    }
    if (this.shown) this.note("The code expired. Go back and try again.", true);
  }
}

class PasswordView extends MenuPage {
  open() {
    const field = (ph, auto) => `<label class="input"><input type="password" placeholder="${ph}" aria-label="${ph}" maxlength="64" autocomplete="${auto}"></label>`;
    this.show("Change password", `<div class="form">${field("Current password", "current-password")}${field("New password", "new-password")}${field("Confirm new password", "new-password")}
      <button class="btn primary" type="button">Save</button></div><p class="note">Other devices are signed out.</p>`);
    this.inputs = [...$("pop").querySelectorAll("input")];
    const btn = $("pop").querySelector(".btn.primary");
    btn.onclick = () => this.save(btn);
    this.inputs[2].addEventListener("keydown", (e) => e.key === "Enter" && this.save(btn));
    this.inputs[0].focus();
  }

  async save(btn) {
    const [current, pass, confirm] = this.inputs.map((i) => i.value);
    if (pass.length < 8) return this.fail("Use at least 8 characters", 1);
    if (pass !== confirm) return this.fail("Passwords don't match", 2);
    const res = await this.withBusy(btn, "Saving", () => Account.post("password/change", { current, pass })).catch(() => ({ error: "Could not reach tiny-kvm" }));
    if (res.status === 429) return this.fail(`Too many tries. Wait ${res.wait} s.`, 0);
    if (res.status !== 200) return this.fail(res.error || "Could not save", 0);
    this.inputs.forEach((i) => (i.value = ""));
    this.note(`${I.check} Saved. Other devices are signed out.`);
  }

  fail(msg, field) {
    this.inputs.forEach((input, i) => input.parentNode.classList.toggle("err", i === field));
    this.note(esc(msg), true);
  }
}

class EverywhereView extends MenuPage {
  open() {
    const how = Account.anywhere ? " with a passkey" : "";
    this.show("Sign out everywhere", `<p class="note">Every browser that is signed in, this one too, has to sign in again${how}.</p><div class="form"><button class="btn primary" type="button">Sign out everywhere</button></div>`);
    const btn = $("pop").querySelector(".btn.primary");
    btn.onclick = () => this.withBusy(btn, "Signing out", () => Account.post("logout-all")).finally(() => location.replace("/"));
  }
}
