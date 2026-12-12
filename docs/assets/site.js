(() => {
  for (const link of document.querySelectorAll('.btn.primary, .package.primary-link, .github-link')) {
    link.addEventListener('pointerenter', event => {
      if (event.pointerType !== 'mouse') return;

      const bounds = link.getBoundingClientRect();
      link.style.setProperty('--fill-x', `${event.clientX - bounds.left}px`);
      link.style.setProperty('--fill-y', `${event.clientY - bounds.top}px`);
      link.setAttribute('data-cursor-fill', '');
    });
  }
})();
