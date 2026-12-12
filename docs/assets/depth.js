/* Illustrative stereo geometry; these are not captured camera frames. */
(() => {
  const lab = document.querySelector('[data-depth-lab]');
  if (!lab) return;

  const buttons = [...lab.querySelectorAll('[data-view]')];
  const panels = [...lab.querySelectorAll('[data-panel]')];
  const explanations = [...lab.querySelectorAll('[data-explanation]')];
  const slider = lab.querySelector('input[type="range"]');
  const output = lab.querySelector('output');
  const rightSubject = lab.querySelector('[data-right-subject]');
  const disparityLine = lab.querySelector('[data-disparity-line]');
  const depthSubject = lab.querySelector('[data-depth-subject]');
  const blur = lab.querySelector('[data-blur]');
  const language = document.documentElement.lang;
  const reducedMotion = window.matchMedia('(prefers-reduced-motion: reduce)');
  let activeView;
  let focusAnimation;

  function select(view) {
    if (view === activeView) return;
    if (focusAnimation) focusAnimation.cancel();

    const next = panels.find(panel => panel.dataset.panel === view);
    buttons.forEach(button => button.setAttribute('aria-pressed', String(button.dataset.view === view)));
    panels.forEach(panel => { panel.hidden = panel !== next; });
    explanations.forEach(item => { item.hidden = item.dataset.explanation !== view; });

    if (activeView && !reducedMotion.matches && typeof window.Motion?.animate === 'function') {
      focusAnimation = window.Motion.animate(next.firstElementChild, {
        filter: ['blur(7px)', 'blur(0px)'],
        opacity: [.65, 1],
        scale: [1.015, 1]
      }, { duration: .32, ease: [.32, .72, .3, 1] });
    }
    activeView = view;
  }

  function update() {
    const distance = Number(slider.value);
    const shift = 22 / distance;
    rightSubject.setAttribute('transform', `translate(${-shift} 0)`);
    disparityLine.setAttribute('x2', String(200 - shift));
    const tone = Math.min(255, Math.round(100 + 90 / distance));
    depthSubject.setAttribute('fill', `rgb(${tone}, ${tone}, ${tone})`);
    blur.setAttribute('stdDeviation', (3 * (1 / distance - 1 / 3)).toFixed(2));
    output.value = `${distance.toLocaleString(language, { minimumFractionDigits: 1, maximumFractionDigits: 1 })} ${language === 'ru' ? 'м' : 'm'}`;
    slider.setAttribute('aria-valuetext', output.value);
  }

  buttons.forEach(button => {
    button.disabled = false;
    button.addEventListener('click', () => select(button.dataset.view));
  });
  slider.disabled = false;
  slider.addEventListener('input', update);
  reducedMotion.addEventListener('change', event => {
    if (event.matches && focusAnimation) focusAnimation.cancel();
  });
  select('stereo');
  update();
  lab.setAttribute('data-interactive', '');
})();
