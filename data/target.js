import { BoardApi, sleep } from "./api.js";
import { MenuPage } from "./menus.js";
import { ICONS, copyText, escapeHtml, renderMenuRow, renderWifiIcon } from "./ui.js";

const byId = (id) => document.getElementById(id);

const renderIconTile = (iconHtml) => `<span class="tile-ico">${iconHtml}</span>`;

/**
 * Target host helpers and menu rendering for the computer attached to the USB serial port.
 */
export const TargetModel = {
  ONLINE_WINDOW_SECONDS: 15,

  of(statusInfo) {
    return statusInfo?.target || { name: "", cards: "", seen: -1 };
  },

  isOnline(statusInfo) {
    const target = TargetModel.of(statusInfo);
    return target.seen >= 0 && target.seen < TargetModel.ONLINE_WINDOW_SECONDS;
  },

  displayName(statusInfo) {
    return TargetModel.of(statusInfo).name || "The target";
  },

  parseCards(statusInfo) {
    return TargetModel.of(statusInfo)
      .cards.split(",")
      .filter((entry) => /^(wired|wifi)-[0-9a-f]{12}$/i.test(entry))
      .map((entry) => {
        const [kind, rawMac] = entry.split("-");
        return { kind: kind.toLowerCase(), mac: rawMac.toLowerCase().match(/../g).join(":") };
      });
  },

  renderMenu(statusController) {
    const info = statusController.info;
    const online = TargetModel.isOnline(info);
    const wol = info.wol || {};
    const statusBadge = online
      ? '<span class="muted state"><span class="ok-dot"></span>Online</span>'
      : '<span class="muted">Off or asleep</span>';

    const confirmRow = (action, icon, label, confirmLabel) =>
      statusController.pendingConfirm === action
        ? `<div class="item"><div class="row danger" data-act="${action}" tabindex="0" role="button">${icon}<span class="name">${confirmLabel}</span></div></div>`
        : renderMenuRow(action, icon, label);

    const disabledRow = (icon, label) =>
      `<div class="item"><div class="row dim">${icon}<span class="name">${label}</span></div></div>`;

    const actionRows = online
      ? confirmRow("restart", ICONS.restart, "Restart", `Tap again to restart ${escapeHtml(TargetModel.displayName(info))}`) +
        confirmRow("off", ICONS.power, "Power off", "Tap again to power off")
      : (wol.mac ? renderMenuRow("wake", ICONS.wake, "Wake") : "") +
        disabledRow(ICONS.restart, "Restart") +
        disabledRow(ICONS.power, "Power off");

    const wolBadge = `<span class="end">${escapeHtml(wol.mac ? wol.label || "On" : "Off")}<span class="lane">${ICONS.chevron}</span></span>`;

    return `
      <div class="pop-head">
        ${ICONS.laptop}
        <span class="grow">${escapeHtml(TargetModel.displayName(info))}</span>
        ${statusBadge}
      </div>
      <div class="group menu">${actionRows}</div>
      <div class="group menu">
        <div class="item">
          <div class="row" data-act="wol" tabindex="0" role="button">
            ${ICONS.wake}
            <span class="name">Wake-on-LAN</span>
            ${wolBadge}
          </div>
        </div>
      </div>`;
  },
};

/**
 * Overlay card displayed over the terminal when the board is reachable but the target bridge
 * has never connected or stopped answering heartbeats.
 */
export class TargetOfflineCard {
  constructor(statusController, onToast) {
    this.status = statusController;
    this.onToast = onToast;
    this.container = byId("over");
    this.isProbing = false;
    this.probeFailed = false;
    this.renderedHtml = "";
    this.probeTimer = null;

    this.container.addEventListener("click", (event) => this.handleClick(event));
  }

  render() {
    const info = this.status.info;
    const shouldShow = this.status.isOnline && Boolean(info) && !TargetModel.isOnline(info);

    document.body.classList.toggle("lost", shouldShow);
    if (!shouldShow) {
      this.isProbing = false;
      this.probeFailed = false;
    }

    const nextHtml = shouldShow ? this.buildCardHtml(info) : "";
    if (nextHtml === this.renderedHtml) {
      return;
    }

    this.renderedHtml = nextHtml;
    this.container.innerHTML = nextHtml;
    this.container.hidden = !shouldShow;
  }

