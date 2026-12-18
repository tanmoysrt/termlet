/**
 * Shared DOM helpers, SVG icons, and reusable form/list components for setup, login, and console.
 */

const buildIcon = (paths) =>
  `<svg class="ico" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round">${paths}</svg>`;

export const ICONS = Object.freeze({
  lock: buildIcon('<rect x="3.5" y="7" width="9" height="6.5" rx="1.5"/><path d="M5.5 7V5a2.5 2.5 0 0 1 5 0v2"/>'),
  check: buildIcon('<path d="M3.5 8.5l3 3 6-6.5"/>'),
  back: buildIcon('<path d="M10 3.5L5.5 8l4.5 4.5"/>'),
  chevron: buildIcon('<path d="M6 3.5L10.5 8 6 12.5"/>'),
  eye: buildIcon('<path d="M1.5 8s2.4-4.5 6.5-4.5S14.5 8 14.5 8 12.1 12.5 8 12.5 1.5 8 1.5 8z"/><circle cx="8" cy="8" r="2"/>'),
  refresh: buildIcon('<path d="M13.5 8a5.5 5.5 0 1 1-1.6-3.9"/><path d="M13.5 2.5V6H10"/>'),
  plus: buildIcon('<path d="M8 3.5v9M3.5 8h9"/>'),
  trash: buildIcon('<path d="M3 4.5h10M6.5 4.5V3h3v1.5M4.5 4.5l.6 8.1a1 1 0 0 0 1 .9h3.8a1 1 0 0 0 1-.9l.6-8.1"/>'),
  copy: buildIcon('<rect x="5.5" y="5.5" width="8" height="8" rx="1.5"/><path d="M10.5 5.5v-2a1 1 0 0 0-1-1h-6a1 1 0 0 0-1 1v6a1 1 0 0 0 1 1h2"/>'),
  signOut: buildIcon('<path d="M9.5 3H4.5a1 1 0 0 0-1 1v8a1 1 0 0 0 1 1h5M7 8h6.5M11 5.5L13.5 8 11 10.5"/>'),
  swap: buildIcon('<path d="M3 5.5h9.5M10 3l2.5 2.5L10 8M13 10.5H3.5M6 8l-2.5 2.5L6 13"/>'),
  home: buildIcon('<path d="M2.5 7.5L8 3l5.5 4.5"/><path d="M4 6.5v6.5h8V6.5"/><path d="M6.8 13v-3h2.4v3"/>'),
  globe: buildIcon('<circle cx="8" cy="8" r="5.8"/><path d="M2.2 8h11.6M8 2.2c1.7 1.6 2.5 3.6 2.5 5.8S9.7 12.2 8 13.8C6.3 12.2 5.5 10.2 5.5 8S6.3 3.8 8 2.2z"/>'),
  fingerprint: buildIcon('<path d="M4.2 11.5c.6-1 .8-2.1.8-3.5a3 3 0 0 1 6 0c0 1.2-.1 2.4-.4 3.5"/><path d="M8 8c0 2-.4 3.8-1.3 5.3M3 6.2A5.5 5.5 0 0 1 13.3 6.6M13.4 9.5c-.1 1.3-.4 2.5-.8 3.5"/>'),
  external: buildIcon('<path d="M9.5 2.5h4v4M13.5 2.5L7.5 8.5M11.5 9.5v3a1 1 0 0 1-1 1h-6a1 1 0 0 1-1-1v-6a1 1 0 0 1 1-1h3"/>'),
  close: buildIcon('<path d="M4.5 4.5l7 7M11.5 4.5l-7 7"/>'),
  phone: buildIcon('<rect x="4.5" y="1.8" width="7" height="12.4" rx="1.5"/><path d="M7.3 12h1.4"/>'),
  key: buildIcon('<circle cx="5.5" cy="10.5" r="3"/><path d="M7.6 8.4L13 3M11 5l1.5 1.5M9.5 6.5L11 8"/>'),
  power: buildIcon('<path d="M8 2.5v5"/><path d="M4.6 4.6a5 5 0 1 0 6.8 0"/>'),
  restart: buildIcon('<path d="M2.5 8a5.5 5.5 0 1 0 1.6-3.9"/><path d="M2.5 2.5V6H6"/>'),
  wake: buildIcon('<circle cx="8" cy="8" r="2.6"/><path d="M8 1.8v1.4M8 12.8v1.4M1.8 8h1.4M12.8 8h1.4M3.6 3.6l1 1M11.4 11.4l1 1M3.6 12.4l1-1M11.4 4.6l1-1"/>'),
  terminal: buildIcon('<rect x="2" y="3" width="12" height="10" rx="1.5"/><path d="M4.8 6.5L6.8 8l-2 1.5M8.3 10h3"/>'),
  wired: buildIcon('<path d="M5 2.5v3M11 2.5v3M3.5 5.5h9v4a2 2 0 0 1-2 2h-5a2 2 0 0 1-2-2zM8 11.5v2"/>'),
  device: buildIcon('<rect x="2.5" y="4" width="11" height="8" rx="1.5"/><path d="M5 9.5h.01"/>'),
  laptop: buildIcon('<rect x="3" y="3.5" width="10" height="7" rx="1"/><path d="M1.5 12.5h13"/>'),
});

