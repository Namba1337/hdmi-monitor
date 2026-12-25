# HDMI Monitor

Turn a Windows laptop or tablet into a display for another computer using a USB HDMI capture card. HDMI Monitor is a portable viewer for Windows 10 x86. It runs offline and needs no installer.

**[Download HDMI Monitor 1.4.3 for Windows x86](https://github.com/Namba1337/hdmi-monitor/releases/download/v1.4.3/HDMIMonitor.exe)** · [Release notes](https://github.com/Namba1337/hdmi-monitor/releases/tag/v1.4.3) · [Build from source](BUILD.md)

## Quick start

1. Save `HDMIMonitor.exe` in a writable folder. The **user interface is in Russian**. The shortcuts below work without navigating the menus.
2. Connect the source's HDMI output to the capture card, then plug the card into the laptop's USB port. Close any other app using the card.
3. Press **D** and select the capture card. The preview starts automatically.
4. Press **M** to select a resolution, frame rate and pixel format reported by the driver. Try **1920 × 1080 NV12** if available. If the device struggles, try 1280 × 720 at 30 fps.
5. Press **F11** for full screen. If a centered 16:10 desktop has black borders, press **Z**.

The viewer requires a capture device accessible through Windows Media Foundation and Direct3D 11. Windows 10 N may need the Media Feature Pack.

## Audio preview

Select HDMI as the audio output on the source computer. Starting the preview plays the card's audio through the default Windows output on the viewing laptop. Use **Windows Volume Mixer → HDMI Monitor** for volume and mute. Space stops both streams. No audio files are saved.

In the 1.4.1 preview, tap **Звук** or press **A** to stop or restart audio while video continues. Double-tap the picture to leave full screen and reach the toolbar. **Звук выкл** releases both audio streams. **Звук вкл** enables audio, and **Звук …** means playback has not started yet. Windows may show the microphone indicator while the USB audio input is open.

The viewer matches the selected USB video device to an active audio input in the same Windows device container. It never falls back to the default microphone. If you select a USB webcam with its own microphone, that microphone can be the matching input. Use headphones to avoid feedback.

If the input is missing, disabled or reported separately by the driver, video continues silently. Check the card under Windows recording devices and check microphone access for desktop apps. The viewer retries automatically. If Windows assigns a different video device identifier after reconnection, select the card again with **D**.

## Recommended settings for text

For small terminal text on a Lenovo Miix 320, start with a **1080 × 1728 source desktop**, **1920 × 1080 NV12 capture** and a **1200 × 1920 portrait display**. Use **F11**, select **10:16** with **Z**, then press **3** for **Sharp**. This combination gave the owner the best readability during manual testing of the experimental build. If the desktop arrives sideways, use **R**.

Use the number keys on the viewing laptop or the third toolbar menu to compare filters. The window title shows the active filter. Switching filters keeps the same capture session, aspect ratio and rotation.

| Key | Filter | When to use it |
| --- | --- | --- |
| 1 | Original | The v1.2.0 rendering path. Start here for video. |
| 2 | Text | Narrows the brightness transition around strokes during scaling. Try this if Sharp shows halos. |
| 3 | Sharp | Increases local brightness contrast with a bounded adjustment. Try this first for terminal text. |

Text and Sharp run in a single GPU pass on NV12 frames. They keep the original color conversion. If the output format or GPU cannot support them, the viewer temporarily uses Original. The preferred filter returns when hardware NV12 rendering is available again.

## Display modes

**Full frame** shows the entire capture, including any padding. **Desktop** scales the centered desktop proportionally. It assumes that the desktop fills the width or height of the captured frame. If content is off-center or an edge is missing, press **Z** to return to full frame.

The app uses the orientation of the Windows display containing the window. Resizing the window does not change the selected orientation. A window with a different aspect ratio may still have black bars.

| Display orientation | Lenovo display | Source desktop | Desktop mode |
| --- | --- | --- | --- |
| Landscape | 1920 × 1200 | 1680 × 1050 | 16:10 |
| Portrait | 1200 × 1920 | 1080 × 1728 for text, or 1050 × 1680 | 10:16 |

If the capture card delivers the portrait desktop sideways, press **R** in 10:16 mode. Repeated presses cycle through 90° clockwise, 90° counterclockwise and the original orientation. The app remembers the correction separately.

## Controls

| Key or gesture | Action |
| --- | --- |
| D / M | Select a capture device / video format |
| 1 / 2 / 3 | Original / Text / Sharp |
| T | Switch between Original and Text. From Sharp, return to Original. |
| Z | Toggle full frame and desktop without restarting capture |
| R | Correct sideways video in portrait desktop mode |
| Space | Stop or start the preview |
| A / Звук (1.4.1) | Toggle audio capture and playback independently of video |
| F5 | Refresh devices and restart active capture |
| F11 / double-click | Toggle full screen |
| Esc / right-click in full screen | Return to the window |
| Tab / Enter | Focus / activate a control |

## Settings and troubleshooting

- Settings are stored in `HDMIMonitor.ini` beside the executable. Closing the app during preview enables automatic reopening of that device. Stop the preview first to disable this. To reset settings, close the app and delete the INI.
- To upgrade from v1.2.0 or v1.3.0, close the viewer and replace only `HDMIMonitor.exe`. Keep `HDMIMonitor.ini` to retain your settings. Audio starts automatically with the preview when a matching input is available.
- The app saves the selected filter in the INI's `[Video]` section as `Filter=1`, `2` or `3`. Missing or invalid values default to Original. The retired `View=2` maps to desktop mode. Missing or unknown view values select full frame.
- In 1.4.1, the `[Audio]` section stores `Enabled=0` for off and `Enabled=1` for on. Existing settings without this key keep audio enabled. The setting applies to all selected devices and survives a restart or USB reconnection.
- When the USB device disappears, the viewer clears the preview and waits for the same device identifier. If needed, press F5 or select the card again. Disconnecting only the HDMI cable may leave the card sending black frames.
- If access is denied, check Windows camera permissions for desktop apps. The CPU indicator means Direct3D is using the WARP software renderer.

## Testing and latency

The owner confirmed v1.2.0 in both orientations on a Lenovo Miix 320 and subsequently accepted the experimental filters, the v1.4.0 audio preview and the v1.4.3 hardware M-JPEG decode path. The [automated checks](BUILD.md#automated-checks) cover rendering, zero-copy DXGI NV12 cropping (`1920 × 1088` → `1920 × 1080`), filter selection, settings compatibility and audio handling.

On the owner's Lenovo Miix 320 (Intel Atom x5-Z8350, MS2109 USB 2.0 capture card, `1920 × 1080` at 30 fps, `Sharp`), software `FrameServer` decoding consumed ~18.5–24.2% CPU across 4 cores and could queue up to ~217–221 ms when falling below 30 fps. With `Intel Hardware M-JPEG Decoder MFT` enabled in 1.4.3, `FrameServer` CPU dropped to ~3.9% (`WS` 8 MB, `HW 30 fps`) and the driver-to-callback interval dropped to ~41 ms (measured in the diagnostic probe). These numbers are specific to that tablet and capture card.

The asynchronous Media Foundation reader keeps only the latest pending frame. Direct3D 11 handles scaling, color conversion and zero-copy `NV12` sampling when a hardware M-JPEG decoder is active (`HW` beside the windowed fps counter). The fps indicator counts successful presentation calls. Actual delay also depends on the source, capture hardware, driver and display.

To compare viewers, run them one at a time with the same input. Show a millisecond timer on the source and photograph both screens together. Compare several readings at startup and again after 10–15 minutes. Check CPU and memory in Task Manager.

[Build and tests](BUILD.md) · [Changelog](CHANGELOG.md) · [MIT license](LICENSE)
