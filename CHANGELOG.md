# Changelog

## 1.4.3

- Enabled hardware M-JPEG decoding via `IMFDXGIDeviceManager` and `MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS` when a hardware M-JPEG decoder MFT is available (for example Intel Hardware M-JPEG Decoder MFT). Matching `NV12` selections transparently use the native `MJPG` stream while keeping the saved INI value compatible with 1.4.1, and fall back to the standard path if hardware decode fails.
- Added zero-copy GPU `CopySubresourceRegion` into a `DXGI_FORMAT_NV12` texture sampled via `R8_UNORM` and `R8G8_UNORM` SRVs, preserving Original, Text and Sharp filters with no CPU round-trip. Falls back cleanly to CPU upload when needed.
- Cropped 16-pixel macroblock padding added by hardware decoders (e.g. `1920 × 1088` → `1920 × 1080`) without `MF_MT_MINIMUM_DISPLAY_APERTURE`, preserved native `full/bt709` color tags when omitted on media-type change, and accounted for physical `bufH` in the CPU UV-offset fallback.
- Used `UpdateSubresource` for hardware-D3D11 NV12 uploads (carried over from the unpublished 1.4.2 latency experiment) and validated the last UV row before replacing either plane.
- Added an `HW` prefix to the windowed fps indicator while zero-copy DXGI frames are active.

## 1.4.1

- Added a touch-friendly audio toggle and the A shortcut. The viewer remembers the choice and closes both audio streams when disabled. Video continues in the same session.
- Added a low-pass filter and 2:1 conversion for 96 kHz mono float capture with 48 kHz mono or stereo playback. Other formats keep Windows conversion.
- Copy tightly packed video planes in one operation. Skip the black clear when the image fills the entire target.

## 1.4.0

- Added automatic audio preview for USB cards with a matching Windows audio input. Playback follows the default output and uses the Windows volume mixer.
- Audio retries independently when a device is unavailable. Video continues without audio. No new controls or INI settings are required.

## 1.3.0

- Added the three filters from the owner-tested experimental build. Press 1 for Original, 2 for Text or 3 for Sharp. T switches between Original and Text.
- Saved the preferred filter in `HDMIMonitor.ini`. Upgrades from v1.2.0 keep their existing settings and start with Original.
- Preserved the filter preference during temporary fallback to Original when NV12 or hardware rendering is unavailable.
- For terminal text, the owner preferred Sharp with a 1080 × 1728 source and 1920 × 1080 NV12 capture on the Lenovo Miix 320.

## 1.2.0

- Desktop mode follows the Windows display orientation and uses 16:10 in landscape or 10:16 in portrait.
- Press R to correct a sideways portrait signal. The viewer remembers the correction.
- Z now toggles only full frame and desktop. The previous fixed crop could cut off desktop edges. Old INI files selecting it now open in desktop mode.
- The owner confirmed manual acceptance on a Lenovo Miix 320 in both orientations.

## 1.1.0

- Added desktop scaling, a fixed center crop, the Z shortcut and saved view selection.

## 1.0.0

- Added portable Windows x86 video preview, device and format selection, full screen, saved settings and USB disconnect handling.
