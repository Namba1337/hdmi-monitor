# HDMI Monitor development notes

- Target Windows 10 x86 on a Lenovo Miix 320 with 2 GB of RAM. Keep the executable portable, the CRT statically linked and the viewer usable offline. See [BUILD.md](BUILD.md).
- `src/main.cpp` owns the window, shortcuts, reconnection and preview state. `src/settings.h` stores the INI beside the executable. Only open a selected or saved device using its symbolic link.
- `src/capture.h` uses an asynchronous Media Foundation Source Reader. Keep one read outstanding, one pending sample and one notification. Break the reader/callback reference cycle at shutdown and discard stale session messages.
- `src/video.h` defines formats and geometry. Keep format values in sync with `src/video.hlsl`. `src/render.h` validates row and plane bounds before upload and renders on the window thread.
- Maintain two `View` values for the INI and Z shortcut. Use 0 for full frame and 1 for desktop. Read legacy 2 as 1 and missing or unknown values as 0. Use the monitor orientation for desktop aspect ratio. Apply `PortraitTurn` only in 10:16 mode.
- `region()` selects the centered source area. `fit()` fits it to the window. Update shader constants on view changes while preserving the uploaded frame and capture session. The vertex shader handles rotation.
- Keep filter choice independent of geometry. Store `Filter=1/2/3` for Original, Text and Sharp. Fall back to Original without overwriting the preference when the NV12 shaders in `src/text.hlsl` are unavailable.
- After changes, build Release x86 and run the native tests and `tests/smoke.ps1`. Keep synthetic test results separate from device-specific acceptance and performance measurements. Keep INI files, binaries and test outputs out of source control.
