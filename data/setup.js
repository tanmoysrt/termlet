import { BoardApi } from "./api.js";
import {
  ICONS,
  LOGO_SVG,
  WifiNetworkList,
  bindCopyButtons,
  escapeHtml,
  loadScriptOnce,
  renderKeyValueRow,
} from "./ui.js";

const root = document.getElementById("root");
const byId = (id) => document.getElementById(id);

const POLL_INTERVAL_MS = {
  deploy: 1500,
  passkey: 2000,
};

const DEPLOY_STEP_LABELS = [
  "Check the token",
  "Upload the relay",
  "Turn on the address",
  "Connect termlet",
];

const CLOUDFLARE_TOKENS_URL = "https://dash.cloudflare.com/profile/api-tokens";
const NEW_TOKEN_URL = `${CLOUDFLARE_TOKENS_URL}?permissionGroupKeys=${encodeURIComponent(
  JSON.stringify([{ key: "workers_scripts", type: "edit" }]),
)}&accountId=*&zoneId=all&name=termlet`;

/**
 * Extracts a Cloudflare API token from either a raw paste or Cloudflare's test curl snippet.
 * Rejects 32-37 character hex strings (Token IDs and Global API Keys) up front.
 */
function extractCloudflareToken(rawInput) {
  const bearerMatch = rawInput.match(/Bearer\s+([\w-]+)/);
  const token = bearerMatch ? bearerMatch[1] : rawInput.trim();

  if (/^[0-9a-f]{32,37}$/i.test(token)) {
    return { error: "That is an ID or key. Paste the token shown after Create Token" };
  }
  if (!/^[\w-]{20,200}$/.test(token)) {
    return { error: "Paste only the token" };
  }
  return { token };
}

function renderPageHeader(title, subtitle = "") {
  const subHtml = subtitle ? `<p class="muted">${subtitle}</p>` : "";
  return `<div class="page-head">${LOGO_SVG}<h1>${title}</h1>${subHtml}</div>`;
}

function renderBackHeader(title, subtitle = "") {
  const subHtml = subtitle ? `<p class="muted">${subtitle}</p>` : "";
  return `
    <div class="head">
      <button class="btn icon ghost" data-back aria-label="Back">${ICONS.back}</button>
      <div class="grow"><h1>${title}</h1>${subHtml}</div>
    </div>`;
}

function formatRelativeModified(isoTimestamp) {
  const elapsedSeconds = (Date.now() - Date.parse(isoTimestamp)) / 1000;
  if (!(elapsedSeconds >= 0)) {
    return "";
  }
  if (elapsedSeconds < 3600) {
    return `Updated ${Math.max(1, Math.round(elapsedSeconds / 60))} min ago`;
  }
  if (elapsedSeconds < 86400) {
    return `Updated ${Math.round(elapsedSeconds / 3600)} h ago`;
  }
  const days = Math.round(elapsedSeconds / 86400);
  return `Updated ${days} day${days > 1 ? "s" : ""} ago`;
}

/**
 * Guided setup wizard. The board owns the state machine via GET /api/setup; each view renders
 * its step and posts the user's choice. Waiting steps (deploy, passkey) poll automatically.
 */
class SetupWizard {
  constructor() {
    this.state = null;
    this.pollTimer = null;
    this.networkList = null;
    this.typedWorkerName = undefined;

    bindCopyButtons(root);
    root.addEventListener("click", (event) => {
      if (event.target.closest("[data-back]")) {
        this.submitStep("mode", { mode: "" });
      }
    });
  }

  async refresh() {
    clearTimeout(this.pollTimer);
    const nextState = await BoardApi.fetchSetupState().catch(() => null);
    if (!nextState) {
      this.pollTimer = setTimeout(() => this.refresh(), 2000);
      return;
    }

    this.renderState(nextState);
    const pollDelay = POLL_INTERVAL_MS[nextState.step];
    if (pollDelay) {
      this.pollTimer = setTimeout(() => this.refresh(), pollDelay);
    }
  }

  renderState(nextState) {
    const sameStep = nextState.step === this.state?.step;
    const previousState = this.state;
    this.state = nextState;

    if (sameStep && !POLL_INTERVAL_MS[nextState.step]) {
      return;
    }
    if (sameStep && nextState.step === "passkey" && nextState.code === previousState.code) {
      return;
    }

    const renderer = this[nextState.step];
    if (renderer) {
      renderer.call(this, nextState);
    }
  }

