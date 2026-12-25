# Overlay Multitask

Do two things on one screen. Float a full app, or a drawn part of it, see-through and click-through over whatever you are doing. Up to 2 overlays. Windows only.

## Use
1. Run `overlay-multitask.exe` and pick an app.
2. Click **Full app**, or **Draw part** and drag a box (Esc cancels).
3. Switch to your game or other app.

- Each overlay has its own opacity. Overlays start locked (click-through). Click **Unlock** to move or resize, then **Lock**.
- Minimizing the source app hides its overlay; restoring it brings the overlay back.
- Moving the source app keeps the same part showing.
- Resizing the source app switches that overlay to the full app.
- Virtual desktops: a source app on another desktop may stop updating. This tool never moves or changes the source app.
- Closing this window hides it to the tray.

## Build (MinGW-w64)
    gcc -O2 overlay.c -o overlay-multitask.exe -municode -mwindows -static -s -ldwmapi

## Notes
- Use windowed or borderless games.
- If Firefox video freezes when covered, set `widget.windows.window_occlusion_tracking.enabled` to `false` in `about:config` and restart.

## License
MIT
