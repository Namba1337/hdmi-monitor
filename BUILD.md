# Building HDMI Monitor for Windows x86

## Toolchain

The v1.4.3 release was built with Visual Studio 2022 Build Tools 17.14, MSVC v143 x86/x64 **14.44.35207** and Windows SDK **10.0.26100.0**. In Visual Studio Installer, select Desktop development with C++ and include those components. The SDK supplies RC and FXC. End users only need the release EXE and Windows multimedia components.

## Release build

Run these commands in PowerShell from the repository root.

```powershell
.\build.cmd
if ($LASTEXITCODE) { throw 'Build failed' }
Get-FileHash .\release\HDMIMonitor.exe -Algorithm SHA256
```

The script finds VS 2022 with vswhere, selects the x86 toolchain and SDK, compiles the shaders into headers and embeds the icon and version resource. It uses C++17, /O2, /MT, /W4, /WX, /MACHINE:X86 and /Brepro. Intermediate files go in `build\`. Use matching tool versions for binary comparisons.

The **v1.4.3** executable is 239,616 bytes. Its SHA-256 is `F4F5A19DA27A4170BCF320FBA5B3BAA6F9C1D87396AC5FC3E5275217D3517056`.

## Automated checks

Use an interactive Windows desktop. Build the release first.

```powershell
.\build.cmd test
if ($LASTEXITCODE) { throw 'Native tests failed' }
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\tests\smoke.ps1
if ($LASTEXITCODE) { throw 'Smoke test failed' }
```

The native tests enumerate devices without opening a camera or microphone. They check USB audio pairing by reading endpoint properties, reject a missing device, and simulate packet overflow, silence, output loss and device notifications. For an optional test of the default Windows output, set `$env:HDMI_TEST_SPEAKERS='1'` before the native test. It plays silence at 44.1 kHz mono and 48 kHz stereo without changing volume or mute.

Video tests check mode selection, INI compatibility, six pixel formats, short buffers, padded NV12 with last-byte UV validation, zero-copy DXGI `NV12` cropping (`1920 × 1088` → `1920 × 1080`, `ArraySize=2`, all three filters, CPU `bufH` fallback) and simulated device loss. Direct3D readback checks a one-pixel perimeter, an orientation marker and a square, then verifies the return to full frame.

The 1.4.1 tests check audio toggling without a video restart, saved preferences, legacy INI files, and the 96 to 48 kHz mono conversion. Synthetic signals exercise selected tones through 20 kHz, alias rejection from 28 kHz up, odd packet boundaries and the transition to silence. The optional speaker test also sends a 96 kHz mono silent stream. Confirm the result on the actual device separately.

Synthetic NV12 tests cover 1920 × 1200 and 1200 × 1920 outputs with direct 1680 × 1050 and 1050 × 1680 frames, padded 1920 × 1080 and 1080 × 1920 frames, and both rotation corrections. The tests leave the physical monitor orientation unchanged.

The text fixture simulates a 1080 × 1728 source in a 1920 × 1080 NV12 frame, both upright and sideways. It exercises Original, Text and Sharp on the same frame and checks that switching back restores the original pixels. It skips GPU-only diagnostics on WARP. Additional tests cover old INI files, invalid filter values and temporary fallback on non-NV12 output.

The smoke script runs copies of the release with fresh settings, saved settings, legacy `View=2` and a missing device. It checks F5, F11, 1/2/3, T, Z, Esc, saved filter and view selection, and clean exit. Window captures remain in `build\`.

## Optional MJPEG test

FFmpeg is only needed to generate the test file. The second test argument is relative to `build\`.

```powershell
ffmpeg -hide_banner -loglevel error -y -f lavfi -i "color=red:size=320x240:rate=30" -frames:v 120 -c:v mjpeg -pix_fmt yuvj422p build/red.avi
.\build.cmd test red.avi
```

This checks system decoding, frame dropping during a consumer pause, end of stream and 20 asynchronous start/stop cycles.

## Hardware checks

For 1.4.0, use an HDMI source with a visible and audible sync cue. Compare sync on startup and after 15 minutes. Check app volume and mute in Windows Volume Mixer, change the default playback device, then stop and resume the preview. Disable only the card's recording endpoint and confirm video continues. Re-enable the endpoint and check audio recovery. Unplug and reconnect the whole USB card and verify both streams resume without duplicate sound. Check CPU and memory on the Lenovo under the same settings as 1.3.0.

On the target laptop, check all four desktop edges, the taskbar and round icons in both orientations. Press Z twice. Compare terminal text with keys 1, 2 and 3, then restart the app to verify that both view and filter persist. Test USB reconnection and compare latency and resource usage separately on the actual hardware. The [README](README.md#testing-and-latency) records the scope of owner acceptance.

Microsoft references cover [asynchronous reading](https://learn.microsoft.com/windows/win32/medfound/using-the-source-reader-in-asynchronous-mode), [MF_LOW_LATENCY](https://learn.microsoft.com/windows/win32/medfound/mf-low-latency) and [native format selection](https://learn.microsoft.com/windows/win32/api/mfreadwrite/nf-mfreadwrite-imfsourcereaderex-setnativemediatype).
