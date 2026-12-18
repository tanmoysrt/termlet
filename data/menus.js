import { BoardApi, postForm, sleep } from "./api.js";
import {
  ICONS,
  WifiNetworkList,
  escapeHtml,
  loadScriptOnce,
  renderKeyValueRow,
  renderMenuRow,
} from "./ui.js";

const byId = (id) => document.getElementById(id);
const getPasskey = () => (typeof Passkey !== "undefined" ? Passkey : window.Passkey);

/**
 * Abstracts authentication endpoints across Home mode (/api/*) and Anywhere mode (/_auth/*).
 */
export const AccountClient = {
  isAnywhere: false,
  readyPromise: Promise.resolve(),

  init(mode) {
    this.isAnywhere = mode === "anywhere";
    this.readyPromise = this.isAnywhere ? loadScriptOnce("/_auth/passkey.js") : Promise.resolve();
  },

  async post(actionPath, data = {}) {
    if (!this.isAnywhere) {
      return postForm(`/api/${actionPath}`, data);
    }
    await this.readyPromise;
    return getPasskey().post(`/_auth/${actionPath}`, data);
  },

  async listPasskeys() {
    const response = await fetch("/_auth/passkeys");
    return response.ok ? response.json() : [];
  },
};

/**
 * Base class for sub-pages rendered inside the status popover with a back button.
 */
export class MenuPage {
  constructor(statusController) {
    this.status = statusController;
    this.busy = false;
  }

  show(title, bodyHtml, headerTrailingHtml = "") {
    this.status.view = "sub";
    this.status.activePage = this;

    const popover = byId("pop");
    popover.classList.remove("small");
    popover.innerHTML = `
      <div class="pop-head">
        <button class="btn icon ghost" data-back aria-label="Back">${ICONS.back}</button>
        <span class="grow">${title}</span>
        ${headerTrailingHtml}
      </div>
      ${bodyHtml}`;

    popover.querySelector("[data-back]").onclick = (event) => {
      event.stopPropagation();
      if (!this.isBlocked()) {
        this.status.showDetails();
      }
    };
  }

  isBlocked() {
    return this.busy;
  }

  get isVisible() {
    return this.status.activePage === this;
  }

  setNote(html, isError = false) {
    const noteEl = byId("pop").querySelector(".note");
    noteEl.classList.toggle("errtxt", isError);
    noteEl.innerHTML = html;
    noteEl.hidden = !html;
  }

  async withBusy(button, busyLabel, action) {
    const originalHtml = button.innerHTML;
    this.busy = true;
    button.disabled = true;
    button.innerHTML = `<span class="spin"></span>${busyLabel}`;
    try {
      return await action();
    } finally {
      this.busy = false;
      button.disabled = false;
      button.innerHTML = originalHtml;
    }
  }
}

export class WifiChangeView extends MenuPage {
  open() {
    this.currentSsid = this.status.info?.ssid || "";
    this.show(
      "Change network",
      '<div class="group net-list" id="nets"></div><p class="note" hidden></p>',
      `<button class="btn icon ghost" data-scan aria-label="Scan">${ICONS.refresh}</button>`,
    );

    byId("pop").querySelector("[data-scan]").onclick = () => this.scan(true);
    this.networkList = new WifiNetworkList(byId("nets"), {
      current: this.currentSsid,
      onJoin: (ssid, password) => this.join(ssid, password),
    });
    this.scan(true);
  }

  isBlocked() {
    return this.networkList.busy;
  }

  async scan(fresh) {
    const scanButton = byId("pop").querySelector("[data-scan]");
    if (!scanButton || scanButton.classList.contains("busy")) {
      return;
    }

    scanButton.classList.add("busy");
    this.networkList.showScanning();

    const includeCurrent = (result) => {
      if (!this.currentSsid || result.networks.some((network) => network.ssid === this.currentSsid)) {
        return result.networks;
      }
      return [
        { ssid: this.currentSsid, rssi: this.status.info?.rssi ?? -60, lock: true },
        ...result.networks,
      ];
    };

    await BoardApi.scanAllWifi(fresh, (result) => {
      if (this.isVisible) {
        this.networkList.setNetworks(includeCurrent(result));
      }
    }).catch(() => {});

    scanButton.classList.remove("busy");
  }

