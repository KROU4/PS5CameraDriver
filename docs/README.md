# Website maintenance

GitHub Pages publishes `/docs` from `main`. English lives in `docs/index.html`
and Russian in `docs/ru/index.html`. The two pages share their styles and
background blur preview. There is no package manager, bundler, or build step.

## Design and assets

The site uses Quiet Mono for the type, color, spacing, and controls. The
first screen uses `assets/camera.webp`, an AI-generated illustration of
the CFI-ZEY1. It is not camera output.

- `assets/tokens.css` provides the Quiet Mono tokens.
- `assets/inter.css` serves the Latin and Cyrillic variable-weight subsets
  from Fontsource `@fontsource-variable/inter` 5.3.1. See
  `assets/inter-LICENSE.txt` for the license.
- `assets/studio.webp` is the room behind the transparent portrait in
  `assets/portrait.webp`. These generated images illustrate the effect.
- `assets/motion.js` is the Motion 12.43.0 UMD bundle (MIT). See
  `assets/motion-LICENSE.md`. The blur switch animates only the room.
  Changes are immediate when Motion is unavailable or reduced motion is enabled.

Downloads, language links, navigation, and disclosure work with regular
HTML. With JavaScript disabled, the preview shows the sharp scene and its
caption. The preview does not use a camera.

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

The Windows performance benchmarks used a live 1920×1080 stream configured
for 60 fps on Windows 11 with an RTX 3060 Ti and Ryzen 5 5600. The installed
Device MFT was 1.2.10. The command `ps5cam-ctl latency 1200 0` ran from
build 1.2.13. Each run measured 1200 frames after 30 warm-up frames and
recorded 0 frame sequence gaps.

| Date | Camera mode | Observed reader frame rate | Mean source timestamp to local Media Foundation reader | Mean GPU compute per frame |
| --- | --- | ---: | ---: | ---: |
| 2026-12-12 | Bokeh (mode 0) | 59.952 fps | 34.252 ms | 7.204 ms |
| 2026-12-17 | Second sensor without bokeh (mode 2) | 59.951 fps | 33.854 ms | 1.293 ms |

The reader measurement excludes application rendering, display, encoding,
and network. A slow consumer can add its own queue latency. Results apply
to this test setup.

## Preview and publish

From the repository root, run `python -m http.server 8765 --directory docs`.
Open `/` and `/ru/`. Check desktop and mobile layouts, download and language
links, both blur settings using pointer and keyboard, reduced motion, and
the FAQ, including the link to the black-screen answer. Check both locales
with JavaScript disabled and with the Motion bundle blocked. Run
`node --check docs/assets/depth.js`, `node --check docs/assets/site.js`, and
`git diff --check`.

Publication follows the repository's required PR check, merge, and GitHub
Pages deployment. Verify both live URLs, the served CSS, fonts, and JavaScript after deployment.
