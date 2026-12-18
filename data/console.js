import { BoardApi } from "./api.js";
import {
  AccountClient,
  ChangePasswordView,
  PasskeysView,
  WifiChangeView,
} from "./menus.js";
import { TargetModel, TargetOfflineCard, WakeOnLanView } from "./target.js";
import {
  ICONS,
  copyText,
  escapeHtml,
  renderKeyValueRow,
  renderMenuRow,
  renderWifiIcon,
} from "./ui.js";

const byId = (id) => document.getElementById(id);
const textEncoder = new TextEncoder();

const TOUCH_KEY_SEQUENCES = Object.freeze({
  esc: "\x1b",
  tab: "\t",
  "ctrl-c": "\x03",
  "ctrl-d": "\x04",
  up: "\x1b[A",
  down: "\x1b[B",
  right: "\x1b[C",
  left: "\x1b[D",
});

const SUB_VIEWS = {
  change: WifiChangeView,
  passkeys: PasskeysView,
  password: ChangePasswordView,
  wol: WakeOnLanView,
};

let toastTimer = null;

function showToast(text, isError = false) {
  const toastEl = byId("toast");
  toastEl.innerHTML = `${isError ? ICONS.close : ICONS.check}${escapeHtml(text)}`;
  toastEl.classList.toggle("bad", isError);
  toastEl.hidden = false;

  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => {
    toastEl.hidden = true;
  }, 1400);
}

function formatUptime(totalSeconds) {
  const days = Math.floor(totalSeconds / 86400);
  const hours = Math.floor((totalSeconds % 86400) / 3600);
  const minutes = Math.floor((totalSeconds % 3600) / 60);

  if (days > 0) return `${days}d ${hours}h`;
  if (hours > 0) return `${hours}h ${minutes}m`;
  return minutes > 0 ? `${minutes}m` : `${totalSeconds}s`;
}

/**
 * Owns the xterm.js instance, the terminal WebSocket connection, and the mobile shortcut bar.
 */
class TerminalConsole {
  constructor() {
    const isNarrowScreen = matchMedia("(max-width: 640px)").matches;
    const termBackground =
      getComputedStyle(document.documentElement).getPropertyValue("--term").trim() || "#141416";
    this.term = new window.Terminal({
      cursorBlink: true,
      fontSize: isNarrowScreen ? 12 : 14,
      fontFamily: getComputedStyle(document.documentElement).getPropertyValue("--mono"),
      scrollback: 5000,
      theme: {
        background: termBackground,
        selectionBackground: "rgba(255,255,255,.22)",
      },
    });

    this.fitAddon = new window.FitAddon.FitAddon();
    this.term.loadAddon(this.fitAddon);
    this.term.open(byId("term"));
    this.fitAddon.fit();
    this.term.focus();

    this.ctrlSticky = false;
    this.socket = null;
    this.status = new StatusController(this);

    this.bindTerminalEvents();
    this.bindTouchBar();
    addEventListener("resize", () => this.fitAddon.fit());
    matchMedia("(prefers-color-scheme: dark)").addEventListener("change", () => {
      const nextBackground =
        getComputedStyle(document.documentElement).getPropertyValue("--term").trim() || "#141416";
      this.term.options.theme = { ...this.term.options.theme, background: nextBackground };
    });
  }

  connect() {
    // Home mode serves the terminal WebSocket on port 81; Anywhere mode proxies it over /ws.
    const socketUrl =
      location.protocol === "https:"
        ? `wss://${location.host}/ws`
        : `ws://${location.hostname}:81/`;

    this.socket = new WebSocket(socketUrl);
    this.socket.binaryType = "arraybuffer";

    this.socket.onopen = () => {
      this.term.reset();
      this.sendTerminalSize();
      this.status.markOnline();
    };

    this.socket.onmessage = (event) => {
      if (typeof event.data === "string") {
        try {
          this.status.handleStatusMessage(JSON.parse(event.data));
        } catch {
          // Ignore malformed control messages.
        }
      } else {
        this.term.write(new Uint8Array(event.data));
      }
    };

    this.socket.onclose = async () => {
      this.status.markOffline();
      const authState = await BoardApi.fetchAuthState().catch(() => null);
      if (authState && !authState.session) {
        location.replace("/");
        return;
      }
      setTimeout(() => this.connect(), 2000);
    };
  }