  async join(ssid, password) {
    this.networkList.setBusy(true);
    const startResult = await BoardApi.joinWifi(ssid, password).catch(() => ({
      error: "Could not reach termlet",
    }));

    const outcome = startResult.error
      ? { state: "failed", reason: startResult.error }
      : await BoardApi.waitForWifiJoin(ssid);

    if (!this.isVisible) {
      return;
    }

    if (outcome.state === "joined") {
      const message = AccountClient.isAnywhere
        ? `termlet moved to ${escapeHtml(ssid)}. It reconnects in a moment.`
        : `termlet moved to ${escapeHtml(ssid)}. Open ${escapeHtml(outcome.host)} on that network.`;
      this.setNote(message);
      return;
    }

    this.networkList.setBusy(false);
    this.networkList.setError(outcome.reason);
  }
}

export class PasskeysView extends MenuPage {
  open() {
    this.show(
      "Passkeys",
      `<div class="group pk" id="pks">
         <div class="item"><div class="row"><span class="skel grow"></span></div></div>
       </div>
       <p class="note" hidden></p>
       <div class="group menu">
         ${renderMenuRow("add", ICONS.plus, "Add a passkey on this device")}
         ${renderMenuRow("another", ICONS.phone, "Add one on another device", ICONS.chevron)}
       </div>`,
    );

    byId("pop").querySelector('[data-act="add"]').onclick = () => this.addOnThisDevice();
    byId("pop").querySelector('[data-act="another"]').onclick = () =>
      new AddDeviceView(this.status).open();
    byId("pks").onclick = (event) => this.handleRemoveClick(event.target.closest("[data-remove]"));
    this.loadPasskeys();
  }

  async loadPasskeys() {
    const passkeys = await AccountClient.listPasskeys();
    if (!this.isVisible) {
      return;
    }

    this.status.passkeys = passkeys;
    byId("pks").innerHTML = passkeys
      .map((passkey) => this.renderPasskeyRow(passkey, passkeys.length > 1))
      .join("");
  }

  renderPasskeyRow(passkey, isRemovable) {
    const icon = /phone|android|pixel|galaxy|ipad/i.test(passkey.name)
      ? ICONS.phone
      : ICONS.laptop;
    const addedLabel = passkey.current
      ? "This device"
      : `Added ${new Date(passkey.created).toLocaleDateString(undefined, {
          day: "numeric",
          month: "short",
        })}`;
    const removeButton = isRemovable
      ? `<button class="btn icon ghost" data-remove="${escapeHtml(passkey.id)}" aria-label="Remove ${escapeHtml(passkey.name)}">${ICONS.trash}</button>`
      : "";

    return `
      <div class="item">
        <div class="row">
          ${icon}
          <span class="name">${escapeHtml(passkey.name)}<small>${addedLabel}</small></span>
          <span class="act">${removeButton}</span>
        </div>
      </div>`;
  }

  async handleRemoveClick(button) {
    if (!button) {
      return;
    }

    if (!button.classList.contains("sure")) {
      button.classList.add("sure");
      button.classList.remove("icon");
      button.textContent = "Remove";
      return;
    }

    const result = await this.withBusy(button, "", () =>
      AccountClient.post("passkeys/remove", { id: button.dataset.remove }),
    );
    if (result.status !== 200) {
      this.setNote(escapeHtml(result.error || "Could not remove it"), true);
      return;
    }
    this.loadPasskeys();
  }

  async addOnThisDevice() {
    this.setNote("");
    try {
      await AccountClient.readyPromise;
      const result = await getPasskey().add();
      if (result.status !== 200) {
        this.setNote(escapeHtml(result.error || "Could not add the passkey"), true);
        return;
      }
      this.loadPasskeys();
    } catch (error) {
      this.setNote(escapeHtml(getPasskey().message(error)), true);
    }
  }
}

