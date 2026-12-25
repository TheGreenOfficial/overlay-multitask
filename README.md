# Video Overlay

Watch a video on top of your game on a single screen. A tiny Windows tool that makes any window always-on-top, see-through and click-through.

## Use
1. Run your game in windowed or borderless mode (exclusive fullscreen hides overlays).
2. Run `overlay.exe`, click **Refresh list** and pick your video window.
3. Set the opacity and click **Start overlay**.

**Draw area (crop):** drag a box over the video to show only that part. Esc cancels. Draw again after moving to another layout or resizing the video window.

Closing the window hides it to the system tray. Click the tray icon to reopen it, or right-click for **Stop overlay** and **Exit**.

## Build
With MinGW-w64:

    gcc -O2 overlay.c -o overlay.exe -municode -mwindows -static -s -ldwmapi

## Notes
- Crop mode copies the video window, so keep it open (not minimized). If the copy freezes when the game covers it, set `widget.windows.window_occlusion_tracking.enabled` to `false` in Firefox `about:config` and restart Firefox.
- If the game or video runs as administrator, run this as administrator too.
- Black video in Firefox? Turn off hardware acceleration.
- Some anti-cheat systems dislike overlays. Use at your own risk.
- If the app is force-killed, restart the video app to reset its window.

## License
MIT