  sendInput(text) {
    if (this.socket?.readyState === WebSocket.OPEN) {
      this.socket.send(textEncoder.encode(text));
    }
  }

  sendControl(command) {
    if (this.socket?.readyState === WebSocket.OPEN) {
      this.socket.send(command);
    }
  }

  sendTerminalSize() {
    this.sendInput(`\x1b_termlet;resize;${this.term.rows};${this.term.cols}\x1b\\`);
  }

  clear() {
    this.term.clear();
    this.term.focus();
  }

  bindTerminalEvents() {
    this.term.onResize(() => this.sendTerminalSize());
    this.term.onData((data) => this.sendInput(this.applyStickyCtrl(data)));
    // Allow Ctrl+Shift+V to reach the browser's native paste handler.
    this.term.attachCustomKeyEventHandler((event) => !(event.ctrlKey && event.shiftKey && event.code === "KeyV"));

    byId("term").addEventListener("mouseup", () => {
      if (!this.term.hasSelection()) {
        return;
      }
      if (copyText(this.term.getSelection())) {
        showToast("Copied");
      }
      this.term.focus();
    });
  }

  applyStickyCtrl(data) {
    if (!this.ctrlSticky || data.length !== 1 || !/[a-z@\[\\\]^_]/i.test(data)) {
      return data;
    }
    this.setStickyCtrl(false);
    return String.fromCharCode(data.toUpperCase().charCodeAt(0) & 0x1f);
  }

  setStickyCtrl(enabled) {
    this.ctrlSticky = enabled;
    document.querySelector('[data-key="ctrl"]').classList.toggle("on", enabled);
  }

  bindTouchBar() {
    // pointerdown + preventDefault keeps focus (and the mobile keyboard) on the terminal.
    byId("keys").addEventListener("pointerdown", (event) => {
      const button = event.target.closest("button");
      if (!button) {
        return;
      }
      event.preventDefault();
      if (button.dataset.key === "ctrl") {
        this.setStickyCtrl(!this.ctrlSticky);
      } else {
        this.sendInput(TOUCH_KEY_SEQUENCES[button.dataset.key]);
      }
      this.term.focus();
    });
  }
}

/**
 * Manages the top-right status chips (Network, Target, Account), latency pings, and popover menus.
 */
class StatusController {
  constructor(terminalConsole) {
    this.console = terminalConsole;
    this.isOnline = false;
    this.info = null;
    this.rttsMs = [];
    this.pendingPings = new Map();
    this.pingSequence = 0;

    this.view = null;
    this.openMenu = "net";
    this.activePage = null;
    this.pendingConfirm = null;
    this.isSigningOutAll = false;
    this.passkeys = null;

    this.offlineCard = new TargetOfflineCard(this, showToast);

    byId("chip").onclick = () => this.toggleMenu("net");
    byId("acct").onclick = () => this.toggleMenu("account");
    byId("tgt").onclick = () => this.toggleMenu("target");

    byId("pop").addEventListener("click", (event) => this.handlePopoverClick(event));
    byId("pop").addEventListener("keydown", (event) => {
      if ((event.key === "Enter" || event.key === " ") && event.target.matches("[data-act]")) {
        event.preventDefault();
        this.handlePopoverClick(event);
      }
    });

    document.addEventListener("pointerdown", (event) => {
      if (this.view && !byId("anchor").contains(event.target)) {
        this.close();
      }
    });
    document.addEventListener("keydown", (event) => {
      if (event.key === "Escape" && this.view) {
        this.close();
      }
    });

    setInterval(() => this.sendPing(), 2000);
    this.render();
  }

  markOnline() {
    this.isOnline = true;
    this.rttsMs = [];
    this.render();
  }

  markOffline() {
    this.isOnline = false;
    this.pendingPings.clear();
    this.render();
  }

  sendPing() {
    if (!this.isOnline) {
      return;
    }
    const now = performance.now();
    for (const [sequence, sentAt] of this.pendingPings) {
      if (now - sentAt > 30000) {
        this.pendingPings.delete(sequence);
      }
    }
    this.pingSequence += 1;
    this.pendingPings.set(this.pingSequence, now);
    this.console.sendControl(`p${this.pingSequence}`);
  }

