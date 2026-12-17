<div align="center">

<img src="docs/assets/og.png" width="760" alt="PS5 HD Camera for PC · 1080p60">

[![Build](https://github.com/KROU4/PS5CameraDriver/actions/workflows/build.yml/badge.svg)](https://github.com/KROU4/PS5CameraDriver/actions/workflows/build.yml)
[![Release](https://img.shields.io/github/v/release/KROU4/PS5CameraDriver?color=555)](https://github.com/KROU4/PS5CameraDriver/releases/latest)
[![Release asset downloads](https://img.shields.io/github/downloads/KROU4/PS5CameraDriver/total?color=555)](https://github.com/KROU4/PS5CameraDriver/releases)
[![GitHub stars](https://img.shields.io/github/stars/KROU4/PS5CameraDriver?color=555)](https://github.com/KROU4/PS5CameraDriver)

[Website](https://krou4.github.io/PS5CameraDriver/) · [Install](#install) · [Performance](#performance) · [How it works](#how-it-works-windows) · [Русский](README.ru.md)

</div>

A webcam driver for the PlayStation 5 HD Camera (CFI-ZEY1) on Windows 11, Linux and macOS.
Windows 11 also offers background blur based on depth from the two camera sensors.

## Install

Plug the camera directly into a **USB 3** port. On USB 2.0 the camera is limited to 640×400.

| System | Download | What to do |
|---|---|---|
| Windows 11 | [English MSI](https://github.com/KROU4/PS5CameraDriver/releases/latest/download/PS5CameraDriver.msi) · [Russian MSI](https://github.com/KROU4/PS5CameraDriver/releases/latest/download/PS5CameraDriver-ru.msi) · [ZIP](https://github.com/KROU4/PS5CameraDriver/releases/latest/download/PS5CameraDriver.zip) | Run the MSI with administrator rights, or extract the ZIP and run `Install.cmd`. Select **PS5 Camera** in your app. |
| Linux | [ZIP](https://github.com/KROU4/PS5CameraDriver/releases/latest/download/PS5CameraDriver-linux.zip) | On a system with systemd and udev, extract the ZIP and run `sudo bash install.sh`. Select **USB Camera-OV580**, or **PS5 Camera** if you enabled bokeh. |
| macOS | [ZIP](https://github.com/KROU4/PS5CameraDriver/releases/latest/download/PS5CameraDriver-macos.zip) | Install the Command Line Tools with `xcode-select --install`, then extract the ZIP and run `sudo bash install.sh`. Select **USB Camera-OV580**. |

[SHA-256 checksums](https://github.com/KROU4/PS5CameraDriver/releases/latest/download/SHA256SUMS) · [Release notes and all files](https://github.com/KROU4/PS5CameraDriver/releases/latest) · [Code signing policy](#code-signing-policy)

On Windows, you can also run `winget install --id KROU4.PS5CameraDriver --exact`. The WinGet catalog
can lag behind. Get the latest MSI from [GitHub Releases](https://github.com/KROU4/PS5CameraDriver/releases/latest).

The installer needs Sony's original [firmware](#firmware), either downloaded or supplied locally.
The public Windows packages are currently unsigned, so SmartScreen may show an unknown publisher warning.

**Black picture?** Close other camera apps, unplug the camera and reconnect it directly to a USB 3
port on the computer. On a desktop, try a rear port. If the picture stays black, check the
troubleshooting guide for [Windows](installer/README.txt), [Linux](installer/linux/README.txt) or
[macOS](installer/macos/README.txt).

If the driver got your camera working, please [give the project a star on GitHub](https://github.com/KROU4/PS5CameraDriver).

## Camera modes and settings

- **Windows 11:** native 1920x1080 at 60 fps in applications that support the mode (720p and 30 fps
  are also available), plus **bokeh** based on depth from the camera's two sensors.
  The GPU computes depth with a stereo algorithm (census + SGM) in Direct3D 11 shaders.
  The camera shows up as "PS5 Camera", with no separate
  virtual camera, and the bokeh is switched like Windows' own camera effects: Settings →
  Cameras → Background effects (portrait blur is light by default, standard blur stronger), and the same
  page's brightness, contrast, saturation and sharpness act on the driver's picture. The blur uses
  the subject's depth to preserve detail around the head, and exposure is metered on the subject.
  Edge quality depends on the depth estimate. Motion-compensated noise reduction and automatic
  anti-flicker help in dim rooms.
- **Linux:** native 1920x1080 at 30 and 60 fps, and (experimental, x86_64) depth-based bokeh computed
  on the GPU through Vulkan: a daemon reads the camera and feeds a v4l2loopback camera "PS5 Camera".
- **macOS:** the camera without bokeh, native 1920x1080 at 30 and 60 fps.

On Windows, bokeh is on after the first installation. Switch it in Settings → Bluetooth & devices → Cameras →
PS5 Camera → Camera effects. Unattended installation:
`msiexec /i PS5CameraDriver.msi /qn BOKEH=on` (use `BOKEH=off` to start with a plain camera).

On Linux, use `sudo bash install.sh --bokeh on` to enable bokeh (x86_64, Vulkan 1.1 and v4l2loopback)
or `sudo bash install.sh --bokeh off` for the plain camera.

To uninstall on Windows, open Settings → Apps → Installed apps or run `Uninstall.cmd` if you used the
ZIP. On Linux and macOS, run `uninstall.sh` from the install folder, which the installer prints at the end.

## Performance

Measured on Windows 11 with an RTX 3060 Ti and Ryzen 5 5600, using the live camera at
1920×1080 at 60 fps. The installed Device MFT was 1.2.10, and `ps5cam-ctl latency 1200 0`
was run from build 1.2.13. Each run measured 1,200 frames after 30 warm-up frames and
recorded 0 sequence gaps.

| Mode | Date | Measured fps | Mean source to reader | Mean GPU time per frame | Share of 60 fps frame budget |
|---|---|---:|---:|---:|---:|
| Bokeh (mode 0) | 12 Dec 2026 | 59.95 | 34.25 ms | 7.20 ms | 43.2% |
| Second sensor without bokeh (mode 2) | 17 Dec 2026 | 59.95 | 33.85 ms | 1.29 ms | 7.8% |

Source-to-reader latency starts at the capture source's device timestamp and ends at the local
Media Foundation reader. It excludes preview rendering, display, encoding, and network latency.
The last column divides the unrounded mean GPU time by the 16.67 ms available per frame at 60 fps.

<details>
<summary>Earlier measurements on the same hardware</summary>

| Setup and mode | Processing time per frame | Video memory | CPU |
|---|---:|---:|---:|
| Windows, live 1080p60, primary sensor without effects | 2.6–2.9 ms | ~60 MB | ~9% of one core |
| Windows, live 1080p60, bokeh | | ~100–130 MB | ~12% of one core |
| Windows, recorded frames at 60 fps, bokeh at 1280×720 | 8.1 ms | ~120 MB | |
| Windows, recorded frames at 60 fps, bokeh with depth camera | 9.9 ms | ~160 MB | |
| Linux (Vulkan), without effects | 3.0 ms | | |
| Linux (Vulkan), bokeh | 9.2 ms | | |
| Windows software rendering, without effects | 165 ms | | |
| Windows software rendering, bokeh | 550 ms | | |

Live CPU usage was measured in Windows Camera Frame Server. The software renderer ran on the
six-core CPU. The other processing times are GPU timings.

</details>

The Windows driver needs Direct3D 11. Bokeh on Linux needs Vulkan 1.1. Integrated graphics with
the required API can run the driver.
If you try other hardware, share the frame rate and GPU time
from `ps5cam-ctl status` in [Discussions](https://github.com/KROU4/PS5CameraDriver/discussions).

### Check a Windows installation

In PowerShell, check the installed versions, service and camera connection without opening the
camera. For a live check, close other camera apps and omit `--no-capture`. The test opens the
camera briefly and reports frame timing and dark frames. The diagnostic tool saves no video.
Opening the stream can update the driver's usual logs, status and calibration.

```powershell
$ctl = "$env:ProgramFiles\PS5Camera\ps5cam-ctl.exe"
& $ctl doctor --no-capture
```

Exit code 2 flags an installation, service or device issue, even if the video test succeeds.
Code 3 indicates a capture error or timeout. Code 4 means most samples were nearly black.
Use `& $ctl doctor --help` for all exit codes.

By default, the driver offers 1080p60. If an app requires 720p or 30 fps, close all camera apps
and run `& $ctl set fullhdonly 0`. Use `& $ctl set fullhdonly 1` to restore the default.

### OBS and FFmpeg on Windows

These steps and the `dshow-rate` command use the default **PS5 Camera** device (Device MFT).
The optional `-VirtualCamera` installation exposes a separate device.

In OBS Studio, use **Video Capture Device → PS5 Camera**. With the canvas set to 60 fps,
**Match Output FPS** works for NV12 and YUY2.

For 1080p60, let FFmpeg choose the frame rate. Some versions reject `-framerate 60` because
Windows and FFmpeg round the same frame interval differently. If you need to specify a rate,
use the value reported by the driver tool. This PowerShell example checks 120 frames without
writing a file.

```powershell
$ctl = "$env:ProgramFiles\PS5Camera\ps5cam-ctl.exe"
$fps = & $ctl dshow-rate 60 nv12
if ($LASTEXITCODE -eq 0) {
    ffmpeg -f dshow -pixel_format nv12 -video_size 1920x1080 -framerate $fps -i "video=PS5 Camera" -frames:v 120 -f null -
}
```

For YUY2 use `dshow-rate 60 yuy2` and FFmpeg's `-pixel_format yuyv422`.

### Measuring video latency on Windows

From version 1.2.9, close other camera applications and run:

```powershell
& "$env:ProgramFiles\PS5Camera\ps5cam-ctl.exe" latency 360 0 latency.csv
```

This opens the physical camera at 1080p60 using the current picture settings, warms up for 30
frames, then measures 360 frames. The CSV contains timings and counters, not camera images.
The report gives mean, p50, p95 and maximum values for each available stage. Run the same command
with `360 40 slow-consumer.csv` to simulate an application taking 40 ms between reads.

`device -> reader` uses the capture source's device timestamp;
`driver -> reader` starts when the frame enters our processing. The processing span includes
the GPU pipeline's one-frame readback delay; GPU compute time is reported separately. Output
queue and delivery-to-reader times show where completed frames wait. Device MFT keeps the newest
undelivered frame and reports replacements instead of retaining three ready frames.
`reported dropped frames` counts replacements reported by that ready queue. Starting with 1.2.12,
`sequence gaps` counts missing `sequence` values between comparable adjacent frames received by the
reader. This can reveal omissions elsewhere in delivery even when the queue counter is zero.
`pairs=x/y` shows how many of the measured adjacent pairs had usable, increasing sequence numbers.
The result is `unavailable` when no pair is comparable. The CSV format stays the same.

Missing timestamps are reported as `unavailable`, not zero. Camera/Frame Server paths can omit
sample attributes. These measurements stop at the local Media Foundation reader; they do not
measure sensor exposure, an application's preview/display, encoding, or network latency. The
GPU performance table above is also separate from total video latency.

## Firmware

The camera needs firmware every time it is plugged in; the driver's service uploads it. Sony's
firmware is not part of the project: the installer downloads the original image (PS5 system
software 21.01-03.20.00.04) from public copies, checks its SHA-256 and applies the driver's
changes — 90 bytes from [firmware/ps5cam-firmware.json](firmware/ps5cam-firmware.json). On
Windows an installation without internet access still completes, and the service builds the
firmware when the camera is plugged in and the computer is online. Offline, put the original next to
the installer as `sony-firmware.bin` or pass it with `SONYFIRMWARE=` (MSI), `-Original`
(`Install.cmd`) or `--original` (Linux, macOS).

What the patch changes:
- 1920x1080 from one sensor at 60 fps (Sony limits 1080p to 30 fps);
- a 1080p60 bokeh mode: the full frame of the main sensor plus a 960x540 copy of the second one,
  downscaled in hardware by the camera's bridge chip. Two full 1080p60 streams do not fit the
  camera's USB bandwidth (about 393 MB/s available, 498 needed); this mode takes about 320 MB/s;
- automatic exposure by default.

## How it works (Windows)

```mermaid
flowchart TB
    boot["USB 05A9:0580 — camera boot loader<br/>(built-in WinUSB)"] -->|"the ps5cam-svc service uploads the firmware"| uvc
    uvc["USB 05A9:058C — UVC camera<br/>(standard Windows driver)"] --> fs
    subgraph fs["Windows Camera Frame Server"]
        dmft["ps5cam-dmft.dll — the camera's Device MFT"]
        gpu["Direct3D 11: motion-compensated noise reduction · census → SGM → drop unreliable matches<br/>→ fill holes → temporal filter → guided filter → subject silhouette → autofocus → bokeh<br/>→ auto brightness metered on the subject"]
        dmft --> gpu
    end
    fs --> apps["“PS5 Camera” in Media Foundation, WinRT and DirectShow"]
```

A Device MFT is the standard Windows way to add frame processing to a camera: the code runs in
user mode inside Frame Server, so no kernel driver and no driver signature are needed. The
previous variant with a separate virtual camera is still available: `Install.cmd -VirtualCamera`.

| Component | Purpose |
|---|---|
| [src/service](src/service) | service: uploads the firmware, attaches the effect to the camera on every plug-in |
| [src/dmft](src/dmft) | Device MFT: the effect inside the camera |
| [src/vcam](src/vcam) | virtual camera (`-VirtualCamera` variant) |
| [src/core](src/core) | GPU pipeline on Direct3D 11 (Windows) or Vulkan (Linux), shaders in [src/core/shaders](src/core/shaders) |
| [src/linux](src/linux) | `ps5cam-bokehd`: bokeh on Linux (V4L2 capture → Vulkan → v4l2loopback) |
| [src/ctl](src/ctl) | `ps5cam-ctl`: settings (`set mode 0` — bokeh, `set mode 1` — none), registration |
| [src/tray](src/tray) | tray icon for development (`Install.cmd -Tray`) |
| [installer](installer) | installers: MSI ([installer/msi](installer/msi)) and ZIP for Windows, Linux, macOS; winget manifests ([installer/winget](installer/winget)) |

**Boot-mode driver.** It is Windows' built-in WinUSB; there is no own kernel code. Windows only
accepts a driver package that is signed, so the installer creates a certificate on this computer,
signs the package catalog with it, adds the certificate to the trusted stores and deletes the
private key right away: nothing else can ever be signed with it. Test mode is not needed.
Uninstalling the driver removes the certificate too.

## Building from source

Requires Windows 11, Visual Studio 2022 Build Tools (C++) and Windows SDK 10.0.26100.

```powershell
.\build.ps1      # build\Release
.\package.ps1    # dist\: packages for Windows (ZIP, and MSI with WiX), Linux and macOS
```

The MSI packages need the WiX Toolset 5 .NET tool: `dotnet tool install --global wix --version 5.0.2`.

Linux (the bokeh daemon; Ubuntu 22.04 or newer): CMake 3.25+, Ninja, `libvulkan-dev` and `dxc` from
the [DirectXShaderCompiler releases](https://github.com/microsoft/DirectXShaderCompiler/releases)
(it compiles the same HLSL shaders to SPIR-V):

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build
```

[GitHub Actions](.github/workflows/build.yml) builds the same packages on every commit and
publishes them as a release for `v*` tags.

## Limitations

- An app that opens the camera exclusively can block other apps from accessing it.
- The camera measures depth from about half a metre: anything closer is blurred unevenly.
- Bokeh on Linux is experimental: the Vulkan pipeline gives the same picture as Windows on the
  same GPU (checked frame by frame), but it has seen little use with the camera on Linux yet.
- No bokeh on macOS: it would need a camera system extension, which macOS only runs with an Apple
  developer signature.

## Contributing

Bug reports and ideas go to [Issues](https://github.com/KROU4/PS5CameraDriver/issues), questions to
[Discussions](https://github.com/KROU4/PS5CameraDriver/discussions); pull request rules are in
[CONTRIBUTING.md](CONTRIBUTING.md), vulnerabilities — see [SECURITY.md](SECURITY.md).

## Code signing policy

The Windows releases are currently unsigned. The project has no configured
SignPath organization. Download from the project's [GitHub Releases](https://github.com/KROU4/PS5CameraDriver/releases)
and compare the package SHA-256 with that release's `SHA256SUMS`. The checksum verifies file integrity.
Publisher verification requires a signature. The local WinUSB catalog certificate described above
is created during installation for Windows to trust the boot-mode driver package.

If the project is accepted by the [SignPath Foundation](https://signpath.org) and the
[SignPath setup](.signpath/README.md) is complete, GitHub Actions will submit the Windows programs
and PowerShell scripts for each release tag to [SignPath.io](https://about.signpath.io).
[KROU4](https://github.com/KROU4) will approve each signing request manually. CI will verify the
signatures, rebuild the ZIP and use the signed contents to build the MSI packages. Signing the MSI
files themselves requires a separate signing step.

**Privacy.** Camera video is processed locally. The installer and service contact the firmware
mirrors listed in [firmware/ps5cam-firmware.json](firmware/ps5cam-firmware.json) only to fetch Sony's
original image when a local copy is unavailable. The service retries about every 10 minutes while
a connected camera waits for firmware. The project sends no camera footage or usage telemetry.

## License

The code is licensed under the [GNU GPL 3.0](LICENSE): you may use it freely, including at work,
study, modify and redistribute it; software built on it must also be open source under GPL-3.0.

The camera firmware belongs to Sony and is not part of the project. The polynomial approximation of
the Turbo colormap in the debug depth view is © Google LLC, Apache License 2.0.