  async submitStep(stepPath, fields, button = null) {
    const originalLabel = button?.innerHTML;
    if (button) {
      button.disabled = true;
      button.innerHTML = '<span class="spin"></span>Saving';
    }

    const result = await BoardApi.postSetupStep(stepPath, fields).catch(() => ({
      error: "Could not reach termlet",
    }));

    if (button) {
      button.disabled = false;
      button.innerHTML = originalLabel;
    }
    if (result.status === 200) {
      await this.refresh();
    }
    return result;
  }

  showError(message, highlightField = null) {
    const errorEl = root.querySelector(".errtxt");
    errorEl.textContent = message;
    errorEl.hidden = !message;
    root.querySelectorAll(".input").forEach((field) => {
      field.classList.toggle("err", Boolean(message) && (!highlightField || field === highlightField));
    });
  }

  busy() {
    root.innerHTML = renderPageHeader(
      "Setup is open on another device",
      "It frees up after 5 idle minutes, or when termlet restarts",
    );
  }

  wifi() {
    root.innerHTML = `
      <div class="head">
        <div class="grow"><h1>Connect to Wi-Fi</h1><p class="muted">2.4 GHz networks only</p></div>
        <button class="btn icon ghost" id="scan" aria-label="Scan">${ICONS.refresh}</button>
      </div>
      <div class="panel" id="list"></div>`;

    this.networkList = new WifiNetworkList(byId("list"), {
      onJoin: (ssid, password) => this.joinWifi(ssid, password),
    });
    byId("scan").onclick = () => this.scanWifi(true);
    this.scanWifi(false);
  }

  async scanWifi(fresh) {
    const scanButton = byId("scan");
    if (!scanButton || scanButton.classList.contains("busy")) {
      return;
    }

    scanButton.classList.add("busy");
    this.networkList.showScanning();
    await BoardApi.scanAllWifi(fresh, (result) =>
      this.networkList.setNetworks(result.networks),
    ).catch(() => {});
    scanButton.classList.remove("busy");
  }

  async joinWifi(ssid, password) {
    this.networkList.setBusy(true);
    const startResult = await BoardApi.joinWifi(ssid, password).catch(() => ({
      error: "Could not reach termlet",
    }));

    const outcome = startResult.error
      ? { state: "failed", reason: startResult.error }
      : await BoardApi.waitForWifiJoin(ssid);

    if (outcome.state === "joined") {
      this.refresh();
      return;
    }

    this.networkList.setBusy(false);
    this.networkList.setError(outcome.reason);
  }

  mode() {
    const renderChoice = (id, icon, title, subtitle) => `
      <div class="item" data-mode="${id}">
        <div class="row" tabindex="0" role="radio">
          <span class="tile-ico">${icon}</span>
          <span class="txt"><b>${title}</b><span>${subtitle}</span></span>
          <span class="radio"></span>
        </div>
      </div>`;

    root.innerHTML = `
      ${renderPageHeader("How will you reach termlet?")}
      <div class="stack">
        <div class="panel choice">
          ${renderChoice("home", ICONS.home, "Home network only", "Sign in with a password at termlet.local")}
          ${renderChoice("anywhere", ICONS.globe, "From anywhere", "With a passkey, through Cloudflare")}
        </div>
        <p class="errtxt" hidden></p>
        <button class="btn primary" id="go">Continue</button>
      </div>`;

    let selectedMode = "anywhere";
    const updateSelection = () => {
      root
        .querySelectorAll("[data-mode]")
        .forEach((item) => item.classList.toggle("picked", item.dataset.mode === selectedMode));
    };

    root.querySelectorAll("[data-mode]").forEach((item) => {
      item.onclick = () => {
        selectedMode = item.dataset.mode;
        updateSelection();
      };
    });
    updateSelection();

    byId("go").onclick = (event) =>
      this.submitStep("mode", { mode: selectedMode }, event.currentTarget);
  }