  buildCardHtml(info) {
    if (TargetModel.of(info).seen < 0) {
      const protocol = info.mode === "anywhere" ? "https" : "http";
      const installCmd = `curl -fsSL ${protocol}://${info.host}/target.sh | sudo bash`;
      return `
        <div class="card">
          ${renderIconTile(ICONS.terminal)}
          <h2>Set up the target</h2>
          <p class="muted">Run this on the computer termlet is plugged into.</p>
          <div class="cmd">
            <code>${escapeHtml(installCmd)}</code>
            <button class="btn icon ghost" data-copy="${escapeHtml(installCmd)}" aria-label="Copy command">${ICONS.copy}</button>
          </div>
        </div>`;
    }

    const lostAt = new Date(Date.now() - TargetModel.of(info).seen * 1000).toLocaleTimeString(
      undefined,
      { hour: "2-digit", minute: "2-digit" },
    );
    const statusLine = this.probeFailed
      ? '<p class="errtxt">No answer. Check that it is on and the USB cable is in.</p>'
      : `<p class="muted">Its console stopped answering at ${lostAt}.</p>`;
    const connectButton = this.isProbing
      ? '<button class="btn primary" disabled><span class="spin"></span>Connecting</button>'
      : '<button class="btn primary" data-do="connect">Connect</button>';
    const wakeButton = info.wol?.mac
      ? `<button class="btn" data-do="wake">${ICONS.wake}Wake</button>`
      : "";

    return `
      <div class="card">
        ${renderIconTile(ICONS.laptop)}
        <h2>${escapeHtml(TargetModel.displayName(info))} isn't connected</h2>
        ${statusLine}
        <div class="btns">${connectButton}${wakeButton}</div>
      </div>`;
  }

  handleClick(event) {
    const copyButton = event.target.closest("[data-copy]");
    if (copyButton) {
      if (copyText(copyButton.dataset.copy)) {
        this.onToast("Copied");
      }
      return;
    }

    const action = event.target.closest("[data-do]")?.dataset.do;
    if (action === "wake") {
      this.status.console.sendControl("w");
      return;
    }
    if (action !== "connect") {
      return;
    }

    this.isProbing = true;
    this.probeFailed = false;
    this.render();
    this.status.console.sendControl("c");

    clearTimeout(this.probeTimer);
    this.probeTimer = setTimeout(() => {
      this.isProbing = false;
      this.probeFailed = !TargetModel.isOnline(this.status.info);
      this.render();
    }, 5000);
  }
}

/**
 * Wake-on-LAN target selector: chooses one of the target's reported NICs, a LAN device
 * discovered by ARP scan, or a manually entered MAC address.
 */
export class WakeOnLanView extends MenuPage {
  open() {
    const wol = this.status.info.wol || {};
    this.cards = TargetModel.parseCards(this.status.info);
    this.selectedMac =
      wol.mac ||
      this.cards.find((card) => card.kind === "wired")?.mac ||
      this.cards[0]?.mac ||
      "manual";

    const footerButtons = wol.mac
      ? '<button class="btn primary" data-save>Save</button><button class="btn ghost danger" data-off>Turn off</button>'
      : '<button class="btn primary" data-save>Turn on</button>';

    this.show(
      "Wake-on-LAN",
      `<div class="scroll" id="wol">
         ${this.renderTargetCards()}
         <div id="wol-devs"></div>
         ${this.renderManualOption(wol.mac)}
       </div>
       <p class="note" hidden></p>
       <div class="foot">${footerButtons}</div>`,
      `<button class="btn icon ghost" data-scan aria-label="Scan">${ICONS.refresh}</button>`,
    );

    const popover = byId("pop");
    popover.querySelector("[data-scan]").onclick = () => this.scanLan();
    popover.querySelector("[data-save]").onclick = (event) => this.save(event.currentTarget);
    popover
      .querySelector("[data-off]")
      ?.addEventListener("click", (event) => this.turnOff(event.currentTarget));
    byId("wol").onclick = (event) => this.selectItem(event.target.closest("[data-mac]"));

    this.updateSelectionHighlight();
    this.scanLan();
  }

  renderTargetCards() {
    if (this.cards.length === 0) {
      return "";
    }

    const cardMeta = {
      wired: { icon: ICONS.wired, title: "Wired", suffix: "" },
      wifi: { icon: renderWifiIcon(-50), title: "Wi-Fi", suffix: " · from sleep only" },
    };

    const rows = this.cards
      .map((card) => {
        const meta = cardMeta[card.kind];
        return this.renderOptionRow(
          card.mac,
          meta.icon,
          meta.title,
          card.mac + meta.suffix,
          meta.title,
        );
      })
      .join("");

    return `<div class="label">${escapeHtml(TargetModel.displayName(this.status.info))}</div><div class="pick">${rows}</div>`;
  }

