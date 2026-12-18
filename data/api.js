/**
 * HTTP API client for the ESP32 board (both direct LAN and tunneled via Cloudflare Relay).
 */

export const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

export async function postForm(path, fields = {}) {
  const response = await fetch(path, {
    method: "POST",
    body: new URLSearchParams(fields),
  });
  const payload = await response.json().catch(() => ({}));
  return { status: response.status, ...payload };
}

export async function fetchJson(path) {
  try {
    const response = await fetch(path);
    return response.ok ? await response.json() : null;
  } catch {
    return null;
  }
}

export const BoardApi = {
  // 401 indicates an expired or missing session; 503 means the board is temporarily offline.
  async fetchAuthState() {
    const response = await fetch("/api/auth");
    if (response.status === 401) {
      return { session: false };
    }
    if (!response.ok) {
      throw new Error(String(response.status));
    }
    return response.json();
  },

  login: (pass) => postForm("/api/login", { pass }),
  logout: () => postForm("/api/logout"),
  logoutAll: () => postForm("/api/logout-all"),
  changePassword: (current, pass) => postForm("/api/password/change", { current, pass }),

  fetchSetupState: () => fetch("/api/setup").then((response) => response.json()),
  postSetupStep: (step, fields = {}) => postForm(`/api/setup/${step}`, fields),

  scanWifi: (fresh) =>
    fetch(`/api/scan${fresh ? "?fresh=1" : ""}`).then((response) => response.json()),

  async joinWifi(ssid, pass) {
    const response = await fetch("/api/join", {
      method: "POST",
      body: new URLSearchParams({ ssid, pass }),
    });
    return response.ok ? {} : response.json();
  },

  fetchJoinStatus: () => fetch("/api/join").then((response) => response.json()),

  // Polls until the join finishes; fetches fail temporarily while the ESP32 switches channels.
  async waitForWifiJoin(ssid) {
    for (let attempt = 0; attempt < 40; attempt++) {
      await sleep(1000);
      const status = await this.fetchJoinStatus().catch(() => null);
      if (status && status.ssid === ssid && (status.state === "joined" || status.state === "failed")) {
        return status;
      }
    }
    return { state: "failed", reason: "Could not connect" };
  },

  async scanAllWifi(fresh, onUpdate) {
    let result = await this.scanWifi(fresh);
    if (!fresh && !result.scanning && result.networks.length === 0) {
      result = await this.scanWifi(true);
    }
    onUpdate(result);

    while (result.scanning) {
      await sleep(800);
      result = await this.scanWifi(false);
      onUpdate(result);
    }
  },

  fetchLanDevices: (fresh = false) => fetchJson(`/api/devices${fresh ? "?fresh=1" : ""}`),
  saveWakeOnLan: (mac, label = "") => postForm("/api/wol", label ? { mac, label } : { mac }),
};
