# Version 1.2.13 — 12 December 2026

On Windows, run `ps5cam-ctl doctor` to check the installed components, service, USB connection
and a short live sample. Use `doctor --no-capture` to keep the camera closed. The live report
helps locate delays and identify a persistently dark picture without saving frames.

For the default Windows installation (Device MFT), `ps5cam-ctl dshow-rate 60` returns the rate
to pass to FFmpeg for 1080p. This handles the one-tick rounding difference that can make FFmpeg reject
an explicit 60 fps request. Applications that select the rate automatically need no changes.

After a successful interactive installation on Windows, Linux or macOS, the installer offers
to open the PS5CameraDriver repository so you can star it on GitHub. The offer is optional
and is skipped in unattended installations.

# Version 1.2.12 — 12 December 2026

On Windows, `ps5cam-ctl latency` reports `sequence gaps` separately from `reported dropped frames`.
Sequence gaps count missing sequence numbers between adjacent measured frames with increasing
sequence numbers. For example, `pairs=119/119` means all 119 adjacent pairs in a 120-frame
measurement could be compared. With no comparable pairs, the CLI reports `unavailable`.
The CSV format remains compatible. The change is limited to diagnostic reporting.

# Version 1.2.11 — 6 December 2026

Windows diagnostics now report why a camera stream stays black. The Device MFT logs a four-second
stream summary or the reason no picture appeared, and the tray status shows the reason.
The service log and `ps5cam-ctl status` show the camera's USB path, including any hubs up to the
root hub. Connect the camera directly to a USB 3 port on the computer when troubleshooting.

# Version 1.2.10 — 15 October 2026

Fixes small colour changes getting stuck in temporal denoising. The accumulated image now keeps
fractional values in half-float GPU textures instead of rounding to eight bits on every frame.
The final NV12/YUY2 output formats, filtering strength and number of processing passes are unchanged.
The fix applies to the shared Windows/Linux picture pipeline whenever denoising is enabled.

A compiled GPU regression reproduces the old error and verifies convergence after the fix:
mean chroma error for a small colour step fell from 2.635 to 0.439 studio-range codes. Existing
moving-detail, edge, correlated-noise and reset tests pass. This is a correction to colour
accumulation, not a claim of a large overall noise reduction: three recorded scenes showed
temporal brightness variation changing by +1.81%, -1.73% and +0.66% respectively.

On an RTX 3060 Ti, a live 1920x1080 bokeh test delivered 59.993 fps over 600 measured frames
after 30 warm-up frames, with no reported dropped frames and 8.927 ms mean GPU compute.
The change needs about 15.82 MiB of additional GPU history memory at 1080p; performance on
other hardware depends on its memory bandwidth and processing capacity.

Existing camera settings and calibration are preserved. No new camera firmware is required.
Windows, Linux and macOS installers remain available; the macOS firmware loader itself is unchanged.

# Version 1.2.9 — 14 October 2026

Adds native macOS installer checks on Apple Silicon and Intel, and observable Windows video
timing through `ps5cam-ctl latency`. Picture settings and calibration are preserved on upgrade.
This release does not add a 1080p30 mode or change the video-quality algorithms.

The macOS installer uses binary-only dependencies with exact versions and SHA-256 hashes,
including the complete Python 3.9 dependency graph. Both native CI jobs install the assembled
ZIP, check the libusb architecture and launchd service, and uninstall it. Firmware fixtures
are synthetic; Sony's firmware is not included in the release.

Windows Device MFT keeps the newest undelivered frame instead of a three-frame FIFO. Replaced
frames are counted and marked discontinuous. Device timestamps and timing metadata follow the
actual image returned by the one-frame GPU readback pipeline, including after flush/recovery.

Close other camera applications and measure 360 frames after 30 warm-up frames:

```powershell
& "$env:ProgramFiles\PS5Camera\ps5cam-ctl.exe" latency 360 0 latency.csv
```

Use `360 40 slow-consumer.csv` to simulate a slow application. Reports contain mean, p50, p95,
maximum and coverage for available metrics; the CSV contains timings and counters, without images.
Unavailable stages remain explicitly unavailable. The measurement ends at the local Media
Foundation reader; preview/display, encoding and network latency require separate measurements.

In short 1080p60 bokeh tests on an RTX 3060 Ti / Ryzen 5 5600, the local 1.2.9 candidate delivered
59.83 fps with a mean capture-source-to-reader time of 34.70 ms (1.2.8: 34.12 ms). A 40 ms pause
between reads produced about 109 ms in both versions. The new telemetry located 75.55 ms of
that delay **after the driver had delivered the sample**, while the driver's ready queue averaged
0.029 ms and GPU compute 6.54 ms. The newest-frame policy is covered by a production Device MFT
regression; this reader test did not demonstrate lower total latency. The candidate test also ran
alongside Sandbox, so the small difference between the short series is not an isolated benchmark.

# Version 1.2.8 — 13 October 2026

Improves preservation of weak moving details during denoising, makes the subject contour in
depth-based background blur slightly more tolerant, and stabilizes the depth of a stationary
background. These three improvements are enabled by default on Windows and Linux.

The denoise, sharpening, exposure, calibration and camera-mode settings are preserved during
an upgrade. This release does not add a 1080p30 mode.

To return to the previous processing, run the following from an elevated Windows terminal:

```powershell
& "$env:ProgramFiles\PS5Camera\ps5cam-ctl.exe" set quality 0
```

Use `set quality 1` to enable the improvements again. On Linux, set `quality = 0` or
`quality = 1` in `/etc/ps5cam/bokeh.conf`; the service reloads it automatically.

The changes passed GPU tests for correlated noise, detail retention and large foreground motion,
and comparisons on five recorded camera scenes. In those recordings, mean background-depth
variation fell by 13.5% and blur inside the subject-edge evaluation band fell by 1.9%. These are
measurements of that corpus, not a guarantee for every camera, light or subject. Restoring detail
can slightly increase brightness noise; every measured scene remained within the 5% regression
limit.

Stereo-noise balancing, adaptive texture rejection and diagonal SGM remain disabled because
their recorded-scene results were insufficient for release.