  renderOptionRow(mac, iconHtml, title, subtitle, label) {
    return `
      <div class="item" data-mac="${escapeHtml(mac)}" data-label="${escapeHtml(label)}">
        <div class="row" tabindex="0" role="radio">
          ${iconHtml}
          <span class="txt"><b>${escapeHtml(title)}</b><span class="m">${escapeHtml(subtitle)}</span></span>
          <span class="radio"></span>
        </div>
      </div>`;
  }

  renderManualOption(savedMac) {
    const isKnownCard = !savedMac || this.cards.some((card) => card.mac === savedMac);
    if (!isKnownCard) {
      this.selectedMac = "manual";
    }

    return `
      <div class="pick">
        <div class="item" data-mac="manual">
          <div class="row" tabindex="0" role="radio">
            ${ICONS.plus}
            <span class="txt"><b>Enter a MAC address</b></span>
            <span class="radio"></span>
          </div>
          <div class="inrow">
            <label class="input">
              <input id="wol-mac" class="mono" value="${isKnownCard ? "" : escapeHtml(savedMac)}" placeholder="aa:bb:cc:dd:ee:ff" aria-label="MAC address" spellcheck="false" autocomplete="off">
            </label>
          </div>
        </div>
      </div>`;
  }

  renderDiscoveredDevices(result) {
    const container = byId("wol-devs");
    if (!container) {
      return;
    }

    const targetMacs = new Set(this.cards.map((card) => card.mac));
    const otherDevices = result.devices.filter((device) => !targetMacs.has(device.mac));
    const rows = otherDevices.map((device) =>
      device.ip === result.gateway
        ? this.renderOptionRow(device.mac, ICONS.device, "Router", `${device.ip} · ${device.mac}`, "Router")
        : this.renderOptionRow(device.mac, ICONS.device, device.ip, device.mac, device.ip),
    );

    const scanningRow = result.scanning
      ? '<div class="item"><div class="row dim"><span class="spin"></span><span class="name">Scanning</span></div></div>'
      : "";

    container.innerHTML =
      rows.length > 0 || scanningRow
        ? `<div class="label">On ${escapeHtml(this.status.info.ssid || "this network")}</div><div class="pick">${rows.join("")}${scanningRow}</div>`
        : "";
    this.updateSelectionHighlight();
  }

  async scanLan() {
    const scanButton = byId("pop").querySelector("[data-scan]");
    if (!scanButton || scanButton.classList.contains("busy")) {
      return;
    }

    scanButton.classList.add("busy");
    let result = await BoardApi.fetchLanDevices(true);
    for (let attempt = 0; this.isVisible && result?.scanning && attempt < 40; attempt++) {
      this.renderDiscoveredDevices(result);
      await sleep(1000);
      result = await BoardApi.fetchLanDevices(false);
    }

    if (this.isVisible && result) {
      this.renderDiscoveredDevices(result);
    }
    scanButton.classList.remove("busy");
  }

  selectItem(item) {
    if (!item) {
      return;
    }
    this.selectedMac = item.dataset.mac;
    this.updateSelectionHighlight();
    if (this.selectedMac === "manual") {
      byId("wol-mac").focus();
    }
  }

  updateSelectionHighlight() {
    const popover = byId("pop");
    popover
      .querySelectorAll("[data-mac]")
      .forEach((item) => item.classList.toggle("picked", item.dataset.mac === this.selectedMac));
    popover.querySelector('[data-mac="manual"] .inrow').hidden = this.selectedMac !== "manual";
  }

  async save(button) {
    const isManual = this.selectedMac === "manual";
    const mac = isManual ? byId("wol-mac").value.trim() : this.selectedMac;
    const label = isManual
      ? "MAC"
      : byId("pop").querySelector(`[data-mac="${this.selectedMac}"]`)?.dataset.label || "";

    if (!mac) {
      this.setNote("Enter a MAC address", true);
      return;
    }

    const result = await this.withBusy(button, "Saving", () =>
      BoardApi.saveWakeOnLan(mac, label),
    ).catch(() => ({ error: "Could not reach termlet" }));

    if (result.status !== 200) {
      this.setNote(escapeHtml(result.error || "Could not save"), true);
      return;
    }

    this.status.info.wol = { mac: mac.toLowerCase(), label };
    if (this.isVisible) {
      this.status.showDetails();
    }
  }

  async turnOff(button) {
    const result = await this.withBusy(button, "Turning off", () =>
      BoardApi.saveWakeOnLan(""),
    ).catch(() => ({}));

    if (result.status !== 200) {
      this.setNote("Could not turn it off", true);
      return;
    }

    this.status.info.wol = { mac: "", label: "" };
    if (this.isVisible) {
      this.status.showDetails();
    }
  }
}