export const LOGO_SVG =
  '<svg class="logo" viewBox="0 0 512 512" role="img" aria-label="termlet">' +
  '<rect class="tile" width="512" height="512" rx="104"/>' +
  '<path class="mark" d="M148 164 L244 256 L148 348"/>' +
  '<path class="go" d="M288 348 H372"/>' +
  "</svg>";

export function escapeHtml(value) {
  return String(value).replace(/[&<>"']/g, (char) => `&#${char.charCodeAt(0)};`);
}

export function renderWifiIcon(rssi) {
  const bars = rssi >= -55 ? 3 : rssi >= -67 ? 2 : rssi >= -78 ? 1 : 0;
  const arcPaths = [
    "M5.7 10.3a3.2 3.2 0 0 1 4.6 0",
    "M3.7 8.3a6 6 0 0 1 8.6 0",
    "M1.7 6.3a8.8 8.8 0 0 1 12.6 0",
  ];
  const paths = arcPaths
    .map((path, index) => `<path d="${path}" stroke="${index < bars ? "currentColor" : "var(--dim)"}"/>`)
    .join("");
  return `<svg class="ico wifi" viewBox="0 0 16 16" fill="none" stroke-width="1.4" stroke-linecap="round">${paths}<circle cx="8" cy="12.6" r="1" fill="currentColor"/></svg>`;
}

export function renderKeyValueRow(label, valueHtml, copyValue = "") {
  const copyButton = copyValue
    ? `<button class="btn icon ghost" data-copy="${escapeHtml(copyValue)}" aria-label="Copy ${label}">${ICONS.copy}</button>`
    : "";
  return `<div class="item"><div class="row"><span class="k">${label}</span><span class="v">${valueHtml}</span><span class="act">${copyButton}</span></div></div>`;
}

export function renderMenuRow(action, iconHtml, label, trailingHtml = "") {
  return `<div class="item"><div class="row" data-act="${action}" tabindex="0" role="button">${iconHtml}<span class="name">${label}</span><span class="lane">${trailingHtml}</span></div></div>`;
}

export function bindCopyButtons(container) {
  container.addEventListener("click", (event) => {
    const button = event.target.closest("[data-copy]");
    if (!button || !copyText(button.dataset.copy)) {
      return;
    }
    button.innerHTML = ICONS.check;
    setTimeout(() => {
      button.innerHTML = ICONS.copy;
    }, 1200);
  });
}

export function loadScriptOnce(src) {
  if (document.querySelector(`script[src="${src}"]`)) {
    return Promise.resolve();
  }
  return new Promise((resolve, reject) => {
    const script = document.createElement("script");
    script.src = src;
    script.onload = resolve;
    script.onerror = reject;
    document.head.append(script);
  });
}

// Plain HTTP origins lack navigator.clipboard, so fall back to execCommand("copy").
export function copyText(text) {
  const textarea = document.createElement("textarea");
  textarea.value = text;
  textarea.style.cssText = "position:fixed;opacity:0;top:0;left:0";
  document.body.append(textarea);
  textarea.select();
  const copied = document.execCommand("copy");
  textarea.remove();
  return copied;
}

export class PasswordForm {
  constructor(container, { label, busyLabel, onSubmit }) {
    this.label = label;
    this.busyLabel = busyLabel;

    container.innerHTML = `
      <label class="input">
        <input type="password" placeholder="Password" aria-label="Password" maxlength="64" autocomplete="current-password">
        <button class="btn icon ghost" type="button" aria-label="Show password">${ICONS.eye}</button>
      </label>
      <p class="errtxt" hidden></p>
      <button class="btn primary" type="button">${label}</button>`;

    this.input = container.querySelector("input");
    this.button = container.querySelector(".btn.primary");
    this.field = container.querySelector(".input");
    this.errorElement = container.querySelector(".errtxt");

    container.querySelector(".btn.icon").onclick = () => this.toggleVisibility();
    this.button.onclick = () => onSubmit(this.input.value);
    this.input.addEventListener("keydown", (event) => {
      if (event.key === "Enter" && !this.button.disabled) {
        onSubmit(this.input.value);
      }
    });
    this.input.focus();
  }

  setBusy(busy) {
    this.input.disabled = busy;
    this.button.disabled = busy;
    this.button.innerHTML = busy ? `<span class="spin"></span>${this.busyLabel}` : this.label;
    if (busy) {
      this.setError("");
    }
  }

  setError(message) {
    this.field.classList.toggle("err", Boolean(message));
    this.errorElement.textContent = message;
    this.errorElement.hidden = !message;
    if (message && !this.input.disabled) {
      this.input.focus();
    }
  }

  lockFor(seconds) {
    let remaining = seconds;
    this.input.value = "";
    this.input.disabled = true;
    this.button.disabled = true;
    this.button.innerHTML = this.label;

    const tick = () => {
      if (remaining <= 0) {
        this.input.disabled = false;
        this.button.disabled = false;
        this.setError("");
        return;
      }
      this.errorElement.textContent = `Too many tries. Try again in ${remaining} s`;
      this.errorElement.hidden = false;
      remaining -= 1;
      setTimeout(tick, 1000);
    };
    tick();
  }

  toggleVisibility() {
    this.input.type = this.input.type === "password" ? "text" : "password";
    this.input.focus();
  }
}

const OTHER_NETWORK = Symbol("other-network");

/**
 * Interactive Wi-Fi picker. Selecting a network expands an inline password row;
 * busy and error states patch the expanded row in place so typed text is preserved.
 */
export class WifiNetworkList {
  constructor(container, { current = "", onJoin }) {
    this.container = container;
    this.currentSsid = current;
    this.onJoin = onJoin;
    this.networks = [];
    this.selected = null;
    this.busy = false;

    container.addEventListener("click", (event) => this.handleClick(event));
    container.addEventListener("keydown", (event) => this.handleKeyDown(event));
  }

  showScanning() {
    if (this.networks.length > 0) {
      return;
    }
    this.container.innerHTML = [58, 44, 66, 50]
      .map(
        (width) =>
          `<div class="item"><div class="row"><span class="skel" style="width:16px"></span><span class="skel" style="width:${width}%"></span></div></div>`,
      )
      .join("");
  }

  setNetworks(networks) {
    if (this.busy) {
      return;
    }
    this.networks = networks;
    this.render(true);
  }

  setBusy(busy) {
    this.busy = busy;
    this.container
      .querySelectorAll(".item:not(.open)")
      .forEach((item) => item.classList.toggle("dimmed", busy));

    const openItem = this.container.querySelector(".item.open");
    if (!openItem) {
      return;
    }

    openItem.querySelectorAll("input").forEach((input) => {
      input.disabled = busy;
    });
    const connectButton = openItem.querySelector(".connect");
    connectButton.disabled = busy;
    connectButton.innerHTML = busy ? '<span class="spin"></span>Connecting' : "Connect";
    if (busy) {
      this.setError("");
    }
  }

  setError(message) {
    const openItem = this.container.querySelector(".item.open");
    if (!openItem) {
      return;
    }

    openItem.querySelector(".input")?.classList.toggle("err", Boolean(message));
    const errorEl = openItem.querySelector(".errtxt");
    errorEl.textContent = message;
    errorEl.hidden = !message;
    if (message) {
      openItem.querySelector(".pass, .ssid")?.focus();
    }
  }

  render(preserveTyped = true) {
    const savedValues = preserveTyped
      ? [...this.container.querySelectorAll(".item.open input")].map((input) => [
          input.className,
          input.value,
        ])
      : [];

    const networkRows = this.networks.map((network) => this.renderNetworkRow(network)).join("");
    const otherRow =
      this.selected === OTHER_NETWORK
        ? `<div class="item picked open" data-other="1">
             <div class="row">${ICONS.plus}<span class="name"><input class="ssid" placeholder="Network name" aria-label="Network name" maxlength="32" autocomplete="off"></span><span class="lane"></span></div>
             ${this.renderPasswordRow(true)}
           </div>`
        : `<div class="item" data-other="1">
             <div class="row muted" tabindex="0" role="button">${ICONS.plus}<span class="name">Other network</span><span class="lane"></span></div>
           </div>`;

    this.container.innerHTML = networkRows + otherRow;

    for (const [className, value] of savedValues) {
      const input = this.container.querySelector(`.item.open input.${className}`);
      if (input) {
        input.value = value;
      }
    }
  }

  renderNetworkRow(network) {
    const isCurrent = network.ssid === this.currentSsid;
    const isOpen = network.ssid === this.selected;
    const itemClass = isCurrent ? "current" : isOpen ? "picked open" : "";
    const statusBadge = isCurrent ? `<span class="end">${ICONS.check}Connected</span>` : "";
    const interactiveAttrs = isCurrent ? "" : ' tabindex="0" role="button"';

    return `
      <div class="item ${itemClass}" data-ssid="${escapeHtml(network.ssid)}">
        <div class="row"${interactiveAttrs}>
          ${renderWifiIcon(network.rssi)}
          <span class="name">${escapeHtml(network.ssid)}</span>
          ${statusBadge}
          <span class="lane">${network.lock ? ICONS.lock : ""}</span>
        </div>
        ${isOpen ? this.renderPasswordRow(network.lock) : ""}
      </div>`;
  }

  renderPasswordRow(isEncrypted) {
    const passwordInput = isEncrypted
      ? `<label class="input">
           <input class="pass" type="password" aria-label="Password" maxlength="63" autocomplete="off">
           <button class="btn icon ghost eye" type="button" aria-label="Show password">${ICONS.eye}</button>
         </label>`
      : "";
    const buttonStyle = isEncrypted ? "" : ' style="flex:1"';

    return `
      <div class="pw">
        <div class="pw-line">
          ${passwordInput}
          <button class="btn primary connect" type="button"${buttonStyle}>Connect</button>
        </div>
        <p class="errtxt" hidden></p>
      </div>`;
  }

  select(ssid) {
    if (this.busy || ssid === this.currentSsid) {
      return;
    }
    this.selected = this.selected === ssid ? null : ssid;
    this.render(false);
    this.container.querySelector(".item.open .ssid, .item.open .pass")?.focus();
  }

  submit() {
    const openItem = this.container.querySelector(".item.open");
    const ssid =
      this.selected === OTHER_NETWORK ? openItem.querySelector(".ssid").value.trim() : this.selected;
    const password = openItem.querySelector(".pass")?.value || "";

    if (!ssid) {
      this.setError("Enter the network name");
      return;
    }
    if (password && password.length < 8) {
      this.setError("Password is at least 8 characters");
      return;
    }

    this.onJoin(ssid, password);
  }

  handleClick(event) {
    if (event.target.closest(".eye")) {
      this.togglePasswordVisibility(event.target.closest(".input"));
      return;
    }
    if (event.target.closest(".connect")) {
      this.submit();
      return;
    }
    const row = event.target.closest(".row");
    if (row && !event.target.closest("input")) {
      this.select(this.ssidForRow(row));
    }
  }

  handleKeyDown(event) {
    if (event.key !== "Enter") {
      return;
    }
    if (event.target.matches("input")) {
      this.submit();
      return;
    }
    if (event.target.matches(".row")) {
      this.select(this.ssidForRow(event.target));
    }
  }

  ssidForRow(row) {
    const item = row.parentNode;
    return item.dataset.other ? OTHER_NETWORK : item.dataset.ssid;
  }

  togglePasswordVisibility(field) {
    const input = field.querySelector("input");
    input.type = input.type === "password" ? "text" : "password";
    input.focus();
  }
}
