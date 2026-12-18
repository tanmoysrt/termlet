/**
 * Browser WebAuthn helper served at /_auth/passkey.js for both relay-served auth pages
 * and the console's Passkeys menu.
 */
export const PASSKEY_CLIENT_JS = `// WebAuthn passkey client for termlet.
const Passkey = (() => {
  const encodeBase64Url = (buffer) =>
    btoa(String.fromCharCode(...new Uint8Array(buffer)))
      .replace(/\\+/g, "-")
      .replace(/\\//g, "_")
      .replace(/=+$/, "");

  const decodeBase64Url = (text) =>
    Uint8Array.from(atob(text.replace(/-/g, "+").replace(/_/g, "/")), (ch) => ch.charCodeAt(0));

  const post = (path, body = {}) =>
    fetch(path, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(body),
    }).then(async (response) => ({
      ...(await response.json().catch(() => ({}))),
      status: response.status,
    }));

  async function signIn() {
    const challenge = await post("/_auth/login/begin");
    if (challenge.status !== 200) return challenge;

    const credential = await navigator.credentials.get({
      publicKey: {
        challenge: decodeBase64Url(challenge.challenge),
        rpId: challenge.rpId,
        userVerification: "required",
        timeout: challenge.timeout,
      },
    });

    const assertion = credential.response;
    return post("/_auth/login/finish", {
      id: credential.id,
      clientDataJSON: encodeBase64Url(assertion.clientDataJSON),
      authenticatorData: encodeBase64Url(assertion.authenticatorData),
      signature: encodeBase64Url(assertion.signature),
    });
  }

  async function add(code) {
    const options = await post("/_auth/enroll/begin", code ? { code } : {});
    if (options.status !== 200) return options;

    const publicKey = options.publicKey;
    publicKey.challenge = decodeBase64Url(publicKey.challenge);
    publicKey.user.id = decodeBase64Url(publicKey.user.id);
    publicKey.excludeCredentials = publicKey.excludeCredentials.map((cred) => ({
      ...cred,
      id: decodeBase64Url(cred.id),
    }));

    const credential = await navigator.credentials.create({ publicKey });
    const attestation = credential.response;
    return post("/_auth/enroll/finish", {
      clientDataJSON: encodeBase64Url(attestation.clientDataJSON),
      attestationObject: encodeBase64Url(attestation.attestationObject),
    });
  }

  function message(error) {
    if (error && error.name === "NotAllowedError") {
      return "The passkey prompt was closed. Try again.";
    }
    if (error && error.name === "InvalidStateError") {
      return "This device already has a passkey for termlet.";
    }
    return (error && error.message) || "Could not reach termlet";
  }

  return { signIn, add, post, message };
})();
window.Passkey = Passkey;
`;