  password() {
    const renderField = (id, placeholder) => `
      <label class="input">
        <input id="${id}" type="password" placeholder="${placeholder}" aria-label="${placeholder}" maxlength="64" autocomplete="new-password">
        <button class="btn icon ghost eye" type="button" aria-label="Show password">${ICONS.eye}</button>
      </label>`;

    root.innerHTML = `
      ${renderBackHeader("Create a password")}
      <div class="stack">
        ${renderField("new-pass", "New password")}
        ${renderField("confirm-pass", "Confirm password")}
        <p class="errtxt" hidden></p>
        <button class="btn primary" id="go">Continue</button>
      </div>`;

    root.querySelectorAll(".eye").forEach((eyeButton) => {
      eyeButton.onclick = () => {
        const input = eyeButton.previousElementSibling;
        input.type = input.type === "password" ? "text" : "password";
        input.focus();
      };
    });

    const [passwordInput, confirmInput] = root.querySelectorAll("input");
    const submitPassword = async () => {
      if (passwordInput.value.length < 8) {
        this.showError("Use at least 8 characters", passwordInput.parentNode);
        return;
      }
      if (passwordInput.value !== confirmInput.value) {
        this.showError("Passwords don't match", confirmInput.parentNode);
        return;
      }

      this.showError("");
      const result = await this.submitStep("password", { pass: passwordInput.value }, byId("go"));
      if (result.status !== 200) {
        this.showError(result.error || "Could not save the password", passwordInput.parentNode);
      }
    };

    passwordInput.addEventListener("keydown", (event) => {
      if (event.key === "Enter") confirmInput.focus();
    });
    confirmInput.addEventListener("keydown", (event) => {
      if (event.key === "Enter") submitPassword();
    });
    byId("go").onclick = submitPassword;
    passwordInput.focus();
  }

  cloudflare() {
    root.innerHTML = `
      ${renderBackHeader("Connect Cloudflare")}
      <div class="panel steps">
        <div class="item"><div class="row"><span class="num">1</span><span class="name">Open Cloudflare</span><a class="btn" href="${NEW_TOKEN_URL}" target="_blank" rel="noopener">Open${ICONS.external}</a></div></div>
        <div class="item"><div class="row"><span class="num">2</span><span class="name">Click Continue, then Create Token</span></div></div>
        <div class="item"><div class="row"><span class="num">3</span><span class="name">Paste the token below</span></div></div>
      </div>
      <div class="stack">
        <label class="input">
          <input id="token" type="password" placeholder="API token" aria-label="API token" autocomplete="off" spellcheck="false">
          <button class="btn icon ghost eye" type="button" aria-label="Show token">${ICONS.eye}</button>
        </label>
        <p class="errtxt" hidden></p>
        <button class="btn primary" id="go">Continue</button>
        <p class="hint">${ICONS.lock}Used once. Delete it after setup.</p>
      </div>`;

    const tokenInput = byId("token");
    root.querySelector(".eye").onclick = () => {
      tokenInput.type = tokenInput.type === "password" ? "text" : "password";
      tokenInput.focus();
    };

    const submitToken = async () => {
      const { token, error } = extractCloudflareToken(tokenInput.value);
      if (error) {
        this.showError(error);
        return;
      }

      const result = await this.submitStep("cloudflare", { token }, byId("go"));
      if (result.status !== 200) {
        this.showError(result.error || "Could not start");
      }
    };

    tokenInput.addEventListener("keydown", (event) => {
      if (event.key === "Enter") submitToken();
    });
    byId("go").onclick = submitToken;
    tokenInput.focus();
  }

  account(state) {
    const accountRows = state.accounts
      .map(
        (account) => `
          <div class="item" data-id="${escapeHtml(account.id)}">
            <div class="row" tabindex="0" role="radio">
              <span class="txt"><b>${escapeHtml(account.name)}</b></span>
              <span class="radio"></span>
            </div>
          </div>`,
      )
      .join("");

    root.innerHTML = `
      ${renderBackHeader("Pick an account")}
      <div class="stack">
        <div class="panel choice">${accountRows}</div>
        <button class="btn primary" id="go">Continue</button>
      </div>`;

    let selectedId = state.accounts[0]?.id || "";
    const updateSelection = () => {
      root
        .querySelectorAll("[data-id]")
        .forEach((item) => item.classList.toggle("picked", item.dataset.id === selectedId));
    };

    root.querySelectorAll("[data-id]").forEach((item) => {
      item.onclick = () => {
        selectedId = item.dataset.id;
        updateSelection();
      };
    });
    updateSelection();

    byId("go").onclick = (event) =>
      this.submitStep("cloudflare", { account: selectedId }, event.currentTarget);
  }

