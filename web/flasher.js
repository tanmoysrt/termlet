// Real Web Serial firmware flasher for ESP8266 and ESP32 using esptool-js.
import { ESPLoader, Transport } from 'https://esm.sh/esptool-js@0.7.1'

const SITE_URL = 'termlet.tanmoysarkar.me/#flash'
const SETUP_GUIDE_URL = 'https://github.com/tanmoysrt/termlet/blob/main/docs/setup.md'

const DEFAULT_MANIFEST = {
  version: 'v1.0',
  date: 'Latest',
  chips: {
    esp8266: {
      name: 'ESP8266',
      price: '$3',
      board: 'NodeMCU, Wemos D1 mini',
      size: '715 KB',
      baudrate: 460800,
      bin: 'termlet-esp8266.bin',
      mergedPath: 'firmware/termlet-esp8266.bin',
      parts: [
        { address: 0x0, path: 'firmware/esp8266-app.bin' },
        { address: 0x200000, path: 'firmware/esp8266-fs.bin.gz', gzip: true },
      ],
    },
    esp32: {
      name: 'ESP32',
      price: '$5',
      board: 'ESP32 DevKit V1',
      size: '1.45 MB',
      baudrate: 460800,
      bin: 'termlet-esp32.bin',
      mergedPath: 'firmware/termlet-esp32.bin',
      parts: [
        { address: 0x1000, path: 'firmware/esp32-bootloader.bin' },
        { address: 0x8000, path: 'firmware/esp32-partitions.bin' },
        { address: 0xe000, path: 'firmware/esp32-boot_app0.bin' },
        { address: 0x10000, path: 'firmware/esp32-app.bin' },
        { address: 0x390000, path: 'firmware/esp32-fs.bin.gz', gzip: true },
      ],
    },
  },
}

const ICONS = {
  usb: '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M12 3v14M8 7l4-4 4 4M7 13v2a2 2 0 0 0 2 2h3m5-6v2a2 2 0 0 1-2 2h-3"/><circle cx="12" cy="19.5" r="1.5"/></svg>',
  warn: '<svg viewBox="0 0 24 24" fill="none" stroke="#b45309" stroke-width="1.6" stroke-linecap="round"><circle cx="12" cy="12" r="9"/><path d="M12 7.5v5.5M12 16.5v.01"/></svg>',
  ok: '<svg viewBox="0 0 24 24" fill="none" stroke="#15a34a" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><circle cx="12" cy="12" r="9"/><path d="m8 12.5 2.8 2.8L16 10"/></svg>',
  err: '<svg viewBox="0 0 24 24" fill="none" stroke="#d92d20" stroke-width="1.6" stroke-linecap="round"><circle cx="12" cy="12" r="9"/><path d="m9 9 6 6m0-6-6 6"/></svg>',
}

function sleep(ms) {
  return new Promise((resolve) => setTimeout(resolve, ms))
}

function makeBoardReset(transport, resetDelay, shouldSkip) {
  return {
    async reset() {
      if (shouldSkip()) return
      const port = transport.device
      await port.setSignals({ dataTerminalReady: false, requestToSend: false })
      await port.setSignals({ dataTerminalReady: true, requestToSend: true })
      await port.setSignals({ dataTerminalReady: false, requestToSend: true })
      await sleep(100)
      await port.setSignals({ dataTerminalReady: true, requestToSend: false })
      await sleep(resetDelay)
      await port.setSignals({ dataTerminalReady: false, requestToSend: false })
    },
  }
}

