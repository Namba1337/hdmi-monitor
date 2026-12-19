# HDMI Monitor

Turn a Windows laptop or tablet into a display for another computer using a USB HDMI capture card. HDMI Monitor is a portable, video-only viewer for Windows 10 x86. It runs offline and needs no installer.

**[Download HDMIMonitor.exe for Windows x86](https://github.com/Namba1337/hdmi-monitor/releases/download/v1.2.0/HDMIMonitor.exe)** · [Release notes](https://github.com/Namba1337/hdmi-monitor/releases/tag/v1.2.0) · [Build from source](BUILD.md)

## Quick start

1. Save `HDMIMonitor.exe` in a writable folder. The **user interface is in Russian**. The shortcuts below work without navigating the menus.
2. Connect the source's HDMI output to the capture card, then plug the card into the laptop's USB port. Close any other app using the card.
3. Press **D** and select the capture card. The preview starts automatically.
4. Press **M** to select a resolution, frame rate and pixel format reported by the driver. Try **1920 × 1080 NV12** if available. If the device struggles, try 1280 × 720 at 30 fps.
5. Press **F11** for full screen. If a centered 16:10 desktop has black borders, press **Z**.

The viewer requires a capture device accessible through Windows Media Foundation and Direct3D 11. Windows 10 N may need the Media Feature Pack. Audio playback and recording are outside the scope of this app.

## Display modes

**Full frame** shows the entire capture, including any padding. **Desktop** scales the centered desktop proportionally. It assumes that the desktop fills the width or height of the captured frame. If content is off-center or an edge is missing, press **Z** to return to full frame.

The app uses the orientation of the Windows display containing the window. Resizing the window does not change the selected orientation. A window with a different aspect ratio may still have black bars.

| Display orientation | Lenovo display | Source desktop | Desktop mode |
| --- | --- | --- | --- |
| Landscape | 1920 × 1200 | 1680 × 1050 | 16:10 |
| Portrait | 1200 × 1920 | 1050 × 1680 | 10:16 |

If the capture card delivers the portrait desktop sideways, press **R** in 10:16 mode. Repeated presses cycle through 90° clockwise, 90° counterclockwise and the original orientation. The app remembers the correction separately.

## Controls

| Key or gesture | Action |
| --- | --- |
| D / M | Select a capture device / video format |
| Z | Toggle full frame and desktop without restarting capture |
| R | Correct sideways video in portrait desktop mode |
| Space | Stop or start the preview |
| F5 | Refresh devices and restart active capture |
| F11 / double-click | Toggle full screen |
| Esc / right-click in full screen | Return to the window |
| Tab / Enter | Focus / activate a control |

## Settings and troubleshooting

- Settings are stored in `HDMIMonitor.ini` beside the executable. Closing the app during preview enables automatic reopening of that device. Stop the preview first to disable this. To reset settings, close the app and delete the INI.
- To upgrade, replace just the EXE. Version 1.2.0 preserves `View=0` and `View=1`. The retired `View=2` maps to desktop mode and is saved as `1`. Missing or unknown values select full frame.
- When the USB device disappears, the viewer clears the preview and waits for the same device identifier. If needed, press F5 or select the card again. Disconnecting only the HDMI cable may leave the card sending black frames.
- If access is denied, check Windows camera permissions for desktop apps. The CPU indicator means Direct3D is using the WARP software renderer.

## Testing and latency

The owner manually tested **v1.2.0 on a Lenovo Miix 320** and confirmed that it passed in both landscape and portrait. The owner also found NV12 latency acceptable on this setup. No numerical latency, CPU usage or memory benchmarks were recorded.

The asynchronous Media Foundation reader keeps only the latest pending frame. Direct3D 11 handles scaling and color conversion. The fps indicator counts successful presentation calls. Actual delay also depends on the source, capture hardware, driver and display.

To compare viewers, run them one at a time with the same input. Show a millisecond timer on the source and photograph both screens together. Compare several readings at startup and again after 10–15 minutes. Check CPU and memory in Task Manager.

[Build and tests](BUILD.md) · [Changelog](CHANGELOG.md) · [MIT license](LICENSE)
