# Contributing

Thanks for your interest! Bug reports, ideas and pull requests are welcome. Issues and discussions
may be written in English or Russian.

## Bugs and ideas

Open an [issue](https://github.com/KROU4/PS5CameraDriver/issues/new/choose) using a template. Include
the driver and OS versions, the steps to reproduce the bug, the expected result and the result you
saw. For video issues, include the app, USB connection (for example, direct USB 3 or via a hub) and,
if relevant, the graphics card and bokeh setting.

Share only relevant excerpts from diagnostics that are available on your system.

- **Windows 11.** Run `winver` for the system version and
  `& "$env:ProgramFiles\PS5Camera\ps5cam-ctl.exe" doctor --no-capture` in PowerShell for setup details
  without opening the camera. Omit `--no-capture` to test video after closing other camera apps.
  Versions before 1.2.13 support `status` instead. Logs under
  `%ProgramData%\PS5Camera` are `dmft.log` for video, `vcam.log` for the optional virtual camera and
  `service\service.log` for the firmware service.
- **Linux.** Include the distribution and version, for example Ubuntu 24.04. For firmware problems,
  use `journalctl -u ps5camera-fwload`. If you installed bokeh, `journalctl -u ps5camera-bokeh`
  shows the bokeh service log.
- **macOS.** Include the version from `sw_vers -productVersion`. If available, use
  `/Library/Logs/PS5Camera.log` for firmware service errors.

Remove usernames, machine names, serial numbers and other identifying details before posting.
Please keep camera recordings out of public issues.

Questions about setup and usage go to [Discussions](https://github.com/KROU4/PS5CameraDriver/discussions).

## Pull requests

- One topic per pull request; describe what changes and how you tested it.
- Build with `.\build.ps1`, package with `.\package.ps1` (requires VS 2022 Build Tools and Windows SDK
  10.0.26100). The GitHub Actions check runs the same steps.
- After building, run `ctest --test-dir build/Release --output-on-failure`. These tests cover service
  failures, camera modes, CPU noise estimation and GPU denoise/stereo quality without opening a camera. GPU tests
  use WARP on Windows and lavapipe in Linux CI, so they need no physical GPU.
  CI also tests MSI installation, upgrade and removal on its disposable Windows runner.
- Follow the style of the surrounding code: C++20, comments explain *why* rather than *what*.
- Do not add Sony's firmware or any other third-party binaries to the repository.

## Quality regressions

The GPU regressions explicitly select each quality path, including correlated-noise and
large-motion fixtures. Version 1.2.8 enables detail restoration, conservative subject contour
tolerance and stationary-background depth smoothing through the shared picture settings.
Users can disable them together with `ps5cam-ctl set quality 0` on Windows or `quality=0`
in the Linux configuration. The core test/benchmark defaults stay neutral so baseline comparisons
remain explicit. Stereo-noise balancing, adaptive texture rejection and diagonal SGM remain
experimental and disabled. Recorded-camera regression measurements are required alongside
synthetic GPU tests before changing release defaults.

## Installer and latency checks

macOS CI tests the assembled ZIP on Apple Silicon and Intel, installs the hash-locked Python
dependencies, validates and starts the launchd service, and removes it. Its firmware input is
a synthetic fixture generated after confirming that the release ZIP contains no firmware binaries.
Run the CPU fixture tests with `python3 -I tools/tests/test-fwload.py`.

Windows timing regressions check the one-frame GPU metadata association, history reset, missing
timestamps and elapsed-time statistics. Timing tests must not publish shared camera status,
consume recording requests or change picture settings. Live measurements use
`ps5cam-ctl latency 360 0 report.csv`; repeat with a consumer delay to inspect backpressure.
Compare the same hardware, mode, settings and reader. Separate GPU computation from observable
capture-to-reader time, and report metadata coverage and any unavailable stages. A synthetic
queue test alone does not establish a camera-to-display latency improvement.

## License of contributions

The project is licensed under the [GNU GPL 3.0](LICENSE). By submitting a pull request you confirm
that the contribution is your own work (or that you have the right to submit it) and that you
license it under the same GPL-3.0.

## Release signing

The current Windows release files are unsigned. The
[code signing policy](README.md#code-signing-policy) describes the workflow available once SignPath
is configured. Changes to `build.ps1`, `package.ps1` and `.github/workflows` affect which files are
published with a release and should be called out in the pull request.
