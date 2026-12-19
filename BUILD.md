# Building HDMI Monitor for Windows x86

## Toolchain

The v1.2.0 release was built with Visual Studio 2022 Build Tools 17.14, MSVC v143 x86/x64 **14.44.35207** and Windows SDK **10.0.26100.0**. In Visual Studio Installer, select Desktop development with C++ and include those components. The SDK supplies RC and FXC. End users only need the release EXE and Windows multimedia components.

## Release build

Run these commands in PowerShell from the repository root.

```powershell
.\build.cmd
if ($LASTEXITCODE) { throw 'Build failed' }
Get-FileHash .\release\HDMIMonitor.exe -Algorithm SHA256
```

The script finds VS 2022 with vswhere, selects the x86 toolchain and SDK, compiles the shaders into headers and embeds the icon and version resource. It uses C++17, /O2, /MT, /W4, /WX, /MACHINE:X86 and /Brepro. Intermediate files go in `build\`. Use matching tool versions for binary comparisons.

The accepted **v1.2.0** executable is 214,528 bytes. Its SHA-256 is `6AE4C170C7E339FD06991F94EEC6A14889A97A5B9F9FB770201769F7BBA60F2D`.

## Automated checks

Use an interactive Windows desktop. Build the release first.

```powershell
.\build.cmd test
if ($LASTEXITCODE) { throw 'Native tests failed' }
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\tests\smoke.ps1
if ($LASTEXITCODE) { throw 'Smoke test failed' }
```

The native tests enumerate devices without opening a camera. They check mode selection, INI compatibility, six pixel formats, short buffers and simulated device loss. Direct3D readback checks a one-pixel perimeter, an orientation marker and a square, then verifies the return to full frame.

Synthetic NV12 tests cover 1920 × 1200 and 1200 × 1920 outputs with direct 1680 × 1050 and 1050 × 1680 frames, padded 1920 × 1080 and 1080 × 1920 frames, and both rotation corrections. The tests leave the physical monitor orientation unchanged.

The smoke script runs copies of the release with fresh settings, saved settings, legacy `View=2` and a missing device. It checks F5, F11, Z, Esc, saved view selection and clean exit. Window captures remain in `build\`.

## Optional MJPEG test

FFmpeg is only needed to generate the test file. The second test argument is relative to `build\`.

```powershell
ffmpeg -hide_banner -loglevel error -y -f lavfi -i "color=red:size=320x240:rate=30" -frames:v 120 -c:v mjpeg -pix_fmt yuvj422p build/red.avi
.\build.cmd test red.avi
```

This checks system decoding, frame dropping during a consumer pause, end of stream and 20 asynchronous start/stop cycles.

## Hardware checks

On the target laptop, check all four desktop edges, the taskbar and round icons in both orientations. Press Z twice and restart the app to verify that the selected view persists. Test USB reconnection and compare latency and resource usage separately on the actual hardware. The [README](README.md#testing-and-latency) records the scope of owner acceptance.

Microsoft references cover [asynchronous reading](https://learn.microsoft.com/windows/win32/medfound/using-the-source-reader-in-asynchronous-mode), [MF_LOW_LATENCY](https://learn.microsoft.com/windows/win32/medfound/mf-low-latency) and [native format selection](https://learn.microsoft.com/windows/win32/api/mfreadwrite/nf-mfreadwrite-imfsourcereaderex-setnativemediatype).
