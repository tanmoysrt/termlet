import { RELAY_PAGE_CSS } from "./styles.js";

const LOGO_SVG =
  '<svg class="logo" viewBox="0 0 512 512" aria-label="termlet">' +
  '<rect class="tile" width="512" height="512" rx="104"/>' +
  '<path class="mark" d="M148 164 L244 256 L148 348"/>' +
  '<path class="go" d="M288 348 H372"/>' +
  "</svg>";

const FAVICON_DATA_URI = `data:image/svg+xml,${encodeURIComponent(
  '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 512 512">' +
    '<rect width="512" height="512" rx="104" fill="#18181B"/>' +
    '<path d="M148 164 L244 256 L148 348" fill="none" stroke="#F6F6F4" stroke-width="56" stroke-linecap="round" stroke-linejoin="round"/>' +
    '<path d="M288 348 H372" fill="none" stroke="#22C55E" stroke-width="56" stroke-linecap="round"/>' +
    "</svg>",
)}`;

const PASSKEY_ICON_SVG =
  '<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4" stroke-linecap="round">' +
  '<path d="M4.2 11.5c.6-1 .8-2.1.8-3.5a3 3 0 0 1 6 0c0 1.2-.1 2.4-.4 3.5"/>' +
  '<path d="M8 8c0 2-.4 3.8-1.3 5.3M3 6.2A5.5 5.5 0 0 1 13.3 6.6M13.4 9.5c-.1 1.3-.4 2.5-.8 3.5"/>' +
  "</svg>";

const ACTION_RUNNER_JS = `
const byId = (id) => document.getElementById(id);

async function runPasskeyAction(defaultLabel, action) {
  const button = byId("go");
  const errorBox = byId("err");
  button.disabled = true;
  errorBox.hidden = true;
  button.innerHTML = '<span class="spin"></span>Waiting for the passkey';

  const result = await action().catch((error) => ({ error: Passkey.message(error) }));
  if (result && result.status === 200) {
    location.replace("/");
    return result;
  }

  button.disabled = false;
  button.innerHTML = defaultLabel;
  errorBox.textContent = result.error || "Something went wrong. Try again.";
  errorBox.hidden = false;
  return result;
}
`;

const RECOVERY_MODAL_HTML = `
<div class="scrim" id="help" hidden>
  <div class="modal" role="dialog" aria-modal="true" aria-labelledby="help-title">
    <h2 id="help-title">Lost your passkey?</h2>
    <ol class="steps">
      <li>Hold BOOT on the board for 10 s</li>
      <li>Wait for the light to blink slowly</li>
      <li>Open termlet.local and set it up again</li>
    </ol>
    <p class="hint">Setup removes the old passkeys. Wi-Fi stays saved.</p>
    <button class="btn" id="help-close">Close</button>
  </div>
</div>`;

const RECOVERY_MODAL_JS = `
const helpDialog = byId("help");
const setHelpVisible = (visible) => {
  helpDialog.hidden = !visible;
  (visible ? byId("help-close") : byId("lost")).focus();
};
byId("lost").onclick = () => setHelpVisible(true);
byId("help-close").onclick = () => setHelpVisible(false);
helpDialog.onclick = (event) => {
  if (event.target === helpDialog) setHelpVisible(false);
};
addEventListener("keydown", (event) => {
  if (event.key === "Escape" && !helpDialog.hidden) setHelpVisible(false);
});
`;

function renderDocument(title, body, extraHead = "") {
  return `<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width,initial-scale=1">
  <title>${title}</title>
  <link rel="icon" href="${FAVICON_DATA_URI}">
  ${extraHead}
  <style>${RELAY_PAGE_CSS}</style>
</head>
<body>
  <div class="col">${body}</div>
</body>
</html>`;
}

export function renderSignInPage() {
  const buttonLabel = `${PASSKEY_ICON_SVG}Sign in with a passkey`;
  const body = `
<div class="head">${LOGO_SVG}<h1>Sign in to termlet</h1></div>
<div class="stack">
  <button class="btn primary" id="go">${buttonLabel}</button>
  <p class="err-text" id="err" hidden></p>
</div>
<button class="link" id="lost">Lost your passkey?</button>
${RECOVERY_MODAL_HTML}
<script src="/_auth/passkey.js"></script>
<script>
${ACTION_RUNNER_JS}
${RECOVERY_MODAL_JS}
byId("go").onclick = () => runPasskeyAction(${JSON.stringify(buttonLabel)}, () => Passkey.signIn());
</script>`;

  return renderDocument("termlet", body);
}

export function renderAddPasskeyPage() {
  const buttonLabel = `${PASSKEY_ICON_SVG}Create passkey`;
  const body = `
<div class="head">
  ${LOGO_SVG}
  <h1>Add a passkey</h1>
  <p class="muted">Enter the code from termlet</p>
</div>
<div class="stack">
  <input class="code" id="code" inputmode="numeric" autocomplete="one-time-code" maxlength="7" aria-label="Code">
  <p class="err-text" id="err" hidden></p>
  <button class="btn primary" id="go">${buttonLabel}</button>
</div>
<script src="/_auth/passkey.js"></script>
<script>
${ACTION_RUNNER_JS}
const codeInput = byId("code");
codeInput.value = location.hash.slice(1).replace(/\\D/g, "").slice(0, 6);
codeInput.focus();

const submitCode = async () => {
  const code = codeInput.value.replace(/\\D/g, "");
  if (code.length !== 6) {
    byId("err").textContent = "Enter the 6-digit code";
    byId("err").hidden = false;
    return;
  }
  const result = await runPasskeyAction(${JSON.stringify(buttonLabel)}, () => Passkey.add(code));
  codeInput.classList.toggle("err", Boolean(result && result.status === 401));
};

byId("go").onclick = submitCode;
codeInput.addEventListener("keydown", (event) => {
  if (event.key === "Enter") submitCode();
});
</script>`;

  return renderDocument("termlet", body);
}

export function renderOfflinePage() {
  const body = `
<div class="head">
  ${LOGO_SVG}
  <h1>termlet is offline</h1>
  <p class="muted">It reconnects on its own when it is back on Wi-Fi</p>
</div>
<div class="wait"><span class="spin"></span>Checking every 10 s</div>`;

  return renderDocument("termlet", body, '<meta http-equiv="refresh" content="10">');
}