  subdomain() {
    root.innerHTML = `
      ${renderBackHeader("Choose an address", "This account has no workers.dev address yet")}
      <div class="stack">
        <label class="input">
          <input id="sub" placeholder="your-name" aria-label="Address" maxlength="63" autocomplete="off" spellcheck="false">
          <span class="suffix">.workers.dev</span>
        </label>
        <p class="hint" id="where"></p>
        <p class="errtxt" hidden></p>
        <button class="btn primary" id="go">Continue</button>
      </div>`;

    const input = byId("sub");
    input.oninput = () => {
      byId("where").textContent = input.value
        ? `Your Workers will be at name.${input.value.toLowerCase()}.workers.dev`
        : "";
    };

    byId("go").onclick = async (event) => {
      const result = await this.submitStep(
        "cloudflare",
        { subdomain: input.value.trim() },
        event.currentTarget,
      );
      if (result.status !== 200) {
        this.showError(result.error || "Could not save");
      }
    };
    input.focus();
  }

  worker(state) {
    const existingWorkers = state.workers;
    const initialTypedName = this.typedWorkerName ?? (existingWorkers.length > 0 ? "" : "termlet");
    let selectedWorker = state.error || existingWorkers.length === 0 ? "" : existingWorkers[0].name;

    const nameFieldHtml = `
      <label class="input${state.error ? " err" : ""}">
        <input id="name" value="${escapeHtml(initialTypedName)}" placeholder="termlet" aria-label="Worker name" maxlength="63" autocomplete="off" spellcheck="false">
        <span class="suffix">.${escapeHtml(state.sub)}.workers.dev</span>
      </label>`;

    const renderWorkerRow = (name, subtitle) => `
      <div class="item" data-name="${escapeHtml(name)}">
        <div class="row slim" tabindex="0" role="radio">
          <span class="txt">
            <b>${escapeHtml(name || "New Worker")}</b>
            ${subtitle ? `<span>${subtitle}</span>` : ""}
          </span>
          <span class="radio"></span>
        </div>
        ${name ? "" : `<div class="inrow">${nameFieldHtml}</div>`}
      </div>`;

    const selectorHtml =
      existingWorkers.length > 0
        ? `<div class="panel choice">
             ${existingWorkers.map((worker) => renderWorkerRow(worker.name, formatRelativeModified(worker.modified))).join("")}
             ${renderWorkerRow("", "")}
           </div>`
        : nameFieldHtml;

    root.innerHTML = `
      ${renderBackHeader("Pick a Worker")}
      <div class="stack">
        ${selectorHtml}
        <p class="errtxt"${state.error ? "" : " hidden"}>${escapeHtml(state.error)}</p>
        <p class="hint" id="replaces" hidden>Replacing it removes its passkeys.</p>
        <button class="btn primary" id="go">Continue</button>
      </div>`;

    const nameInput = byId("name");
    const updateSelection = () => {
      root
        .querySelectorAll("[data-name]")
        .forEach((item) => item.classList.toggle("picked", item.dataset.name === selectedWorker));
      root.querySelector(".inrow")?.toggleAttribute("hidden", Boolean(selectedWorker));
      byId("replaces").hidden = !selectedWorker;
    };

    root.querySelectorAll("[data-name] .row").forEach((row) => {
      row.onclick = () => {
        selectedWorker = row.parentNode.dataset.name;
        updateSelection();
        if (!selectedWorker) {
          nameInput.focus();
        }
      };
    });
    updateSelection();

    const submitWorker = async () => {
      const workerName = selectedWorker || nameInput.value.trim().toLowerCase();
      if (!/^[a-z0-9]([a-z0-9-]*[a-z0-9])?$/.test(workerName)) {
        this.showError("Use letters, numbers and dashes", nameInput.parentNode);
        return;
      }

      this.typedWorkerName = selectedWorker ? undefined : workerName;
      const result = await this.submitStep("cloudflare", { worker: workerName }, byId("go"));
      if (result.status !== 200) {
        this.showError(result.error || "Could not save", nameInput.parentNode);
      }
    };

    nameInput.addEventListener("keydown", (event) => {
      if (event.key === "Enter") submitWorker();
    });
    byId("go").onclick = submitWorker;
    if (!selectedWorker) {
      nameInput.focus();
    }
  }

