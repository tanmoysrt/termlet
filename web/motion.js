// Page motion: sticky nav shadow and fade-in of [data-reveal] blocks as they scroll into view.
const nav = document.querySelector('nav')
const onScroll = () => nav.classList.toggle('stuck', scrollY > 8)
addEventListener('scroll', onScroll, { passive: true })
onScroll()

const reveal = new IntersectionObserver((entries) => entries.forEach((entry) => {
  if (!entry.isIntersecting) return
  entry.target.classList.add('in')
  reveal.unobserve(entry.target)
}), { threshold: 0.15, rootMargin: '0px 0px -40px 0px' })
document.querySelectorAll('[data-reveal]').forEach((el) => reveal.observe(el))

const reduce = matchMedia('(prefers-reduced-motion: reduce)')
const syncSvgMotion = () => document.querySelectorAll('svg').forEach((svg) =>
  reduce.matches || document.documentElement.classList.contains('still') ? svg.pauseAnimations() : svg.unpauseAnimations())
reduce.addEventListener('change', syncSvgMotion)
syncSvgMotion()
