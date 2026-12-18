// Wake / Check / Fix tour: tabs that switch a console mock and move on by themselves.
const STEPS = { wake: 6500, check: 5000, fix: 8500 }

const SESSION = [
  ['d', 'Fedora Linux 44 (Server Edition)'],
  ['d', 'Kernel 6.17.4-300.fc44.x86_64 on ttyUSB0'],
  ['', ''],
  ['', 'homelab login: <b>tanmoy</b>'],
  ['', 'Password:'],
  ['p', '[tanmoy@homelab ~]$ ', 'systemctl --failed'],
  ['', '  UNIT           LOAD   ACTIVE SUB'],
  ['', '<span class="bad">●</span> sshd.service   loaded <span class="bad">failed failed</span>'],
  ['p', '[tanmoy@homelab ~]$ ', 'sudo systemctl restart sshd'],
  ['p', '[tanmoy@homelab ~]$ ', 'systemctl is-active sshd'],
  ['ok', 'active'],
  ['p', '[tanmoy@homelab ~]$ ', ''],
]

function tour(root) {
  const still = document.documentElement.classList.contains('still')
  const tabs = [...root.querySelectorAll('[role=tab]')]
  const target = root.querySelector('[data-target] .dot')
  const thumb = root.querySelector('.thumb')
  let timer, stopScene = () => {}

  const show = (step, auto) => {
    clearTimeout(timer)
    stopScene()
    moveThumb(thumb, tabs.findIndex((tab) => tab.dataset.step === step))
    tabs.forEach((tab) => {
      const on = tab.dataset.step === step
      tab.setAttribute('aria-selected', on)
      tab.tabIndex = on ? 0 : -1
    })
    const caption = root.querySelector('.caption')
    if (caption) caption.textContent = tabs.find((tab) => tab.dataset.step === step).dataset.text
    root.querySelectorAll('[data-pane]').forEach((pane) => {
      const on = pane.dataset.pane === step
      pane.classList.toggle('show', on)
      pane.inert = !on
      pane.setAttribute('aria-hidden', !on)
    })
    stopScene = SCENES[step](root.querySelector(`[data-pane=${step}]`), target, !still)
    if (auto && !still) timer = setTimeout(() => show(next(step), true), STEPS[step])
  }

  const stopAuto = () => {
    clearTimeout(timer)
  }
  root.querySelector('.pane').addEventListener('click', (event) => {
    stopAuto()
    if (event.target.closest('.wake.up .mbtn')) show('fix', false)
  })
  let touched = false
  const takeOver = () => ((touched = true), stopAuto())
  root.addEventListener('focusin', takeOver)
  root.addEventListener('pointerdown', takeOver)
  tabs.forEach((tab, index) => {
    tab.addEventListener('click', () => show(tab.dataset.step, false))
    tab.addEventListener('keydown', (event) => {
      const move = { ArrowRight: 1, ArrowLeft: -1 }[event.key]
      if (!move) return
      const nextTab = tabs[(index + move + tabs.length) % tabs.length]
      nextTab.focus()
      show(nextTab.dataset.step, false)
    })
  })
  const first = new URLSearchParams(location.search).get('tour') || 'wake'
  if (still) return show(first)
  new IntersectionObserver(([entry], observer) => {
    if (!entry.isIntersecting || touched) return
    observer.disconnect()
    show(first, true)
  }, { threshold: 0.4 }).observe(root)
  show(first)
}

const SCENES = {
  wake(pane, target, play) {
    const title = pane.querySelector('h3'), line = pane.querySelector('p'), button = pane.querySelector('.mbtn')
    const set = (state) => {
      pane.classList.toggle('up', state === 'up')
      target.className = `dot ${{ off: '', waking: 'wait', up: 'on' }[state]}`
      title.textContent = { off: 'homelab is off', waking: 'Waking homelab', up: 'homelab is up' }[state]
      line.textContent = { off: 'Last seen 2 days ago', waking: 'Wake-on-LAN packet sent', up: 'Booted in 38 s' }[state]
      button.disabled = state === 'waking'
      button.innerHTML = { off: 'Wake', waking: '<i class="spin"></i>Waking', up: 'Open console' }[state]
    }
    let steps = []
    const wake = () => {
      steps.forEach(clearTimeout)
      set('waking')
      steps = [setTimeout(() => set('up'), 2400)]
    }
    set('off')
    button.onclick = () => pane.classList.contains('up') || wake()
    button.onfocus = () => button.disabled || pane.classList.contains('up') || steps.forEach(clearTimeout)
    if (play) steps = [setTimeout(wake, 1400)]
    return () => steps.forEach(clearTimeout)
  },

  check(pane, target, play) {
    target.className = 'dot on'
    const uptime = pane.querySelector('[data-uptime]')
    let seconds = 41
    const tick = () => (uptime.textContent = `up ${Math.floor(seconds / 60)}:${String(seconds++ % 60).padStart(2, '0')}`)
    tick()
    if (!play) return () => {}
    const interval = setInterval(tick, 1000)
    return () => clearInterval(interval)
  },

  fix(pane, target, play) {
    target.className = 'dot on'
    return typeSession(pane, play)
  },
}

// Slides the thumb under the tab at this index.
function moveThumb(thumb, index) {
  thumb.style.setProperty('--i', index)
}

function next(step) {
  const keys = Object.keys(STEPS)
  return keys[(keys.indexOf(step) + 1) % keys.length]
}

function typeSession(el, play) {
  const render = (count, typed) => SESSION.slice(0, count).map(([kind, text, cmd], index) => {
    const last = index === count - 1
    if (kind === 'p') return `<span class="p">${text}</span>${last ? typed : cmd}${last ? '<span class="cur"></span>' : ''}`
    return kind ? `<span class="${kind}">${text}</span>` : text
  }).join('\n')
  if (!play) {
    el.innerHTML = render(SESSION.length, '')
    return () => {}
  }
  let line = 0, char = 0, timer
  const tick = () => {
    if (line >= SESSION.length) return
    const [kind, , cmd = ''] = SESSION[line]
    if (kind === 'p' && char < cmd.length) {
      el.innerHTML = render(line + 1, cmd.slice(0, ++char))
      return (timer = setTimeout(tick, 35 + Math.random() * 45))
    }
    line++, char = 0
    el.innerHTML = render(line, cmd)
    timer = setTimeout(tick, kind === 'p' ? 320 : 70)
  }
  el.innerHTML = ''
  timer = setTimeout(tick, 250)
  return () => clearTimeout(timer)
}

const tourRoot = document.querySelector('[data-tour]')
if (tourRoot) tour(tourRoot)