  deploy(state) {
    const progress = state.progress;
    const stateIcons = {
      done: ICONS.check,
      busy: '<span class="spin"></span>',
      fail: ICONS.close,
      todo: "",
    };

    const rowsHtml = DEPLOY_STEP_LABELS.map((defaultLabel, index) => {
      const rowState = progress.rows[index];
      const label = index === 2 && state.relay ? `Turn on ${escapeHtml(state.relay)}` : defaultLabel;
      const errorDetail =
        rowState === "fail" && progress.error
          ? `<p class="errtxt">${escapeHtml(progress.error)}</p>`
          : "";
      return `
        <div class="item ${rowState}">
          <div class="row">
            <span class="state">${stateIcons[rowState]}</span>
            <span class="name">${label}</span>
          </div>
          ${errorDetail}
        </div>`;
    }).join("");

    const hasFailed = progress.rows.includes("fail");
    const retryControls = hasFailed
      ? '<div class="stack"><button class="btn primary" id="retry">Try again</button><button class="btn" id="other">Use a different token</button></div>'
      : "";

    root.innerHTML = `
      ${renderPageHeader("Setting up remote access")}
      <div class="panel prog">${rowsHtml}</div>
      ${retryControls}`;

    if (!hasFailed) {
      return;
    }

    byId("retry").onclick = (event) =>
      this.submitStep("cloudflare", { retry: 1 }, event.currentTarget);
    byId("other").onclick = (event) => this.submitStep("cloudflare", {}, event.currentTarget);
  }

  async passkey(state) {
    const enrollUrl = `https://${state.relay}/add#${state.code}`;
    const codeHtml = state.code
      ? `<span class="code">${state.code.slice(0, 3)} ${state.code.slice(3)}</span>`
      : '<span class="waiting"><span class="spin"></span>Getting a code</span>';

    const qrSection = state.code
      ? `<div class="panel qr-box">
           <span id="qr"></span>
           <p>Scan with the phone you will sign in from. The code works once, for ${Math.ceil(state.ttl / 60)} minutes.</p>
         </div>`
      : "";

    root.innerHTML = `
      ${renderPageHeader("Add a passkey")}
      <div class="panel kv">
        ${renderKeyValueRow("Open", `<span class="trunc">${escapeHtml(state.relay)}</span>`, `https://${state.relay}`)}
        ${renderKeyValueRow("Code", codeHtml, state.code)}
      </div>
      ${qrSection}
      <div class="waiting"><span class="spin"></span>Waiting for the passkey</div>`;

    if (!state.code) {
      return;
    }

    await loadScriptOnce("vendor/qrcode-1.4.4.js");
    const qrElement = byId("qr");
    if (!qrElement) {
      return;
    }
    const qr = window.qrcode(0, "L");
    qr.addData(enrollUrl);
    qr.make();
    qrElement.outerHTML = qr
      .createSvgTag({ cellSize: 3, margin: 0, scalable: true })
      .replace("<svg ", '<svg class="qr" ');
  }

  done(state) {
    const isAnywhere = Boolean(state.relay);
    const summaryRows = isAnywhere
      ? renderKeyValueRow("Address", `<span class="trunc">${escapeHtml(state.relay)}</span>`, `https://${state.relay}`) +
        renderKeyValueRow("Sign in", escapeHtml(state.passkey ? `Passkey on ${state.passkey}` : "Passkey"))
      : renderKeyValueRow("Address", escapeHtml(state.host), state.host) +
        renderKeyValueRow("IP", escapeHtml(state.ip), state.ip);

    const tokenReminder = isAnywhere
      ? `<div class="panel todo">
           <div class="item">
             <div class="row">
               ${ICONS.key}
               <span class="name">Delete the API token</span>
               <a class="btn" href="${CLOUDFLARE_TOKENS_URL}" target="_blank" rel="noopener">Open${ICONS.external}</a>
             </div>
           </div>
         </div>
         <p class="hint">Lost every passkey? Hold BOOT for 10 s to set up again.</p>`
      : "";

    root.innerHTML = `
      <div class="page-head">
        <span class="badge ok">${ICONS.check}</span>
        <h1>Setup complete</h1>
        <p class="muted">Connected to ${escapeHtml(state.ssid)}</p>
      </div>
      <div class="panel kv">${summaryRows}</div>
      ${tokenReminder}`;
  }
}

new SetupWizard().refresh();