function escapeHtml(text) {
  return String(text).replace(/[&<>"']/g, (ch) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[ch]))
}

function canFlash() {
  return 'serial' in navigator && !/Android|iPhone|iPad/i.test(navigator.userAgent)
}

function esptoolCommand(c) {
  return `esptool.py --chip ${c.name.toLowerCase()} --baud ${c.baudrate} write_flash 0x0 ${c.bin}`
}

async function fetchBinaryPart(part) {
  const response = await fetch(part.path)
  if (!response.ok) {
    throw new Error(`Could not download ${part.path} (${response.status})`)
  }
  if (part.gzip) {
    if (typeof DecompressionStream !== 'function') {
      throw new Error('This browser cannot decompress firmware images')
    }
    const stream = response.body.pipeThrough(new DecompressionStream('gzip'))
    return new Uint8Array(await new Response(stream).arrayBuffer())
  }
  return new Uint8Array(await response.arrayBuffer())
}

function resolveDetectedChip(chipName, description) {
  const family = String(chipName || description || '').trim().toUpperCase()
  if (family === 'ESP8266' || family.startsWith('ESP8266')) return 'esp8266'
  if (family === 'ESP32') return 'esp32'
  return null
}

function uprightBoardSVG(chip) {
  const is8266 = chip === 'esp8266'
  const chipTop = is8266 ? 'ESP-12F' : 'ESP32'
  const chipSub = is8266 ? 'ESP8266' : 'WROOM-32'
  const leftLbl = is8266 ? 'RST' : 'EN'
  const rightLbl = is8266 ? 'FLASH' : 'BOOT'
  const pins = Array.from({ length: 9 }, (_, i) => {
    const y = 28 + i * 16
    return `<circle class="b-pin" cx="133" cy="${y}" r="2.4"/><circle class="b-pin" cx="227" cy="${y}" r="2.4"/>`
  }).join('')
  return `
    <svg viewBox="0 0 360 202" role="img" aria-label="${chipTop} board held upright with USB at the bottom, ${leftLbl} on the left, and ${rightLbl} on the right">
      <rect class="b-pcb" x="124" y="14" width="112" height="162" rx="6"/>
      ${pins}
      <rect class="b-mod" x="144" y="22" width="72" height="84" rx="3"/>
      <path class="b-ant" d="M152 38v-9h8v9h8v-9h8v9h8v-9h8v9h8"/>
      <rect class="b-shield" x="148" y="44" width="64" height="58" rx="3"/>
      <text class="b-lbl-m" x="180" y="71">${chipTop}</text>
      <text class="b-lbl-s" x="180" y="85">${chipSub}</text>
      <rect class="b-usb" x="164" y="156" width="32" height="24" rx="3"/>
      <text class="b-lbl-s" x="180" y="194">USB</text>
      <g>
        <rect class="b-btn" x="142" y="137" width="18" height="22" rx="3"/>
        <circle class="b-cap" cx="151" cy="148" r="4"/>
        <path class="b-call-idle" d="M142 148 H106"/>
        <text class="b-lbl-end" x="100" y="152">${leftLbl}</text>
      </g>
      <g>
        <rect class="b-hot" x="200" y="137" width="18" height="22" rx="3"/>
        <circle class="b-hot-cap" cx="209" cy="148" r="4"/>
        <circle class="pulse-ring" cx="209" cy="148" r="10"/>
        <path class="b-call" d="M218 148 H254"/>
        <text class="b-lbl-hot" x="260" y="147">${rightLbl}</text>
        <text class="b-lbl-start" x="260" y="161">Right of USB</text>
      </g>
    </svg>`
}

function chipPicker(chips, selected) {
  return `<div class="fl-chips" role="radiogroup" aria-label="Board">${Object.entries(chips).map(([key, c]) =>
    `<button class="fl-chip" type="button" role="radio" aria-checked="${key === selected}" data-chip="${key}"><span><b>${escapeHtml(c.name)}</b><span class="num">${escapeHtml(c.size)}</span></span><i></i></button>`).join('')}</div>`
}

const VIEWS = {
  ready: (manifest, chip, { erase }) => {
    const c = manifest.chips[chip]
    return `${chipPicker(manifest.chips, chip)}
      <div class="fl-rows">
        <div class="fl-row"><span>Boards</span><span>${escapeHtml(c.board)}</span></div>
        <div class="fl-row"><span>Release</span><span class="num">${escapeHtml(manifest.version)} · ${escapeHtml(manifest.date)}</span></div>
        <div class="fl-row"><span>Erase saved Wi-Fi</span><button class="sw" type="button" role="switch" aria-checked="${erase}" data-erase aria-label="Erase saved Wi-Fi"></button></div>
      </div>
      <button class="btn primary" type="button" data-prepare>${ICONS.usb} Flash termlet</button>
      <div class="fl-alt"><button type="button" data-cli>Use esptool instead</button><a class="link" href="${escapeHtml(c.mergedPath)}" download="${escapeHtml(c.bin)}">Download .bin</a></div>
      <div class="fl-code" data-code hidden><code>${escapeHtml(esptoolCommand(c))}</code><button class="btn" type="button" data-copy="${escapeHtml(esptoolCommand(c))}">Copy</button></div>`
  },
  prepare: (_manifest, chip) => {
    const keyName = chip === 'esp8266' ? 'FLASH' : 'BOOT'
    return `
      <div class="fl-art">${uprightBoardSVG(chip)}</div>
      <div class="fl-copy">
        <h3 data-focus tabindex="-1">Hold ${keyName} to enter flash mode</h3>
        <p>Press and hold <span class="fl-kbd">${keyName}</span> on the right side of the USB port, then click Proceed. Release it once writing starts.</p>
      </div>
      <button class="btn primary" type="button" data-go>Proceed to flash</button>
      <div class="fl-alt"><button type="button" data-back>Back</button><span class="fl-hint">Right of the USB port</span></div>`
  },
  unsupported: (manifest, chip) => {
    const c = manifest.chips[chip]
    return `
      <div class="fl-note">${ICONS.warn}<div><b>Continue on a computer</b><span>Flashing in the browser needs Web Serial on a computer. Open this link in a browser that supports it, or use esptool below.</span></div></div>
      <div class="fl-code fl-link"><code>${SITE_URL}</code><button class="btn" type="button" data-copy="https://${SITE_URL}">Copy link</button></div>
      <details class="fl-more"><summary>Other install methods</summary>
        ${chipPicker(manifest.chips, chip)}
        <div class="fl-code"><code>${escapeHtml(esptoolCommand(c))}</code><button class="btn" type="button" data-copy="${escapeHtml(esptoolCommand(c))}">Copy</button></div>
        <div class="fl-alt"><span></span><a class="link" href="${escapeHtml(c.mergedPath)}" download="${escapeHtml(c.bin)}">Download ${escapeHtml(c.bin)}</a></div>
      </details>`
  },
  flashing: (manifest, chip, { pct = 0, log = '', statusLabel = 'Connecting to board' }) => {
    const c = manifest.chips[chip]
    return `
      <div class="fl-status"><span data-focus tabindex="-1"><i class="spin"></i><span data-status>${escapeHtml(statusLabel)}</span></span><span class="num" data-pct>${pct} %</span></div>
      <div class="bar"><i data-bar style="width:${pct}%"></i></div>
      <div class="fl-log" data-log>${escapeHtml(log)}</div>
      <div class="fl-alt"><span>Keep the USB cable connected</span><span class="num" data-size>${escapeHtml(c.size)}</span></div>`
  },
  done: () => `
    <div class="fl-note">${ICONS.ok}<div><b data-focus tabindex="-1">termlet is on your board</b><span>Now set it up from your phone.</span></div></div>
    <ol class="fl-steps">
      <li>Plug it into your desktop<span>USB</span></li>
      <li>Join its Wi-Fi<span>termlet-1.0</span></li>
      <li>Follow the setup page</li>
    </ol>
    <div class="fl-alt"><button type="button" data-reset>Flash another board</button><a class="link" href="${SETUP_GUIDE_URL}" target="_blank" rel="noopener">Setup guide</a></div>`,
  error: (manifest, chip, { errorTitle = '', errorHint = '', errorDetail = '', log = '', restartRequired = false }) => {
    const c = manifest.chips[chip]
    const head = log ? `${escapeHtml(log)}\n` : ''
    const title = errorTitle || 'Could not flash the board'
    const hint = errorHint || 'Check the USB data cable, close other serial tools, or hold BOOT/FLASH while clicking Try again.'
    const action = restartRequired
      ? '<button class="btn primary" type="button" data-reset>Start over</button>'
      : `<button class="btn primary" type="button" data-go>Try again</button>
      <div class="fl-alt"><button type="button" data-cli>Use esptool instead</button><a class="link" href="${escapeHtml(c.mergedPath)}" download="${escapeHtml(c.bin)}">Download .bin</a></div>
      <div class="fl-code" data-code hidden><code>${escapeHtml(esptoolCommand(c))}</code><button class="btn" type="button" data-copy="${escapeHtml(esptoolCommand(c))}">Copy</button></div>`
    return `
      <div class="fl-note">${ICONS.err}<div><b data-focus tabindex="-1">${escapeHtml(title)}</b><span>${escapeHtml(hint)}</span></div></div>
      <div class="fl-log">${head}<span class="bad">${escapeHtml(errorDetail || 'Failed to connect: no serial data received')}</span></div>
      <div style="height:16px"></div>
      ${action}`
  },
}

async function loadManifest() {
  try {
    const res = await fetch('firmware/manifest.json', { cache: 'no-cache' })
    if (!res.ok) return DEFAULT_MANIFEST
    const data = await res.json()
    if (!data || !data.chips || !data.chips.esp8266 || !data.chips.esp32) return DEFAULT_MANIFEST
    return data
  } catch {
    return DEFAULT_MANIFEST
  }
}

async function initFlasher(root) {
  let manifest = DEFAULT_MANIFEST
  let chip = 'esp8266'
  let erase = false
  let state = canFlash() ? 'ready' : 'unsupported'
  let logLines = []
  let busy = false

  const syncSteps = () => {
    const steps = document.querySelector('[data-flash-steps]')
    if (steps) steps.hidden = state === 'unsupported'
    const active = state === 'done' ? 3 : state === 'ready' || state === 'unsupported' ? 1 : 2
    document.querySelectorAll('[data-flash-steps] li').forEach((li) => {
      const n = Number(li.dataset.step)
      li.classList.toggle('active', n === active)
      li.classList.toggle('done', n < active)
    })
  }

  const draw = (extra = {}) => {
    root.innerHTML = VIEWS[state](manifest, chip, { erase, log: logLines.slice(-6).join('\n'), ...extra })
    root.dataset.state = state
    syncSteps()
  }

  const focusState = () => root.querySelector('[data-focus]')?.focus()

  const appendLog = (line) => {
    const cleaned = String(line || '').replace(/\r/g, '').trim()
    if (!cleaned) return
    logLines.push(cleaned)
    if (logLines.length > 24) logLines.shift()
    const logEl = root.querySelector('[data-log]')
    if (logEl) logEl.textContent = logLines.slice(-6).join('\n')
  }

  const setStatus = (label) => {
    const el = root.querySelector('[data-status]')
    if (el) el.textContent = label
  }

  const setProgress = (pct) => {
    const clamped = Math.max(0, Math.min(100, Math.round(pct)))
    const pctEl = root.querySelector('[data-pct]')
    const barEl = root.querySelector('[data-bar]')
    if (pctEl) pctEl.textContent = `${clamped} %`
    if (barEl) barEl.style.width = `${clamped}%`
  }

  const flashBoard = async () => {
    if (busy) return
    let port
    try {
      port = await navigator.serial.requestPort()
    } catch (err) {
      if (err && err.name === 'NotFoundError') return
      state = 'error'
      draw({ errorDetail: err?.message || 'Could not open USB serial port' })
      focusState()
      return
    }

    busy = true
    logLines = ['Connecting to board over USB serial', 'On some ESP32 boards, hold BOOT while connecting']
    state = 'flashing'
    draw({ pct: 0, statusLabel: 'Connecting to board' })
    focusState()

    let transport
    let sawNormalBoot = false
    let resetAttempt = 0
    try {
      // Connect and detect the chip BEFORE downloading any firmware binary.
      transport = new Transport(port, false)
      const targetBaud = chip === 'esp8266' ? 230400 : 460800
      const loader = new ESPLoader({
        transport,
        baudrate: targetBaud,
        romBaudrate: 115200,
        debugLogging: true,
        resetConstructors: {
          // Try syncing first without resetting in case the board is already in download mode.
          classicReset: (t, delay) => makeBoardReset(t, delay, () => resetAttempt++ === 0),
        },
        terminal: {
          clean: () => {},
          writeLine: (line) => {
            const text = String(line || '')
            if (/bootMode:0x1[0-9a-f]/i.test(text) || /boot:0x1[0-9a-f]/i.test(text)) {
              sawNormalBoot = true
            }
            if (!text.startsWith('Debug:')) {
              appendLog(text)
            }
          },
          write: () => {},
        },
      })
      // Never resend compressed blocks on timeout: the stub does not deduplicate seq numbers
      // and feeding the same deflate block twice corrupts the zlib stream (status 199 / 0xC7).
      loader.WRITE_BLOCK_ATTEMPTS = 1
      loader.DEFAULT_TIMEOUT = 10000
      loader.ERASE_WRITE_TIMEOUT_PER_MB = 60000

      let detectedDesc
      try {
        detectedDesc = await loader.main()
      } catch (connectErr) {
        if (sawNormalBoot) {
          throw new Error('Board booted normally instead of download mode. Hold BOOT on the board, click Try again, and release BOOT once writing starts.')
        }
        throw connectErr
      }
      const chipFamily = loader.chip?.CHIP_NAME || detectedDesc
      const detectedKey = resolveDetectedChip(chipFamily, detectedDesc)

      if (!detectedKey) {
        const err = new Error(`Detected ${chipFamily}. termlet supports ESP8266 and ESP32 only.`)
        err.title = 'Unsupported board'
        err.hint = 'Connect an ESP8266 or ESP32 board and start over.'
        err.restartRequired = true
        throw err
      }

      if (detectedKey !== chip) {
        const expected = manifest.chips[chip].name
        const actual = manifest.chips[detectedKey].name
        const err = new Error(`Expected ${expected}, but detected ${chipFamily}.`)
        err.title = 'Wrong board selected'
        err.hint = `You chose ${expected}, but an ${actual} is connected. Start over and choose ${actual}.`
        err.restartRequired = true
        throw err
      }

      appendLog(`Detected ${chipFamily}`)

      const target = manifest.chips[chip]
      const sizeEl = root.querySelector('[data-size]')
      if (sizeEl) sizeEl.textContent = target.size

      setStatus(`Downloading ${target.name} firmware`)
      appendLog(`Downloading ${target.name} firmware (${target.size})`)

      const fileArray = []
      for (const part of target.parts) {
        const data = await fetchBinaryPart(part)
        fileArray.push({ address: part.address, data })
      }

      const weights = fileArray.map((item) => Math.max(1, item.data.length))
      const totalWeight = weights.reduce((sum, w) => sum + w, 0)
      const partProgress = new Array(fileArray.length).fill(0)

      setStatus(`Writing termlet to your ${target.name}`)
      if (erase) {
        appendLog('Erasing flash and saved Wi-Fi')
      }

      await loader.writeFlash({
        fileArray,
        flashSize: 'keep',
        flashMode: 'keep',
        flashFreq: 'keep',
        eraseAll: erase,
        compress: true,
        reportProgress: (fileIndex, written, total) => {
          partProgress[fileIndex] = total > 0 ? Math.min(1, written / total) : 1
          const weighted = partProgress.reduce((sum, frac, idx) => sum + frac * weights[idx], 0)
          setProgress((weighted / totalWeight) * 100)
        },
      })

      setProgress(100)
      setStatus('Resetting board')
      appendLog('Resetting board')
      await loader.after('hard_reset')
      state = 'done'
      draw()
      focusState()
    } catch (err) {
      state = 'error'
      draw({
        errorTitle: err?.title || '',
        errorHint: err?.hint || '',
        errorDetail: err?.message || String(err),
        restartRequired: Boolean(err?.restartRequired),
      })
      focusState()
    } finally {
      busy = false
      if (transport) {
        try { await transport.disconnect() } catch {}
      } else if (port) {
        try { await port.close() } catch {}
      }
    }
  }

  root.addEventListener('click', async (event) => {
    const button = event.target.closest('button')
    if (!button) return

    if (button.dataset.chip) {
      chip = button.dataset.chip
      draw()
      root.querySelector('.fl-more')?.setAttribute('open', '')
      root.querySelector(`[data-chip=${chip}]`)?.focus({ preventScroll: true })
    } else if ('erase' in button.dataset) {
      erase = !erase
      button.setAttribute('aria-checked', String(erase))
    } else if ('prepare' in button.dataset) {
      state = 'prepare'
      draw()
      focusState()
    } else if ('back' in button.dataset) {
      state = 'ready'
      draw()
      root.querySelector(`[data-chip=${chip}]`)?.focus({ preventScroll: true })
    } else if ('go' in button.dataset) {
      flashBoard()
    } else if ('cli' in button.dataset) {
      root.querySelector('[data-code]')?.toggleAttribute('hidden')
    } else if ('reset' in button.dataset) {
      state = canFlash() ? 'ready' : 'unsupported'
      logLines = []
      draw()
      root.querySelector(`[data-chip=${chip}]`)?.focus()
    } else if (button.dataset.copy) {
      const original = button.textContent
      try {
        await navigator.clipboard.writeText(button.dataset.copy)
        button.textContent = 'Copied'
        setTimeout(() => { button.textContent = original }, 1500)
      } catch {
        button.textContent = 'Copy failed'
        setTimeout(() => { button.textContent = original }, 1500)
      }
    }
  })

  draw()
  manifest = await loadManifest()
  const releaseFooter = document.querySelector('[data-release-footer]')
  if (releaseFooter && manifest.version) releaseFooter.textContent = manifest.version
  if (state === 'ready' || state === 'unsupported') draw()
}

document.querySelectorAll('[data-flasher]').forEach(initFlasher)