  handleStatusMessage(info) {
    const sentAt = this.pendingPings.get(info.n);
    if (sentAt !== undefined) {
      this.pendingPings.delete(info.n);
      this.rttsMs = [...this.rttsMs, Math.round(performance.now() - sentAt)].slice(-30);
    }

    const wasTargetOnline = TargetModel.isOnline(this.info);
    if (!this.info) {
      AccountClient.init(info.mode);
    }
    this.info = info;
    if (!wasTargetOnline && TargetModel.isOnline(info)) {
      this.console.sendTerminalSize();
    }
    if (info.act) {
      this.handleActionFeedback(info);
    }
    this.render();
  }

  handleActionFeedback(info) {
    const successMessages = { r: "Restarting", o: "Powering off", w: "Wake sent" };
    const message = successMessages[info.act];
    if (!message) {
      return;
    }

    if (!info.ok) {
      const errorMessage =
        info.act === "w"
          ? "Could not send the wake packet"
          : `${TargetModel.displayName(info)} isn't connected`;
      showToast(errorMessage, true);
      return;
    }

    showToast(message);
    if (this.openMenu === "target" && this.view === "details") {
      this.close();
    }
  }

  medianLatencyMs() {
    const recent = this.rttsMs.slice(-3).sort((left, right) => left - right);
    return recent.length > 0 ? recent[Math.floor(recent.length / 2)] : null;
  }

  isLatencyHigh() {
    const thresholdMs = AccountClient.isAnywhere ? 400 : 150;
    const current = this.medianLatencyMs();
    return current !== null && current > thresholdMs;
  }

  render() {
    document.body.classList.toggle("off", !this.isOnline);
    byId("chip").classList.toggle("on", Boolean(this.view) && this.openMenu === "net");
    byId("acct").classList.toggle("on", Boolean(this.view) && this.openMenu === "account");
    byId("tgt").classList.toggle("on", Boolean(this.view) && this.openMenu === "target");

    byId("acct").hidden = !this.info;
    byId("tgt").hidden = !this.info || TargetModel.of(this.info).seen < 0;
    byId("pop").classList.toggle("small", this.openMenu === "account" && this.view === "details");
    byId("chip").innerHTML = this.renderNetworkChip();

    if (this.view === "details") {
      const renderers = {
        net: () => this.renderNetworkMenu(),
        account: () => this.renderAccountMenu(),
        target: () => TargetModel.renderMenu(this),
      };
      byId("pop").innerHTML = renderers[this.openMenu]();
    }

    this.offlineCard.render();
  }

  renderNetworkChip() {
    if (!this.isOnline) {
      const text = this.info ? "Reconnecting" : "Connecting";
      return `<span class="spin"></span><span class="lbl">${text}</span>`;
    }

    const slow = this.isLatencyHigh();
    const label = slow ? `Slow · ${this.medianLatencyMs()} ms` : escapeHtml(this.info?.ssid || "termlet");
    return `<span class="dot ${slow ? "warn" : ""}"></span><span class="lbl">${label}</span>`;
  }

  renderNetworkMenu() {
    const info = this.info || {};
    const latencyMs = this.medianLatencyMs();
    const warnClass = this.isLatencyHigh() ? "warn" : "";
    const latencyHtml =
      latencyMs === null
        ? ""
        : `${this.renderLatencySparkline(warnClass)}<span class="${warnClass}">${latencyMs} ms</span>`;

    const addressRows = AccountClient.isAnywhere
      ? renderKeyValueRow(
          "Address",
          `<span class="trunc">${escapeHtml(info.host || "")}</span>`,
          info.host ? `https://${info.host}` : "",
        )
      : renderKeyValueRow("Address", escapeHtml(info.host || ""), info.host || "") +
        renderKeyValueRow("IP", escapeHtml(info.ip || ""), info.ip || "");

    return `
      <div class="pop-head">
        ${renderWifiIcon(info.rssi ?? -100)}
        <span class="grow">${escapeHtml(info.ssid || "")}</span>
        <span class="muted">${this.isOnline ? `${info.rssi} dBm` : ""}</span>
      </div>
      <div class="group kv">
        ${renderKeyValueRow("Latency", latencyHtml)}
        ${addressRows}
        ${renderKeyValueRow("Uptime", info.up == null ? "" : formatUptime(info.up))}
      </div>
      <div class="group menu">
        ${renderMenuRow("change", ICONS.swap, "Change network", ICONS.chevron)}
        ${renderMenuRow("clear", ICONS.trash, "Clear screen")}
      </div>`;
  }