export class AddDeviceView extends MenuPage {
  async open() {
    this.show(
      "Add on another device",
      '<div class="group kv" id="another"></div><p class="note"><span class="waiting"><span class="spin"></span>Getting a code</span></p>',
    );

    const existingCount = (await AccountClient.listPasskeys()).length;
    const result = await AccountClient.post("code");
    if (!this.isVisible) {
      return;
    }

    if (result.status !== 200) {
      this.setNote(escapeHtml(result.error || "Could not get a code"), true);
      return;
    }

    const formattedCode = `<span class="code">${result.code.slice(0, 3)} ${result.code.slice(3)}</span>`;
    byId("another").innerHTML =
      renderKeyValueRow("Open", `<span class="trunc">${escapeHtml(result.host)}</span>`, `https://${result.host}/add`) +
      renderKeyValueRow("Code", formattedCode, result.code);
    this.setNote(
      `<span class="waiting"><span class="spin"></span>Waiting · the code works once, for ${result.ttl / 60} minutes</span>`,
    );

    this.pollForNewPasskey(existingCount, Date.now() + result.ttl * 1000);
  }

  async pollForNewPasskey(previousCount, expiresAtMs) {
    while (this.isVisible && Date.now() < expiresAtMs) {
      await sleep(2000);
      if (!this.isVisible) {
        return;
      }

      const passkeys = await AccountClient.listPasskeys().catch(() => []);
      if (passkeys.length <= previousCount) {
        continue;
      }

      this.status.passkeys = passkeys;
      const newest = passkeys[passkeys.length - 1];
      this.setNote(`${ICONS.check} Added ${escapeHtml(newest.name)}`);
      await sleep(1500);
      if (this.isVisible) {
        new PasskeysView(this.status).open();
      }
      return;
    }

    if (this.isVisible) {
      this.setNote("The code expired. Go back and try again.", true);
    }
  }
}

export class ChangePasswordView extends MenuPage {
  open() {
    const fieldHtml = (placeholder, autocomplete) =>
      `<label class="input"><input type="password" placeholder="${placeholder}" aria-label="${placeholder}" maxlength="64" autocomplete="${autocomplete}"></label>`;

    this.show(
      "Change password",
      `<div class="form">
         ${fieldHtml("Current password", "current-password")}
         ${fieldHtml("New password", "new-password")}
         ${fieldHtml("Confirm new password", "new-password")}
         <button class="btn primary" type="button">Save</button>
       </div>
       <p class="note">Other devices are signed out.</p>`,
    );

    const popover = byId("pop");
    this.inputs = [...popover.querySelectorAll("input")];
    const saveButton = popover.querySelector(".btn.primary");
    saveButton.onclick = () => this.save(saveButton);
    this.inputs[2].addEventListener("keydown", (event) => {
      if (event.key === "Enter") {
        this.save(saveButton);
      }
    });
    this.inputs[0].focus();
  }

  async save(button) {
    const [current, nextPassword, confirm] = this.inputs.map((input) => input.value);
    if (nextPassword.length < 8) {
      this.showFieldError("Use at least 8 characters", 1);
      return;
    }
    if (nextPassword !== confirm) {
      this.showFieldError("Passwords don't match", 2);
      return;
    }

    const result = await this.withBusy(button, "Saving", () =>
      AccountClient.post("password/change", { current, pass: nextPassword }),
    ).catch(() => ({ error: "Could not reach termlet" }));

    if (result.status === 429) {
      this.showFieldError(`Too many tries. Wait ${result.wait} s.`, 0);
      return;
    }
    if (result.status !== 200) {
      this.showFieldError(result.error || "Could not save", 0);
      return;
    }

    this.inputs.forEach((input) => {
      input.value = "";
    });
    this.setNote(`${ICONS.check} Saved. Other devices are signed out.`);
  }

  showFieldError(message, fieldIndex) {
    this.inputs.forEach((input, index) => {
      input.parentNode.classList.toggle("err", index === fieldIndex);
    });
    this.setNote(escapeHtml(message), true);
  }
}
