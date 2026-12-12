/* The room and portrait are separate layers in this illustration. */
(() => {
  const demo = document.querySelector('[data-depth-demo]');
  if (!demo) return;

  const background = demo.querySelector('[data-depth-background]');
  const controls = demo.querySelector('[data-depth-controls]');
  const reducedMotion = window.matchMedia('(prefers-reduced-motion: reduce)');
  let animation;

  function stopAnimation() {
    animation?.stop();
    animation = undefined;
    background.style.removeProperty('filter');
  }

  function update(animate) {
    const next = controls.querySelector('[data-depth-option]:checked').value;
    if (next === demo.dataset.depthState) return;

    const motion = animate && !reducedMotion.matches && typeof window.Motion?.animate === 'function';
    const currentFilter = motion ? getComputedStyle(background).filter : undefined;
    stopAnimation();
    demo.dataset.depthState = next;

    if (motion) {
      const targetFilter = getComputedStyle(background).filter;
      background.style.filter = currentFilter;
      animation = window.Motion.animate(currentFilter, targetFilter, {
        duration: .42,
        ease: [.32, .72, .3, 1],
        onUpdate: filter => { background.style.filter = filter; },
        onComplete: () => { background.style.removeProperty('filter'); }
      });
    }
  }

  update(false);
  controls.addEventListener('change', () => update(true));
  reducedMotion.addEventListener('change', event => {
    if (event.matches) stopAnimation();
  });
  controls.hidden = false;
})();