  renderAccountMenu() {
    const passkeyCountBadge = this.passkeys
      ? `<span class="end">${this.passkeys.length}<span class="lane">${ICONS.chevron}</span></span>`
      : `<span class="lane">${ICONS.chevron}</span>`;

    const credentialRow = AccountClient.isAnywhere
      ? `<div class="item"><div class="row" data-act="passkeys" tabindex="0" role="button">${ICONS.fingerprint}<span class="name">Passkeys</span>${passkeyCountBadge}</div></div>`
      : renderMenuRow("password", ICONS.lock, "Change password", ICONS.chevron);

    const signOutAllRow =
      this.pendingConfirm !== "everywhere"
        ? renderMenuRow("everywhere", ICONS.signOut, "Sign out everywhere")
        : `<div class="item">
             <div class="row danger" data-act="everywhere" tabindex="0" role="button">
               ${this.isSigningOutAll ? '<span class="spin"></span>' : ICONS.signOut}
               <span class="name">${this.isSigningOutAll ? "Signing out" : "Tap again to sign out every browser"}</span>
             </div>
           </div>`;

    return `
      <div class="menu">${credentialRow}</div>
      <div class="group menu">
        ${renderMenuRow("logout", ICONS.signOut, "Sign out")}
        ${signOutAllRow}
      </div>`;
  }

  renderLatencySparkline(warnClass) {
    if (this.rttsMs.length < 2) {
      return "";
    }

    const width = 48;
    const height = 12;
    const scaleMax = Math.max(...this.rttsMs, 60);
    const points = this.rttsMs.map((value, index) => {
      const x = ((index * width) / (this.rttsMs.length - 1)).toFixed(1);
      const y = (height - (Math.min(value, scaleMax) / scaleMax) * height).toFixed(1);
      return `${x},${y}`;
    });

    return `<svg class="spark ${warnClass}" viewBox="0 0 ${width} ${height}"><polyline points="${points.join(" ")}"/></svg>`;
  }

  toggleMenu(menuName) {
    if (this.view && this.openMenu === menuName) {
      this.close();
      return;
    }
    if (this.activePage?.isBlocked()) {
      return;
    }

    this.openMenu = menuName;
    this.showDetails();

    if (menuName === "account" && AccountClient.isAnywhere) {
      AccountClient.listPasskeys().then((list) => {
        this.passkeys = list;
        this.render();
      });
    }
  }

  showDetails() {
    this.view = "details";
    this.activePage = null;
    this.pendingConfirm = null;
    byId("pop").hidden = false;
    this.render();
  }

  close() {
    if (this.isSigningOutAll) {
      return;
    }
    this.view = null;
    this.activePage = null;
    byId("pop").hidden = true;
    this.render();
    this.console.term.focus();
  }

  handlePopoverClick(event) {
    const copyButton = event.target.closest("[data-copy]");
    if (copyButton) {
      if (copyText(copyButton.dataset.copy)) {
        showToast("Copied");
      }
      return;
    }

    const action = event.target.closest("[data-act]")?.dataset.act;
    if (this.view !== "details" || !action) {
      return;
    }

    if (action === "clear") {
      this.close();
      this.console.clear();
      return;
    }
    if (action === "logout") {
      AccountClient.post("logout").finally(() => location.replace("/"));
      return;
    }
    if (action === "everywhere") {
      this.signOutEverywhere();
      return;
    }
    if (action === "restart" || action === "off") {
      this.confirmTwice(action, () => this.console.sendControl(action === "restart" ? "r" : "o"));
      return;
    }
    if (action === "wake") {
      this.console.sendControl("w");
      return;
    }

    const ViewClass = SUB_VIEWS[action];
    if (ViewClass) {
      new ViewClass(this).open();
    }
  }

  confirmTwice(action, execute) {
    if (this.pendingConfirm !== action) {
      this.pendingConfirm = action;
      this.render();
      return;
    }
    this.pendingConfirm = null;
    execute();
  }

  signOutEverywhere() {
    if (this.isSigningOutAll) {
      return;
    }
    this.confirmTwice("everywhere", () => {
      this.isSigningOutAll = true;
      this.pendingConfirm = "everywhere";
      this.render();
      AccountClient.post("logout-all").finally(() => location.replace("/"));
    });
  }
}

addEventListener("DOMContentLoaded", () => {
  new TerminalConsole().connect();
});
