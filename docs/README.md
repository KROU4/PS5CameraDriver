# Website maintenance

GitHub Pages publishes `/docs` from `main`. English lives in `docs/index.html`
and Russian in `docs/ru/index.html`. The two pages share their styles and
stereo demo. There is no package manager, bundler, or build step.

## Design and assets

The site uses Quiet Mono for the type, color, spacing, and controls. The
first screen uses `assets/camera.webp`, an AI-generated illustration of
the CFI-ZEY1. It is not camera output.

- `assets/tokens.css` provides the Quiet Mono tokens.
- `assets/inter.css` serves the Latin and Cyrillic variable-weight subsets
  from Fontsource `@fontsource-variable/inter` 5.3.1. See
  `assets/inter-LICENSE.txt` for the license.
- `assets/motion.js` is the Motion 12.43.0 UMD bundle (MIT). See
  `assets/motion-LICENSE.md`. The demo uses its short refocus transition
  after you select an optical view. The controls work if the bundle
  fails to load and skip animation when reduced motion is enabled.

Downloads, language links, navigation, and disclosure work with regular
HTML. With JavaScript disabled, all three depth diagrams and their
explanations are visible. With JavaScript, the distance slider illustrates
how disparity changes with distance while the background stays at 3 m.
The demo uses drawn scenes and approximate geometry.

## Technical source of truth

- `src/core/cameramodes.cpp` describes the packed 2448×1088 depth stream.
- `src/core/pipeline.h` describes the 1920×1080 image and 960×540 second view.
- `src/core/pipeline.cpp` implements approximately 640×360 matching, census,
  four-path SGM by default, confidence and consistency checks, hole filling,
  temporal and guided filtering, subject analysis, and compositing.
- The `installer/` README files cover installation and platform limitations.

Windows uses Direct3D 11 stereo bokeh. Linux Vulkan bokeh is experimental.
macOS exposes the plain camera without bokeh. The installer obtains and
verifies the firmware separately. Keep the platform limitations and
SmartScreen information visible, and use `releases/latest/download/` links
for release packages and checksums.

Performance measurements are from release 1.2.9 on Windows 11 with an
RTX 3060 Ti and Ryzen 5 5600, live 1080p bokeh, and 180 measured frames after
30 warm-up frames. The test recorded 59.825 fps, 33.592 ms mean from the
source timestamp to the local Media Foundation reader, and 6.431 ms mean GPU
compute. The reader measurement excludes application rendering, display,
encoding, and network.

## Preview and publish

From the repository root, run `python -m http.server 8765 --directory docs`.
Open `/` and `/ru/`. Check desktop and mobile layouts, download and language
links, all three diagram buttons, slider endpoints, reduced motion, and the
FAQ, including the link to the black-screen answer. Check both locales with
JavaScript disabled. Run `node --check docs/assets/depth.js`,
`node --check docs/assets/site.js`, and `git diff --check`.

Publication follows the repository's required PR check, merge, and GitHub
Pages deployment. Verify both live URLs, the served CSS, fonts, and JavaScript after deployment.
