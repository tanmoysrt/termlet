// Line drawings of the two boards. <div data-board="esp8266" data-dims data-draw> gets the SVG; data-draw draws it in on load.
const pins = (xs, ys) => xs.flatMap((x) => ys.map((y) => `<circle cx="${x}" cy="${y}" r="3.6"/>`)).join('')
const range = (from, step, count) => Array.from({ length: count }, (_, i) => from + i * step)

// Callouts shown as numbers on phone: [callout index, x shift]. Antenna, LED, CH340, USB.
const NUMBERED = [[0, 0], [3, 0], [2, -14], [5, 0]]

const BOARDS = {
  esp8266: {
    w: 260, h: 210, mm: ['34.2 mm', '25.6 mm'],
    callouts: [
      ['l', 74, 34, 'Wi-Fi antenna'], ['l', 50, 92, 'ESP8266, 80 MHz'], ['l', 104, 162, 'CH340 USB serial'],
      ['r', 206, 30, 'Status LED'], ['r', 210, 110, '4 MB flash'], ['r', 196, 190, 'Micro-USB to the server'],
    ],
    body: `
      <rect class="pcb" x="10" y="10" width="240" height="180"/>
      <rect x="40" y="18" width="180" height="120"/>
      <path class="thin" d="M56 40h18v-12h12v12h12v-12h12v12h12v-12h12v12h12v-12h12v12h16"/>
      <rect class="shield" x="50" y="52" width="160" height="78"/>
      <text x="130" y="88">ESP-12F</text><text class="small" x="130" y="104">ESP8266EX · 4 MB</text>
      <g class="holes">${pins([24, 236], range(30, 20, 8))}</g>
      <rect x="36" y="154" width="22" height="16"/><circle cx="47" cy="162" r="4"/>
      <rect x="104" y="150" width="34" height="24"/><text class="small" x="121" y="166">CH340</text>
      <rect class="usb" x="150" y="176" width="46" height="24"/>
      <circle class="led" cx="206" cy="30" r="2.6"/>`,
  },
  esp32: {
    w: 360, h: 210, mm: ['51.4 mm', '28.3 mm'],
    body: `
      <rect class="pcb" x="10" y="10" width="330" height="182"/>
      <rect x="20" y="40" width="160" height="122"/>
      <path class="thin" d="M40 52v14h-12v12h12v12h-12v12h12v12h-12v12h12v12h-12v12h12v14"/>
      <rect class="shield" x="60" y="50" width="110" height="102"/>
      <text x="115" y="98">ESP32</text><text class="small" x="115" y="114">WROOM-32 · 4 MB</text>
      <g class="holes">${pins(range(30, 20, 15), [22, 180])}</g>
      <rect x="230" y="82" width="38" height="38"/><text class="small" x="249" y="105">CP2102</text>
      <rect x="286" y="48" width="22" height="16"/><circle cx="297" cy="56" r="4"/>
      <rect x="286" y="138" width="22" height="16"/><circle cx="297" cy="146" r="4"/>
      <rect class="usb" x="326" y="78" width="30" height="46"/>
      <circle class="led" cx="314" cy="30" r="2.6"/>`,
  },
}

function boardSVG(key, dims, callouts, numbered) {
  const b = BOARDS[key]
  if (callouts) return calloutSVG(b)
  if (numbered) return numberedSVG(b)
  const pad = dims ? 44 : 4
  const [mw, mh] = b.mm
  const dim = dims ? `
    <g class="dim">
      <path d="M10 -26v-14M${b.w - 10} -26v-14M10 -33H${b.w - 10}"/>
      <path d="M${b.w + 14} 10h14M${b.w + 14} ${b.h - 18}h14M${b.w + 21} 10V${b.h - 18}"/>
      <text x="${b.w / 2}" y="-39">${mw}</text>
      <text x="${b.w + 34}" y="${b.h / 2 - 4}" transform="rotate(90 ${b.w + 34} ${b.h / 2 - 4})">${mh}</text>
    </g>` : ''
  return `<svg class="board" viewBox="${-pad + 4} ${-pad} ${b.w + pad * 2} ${b.h + pad * 1.4}" role="img" aria-label="${key} board">
    <g>${b.body}</g>${dim}</svg>`
}

function calloutSVG(b) {
  const side = 150
  const lines = b.callouts.map(([dir, x, y, label]) => {
    const end = dir === 'l' ? -24 : b.w + 24
    const text = dir === 'l' ? `<text class="co l" x="${end - 8}" y="${y + 4}">${label}</text>` : `<text class="co r" x="${end + 8}" y="${y + 4}">${label}</text>`
    return `<g class="call"><path d="M${x} ${y}H${end}"/><circle cx="${x}" cy="${y}" r="2.4"/>${text}</g>`
  }).join('')
  return `<svg class="board big" viewBox="${-side} -10 ${b.w + side * 2} ${b.h + 20}" role="img" aria-label="ESP8266 board with labeled parts">
    <g>${b.body}</g>${lines}</svg>`
}

function numberedSVG(b) {
  const marks = NUMBERED.map(([index, shift], n) => {
    const [, pointX, y] = b.callouts[index]
    const x = pointX + shift
    return `<g class="num-mark"><rect x="${x - 9}" y="${y - 9}" width="18" height="18"/><text x="${x}" y="${y + 4}">${n + 1}</text></g>`
  }).join('')
  return `<svg class="board" viewBox="-10 -10 ${b.w + 20} ${b.h + 20}" role="img" aria-label="ESP8266 board with numbered parts"><g>${b.body}</g>${marks}</svg>`
}

document.querySelectorAll('[data-board]').forEach((el) => {
  el.innerHTML = boardSVG(el.dataset.board, 'dims' in el.dataset, 'callouts' in el.dataset, 'numbered' in el.dataset)
  if (!('draw' in el.dataset) || document.documentElement.classList.contains('still')) return
  el.querySelectorAll('svg > g:first-of-type :is(rect, path, circle):not(.led)').forEach((shape) => shape.setAttribute('pathLength', 1))
  el.classList.add('drawing')
  new IntersectionObserver(([entry], observer) => entry.isIntersecting && (el.classList.add('go'), observer.disconnect()), { threshold: 0.35 }).observe(el)
})
