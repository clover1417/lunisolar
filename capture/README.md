# Solar Capture

The optional Qt 6 helper keeps raw display access, selection and clipboard ownership outside the Rust command and the viewer. The editor and hook runner start only when requested. Build from the repository root:

```sh
cmake -S capture -B build/capture -DCMAKE_BUILD_TYPE=Release
cmake --build build/capture
ctest --test-dir build/capture --output-on-failure
cmake --install build/capture --prefix "$HOME/.local"
```

Install the Rust `solar` executable in the same bin directory. KWin uses the installed `org.lunarsolar.Solar.Capture.desktop` entry with the matching absolute executable path. Its data directory must be discoverable by the desktop. Staged installs should set the final prefix with CMake and stage with DESTDIR.

Required: C++20, CMake 3.22+, pkg-config, Qt 6.4+ Widgets, DBus, Network and Concurrent. Tests use Qt Test. Optional build integrations: wayland-client + wayland-scanner, xcb + xcb-keysyms, xcb-xfixes. Qt 6 LayerShellQt is looked up when Solar starts, and everything except exact overlay placement works without it. Wayland clipboard handoff uses `wl-copy` when installed. The Qt clipboard fallback depends on compositor focus rules.

## Commands

```sh
solar shot
solar --region
solar --region --edit
solar --window
solar color
solar --serve
solar --setup
```

Plain capture saves an owner-private PNG, prints the path, and hands off the clipboard and notification. A color pick prints `#RRGGBB`. Use `--no-notify` and `--no-copy` independently. The configured notification action can be `open`, `edit`, `reveal`, or an absolute executable path that receives one file argument. Desktop notification servers decide whether actions are available. Click handling stays available for up to 90 seconds or until dismissal. The desktop clipboard owner can stay alive until its selection is replaced.

`--directory DIR` and `--filename PATTERN` choose a directory and a strftime basename. Simultaneous captures receive numeric suffixes. `--output PATH.png` requires a new file. Existing files are preserved. With `--input FILE`, a saved image replaces live capture. `--hook` runs the configured after_capture hook after a successful save. Exit statuses: 0 success, 1 runtime error, 2 invalid arguments, 130 selection cancelled.

## Shortcuts

On GNOME Wayland, install the desktop entries and use `solar --setup` once before enabling a background shortcut. The [GNOME consent test](../docs/portal.md) describes the focused request, saved test image and cancellation behavior. The portal can retain a full-screen image even after a region selection is cancelled.

`--serve` registers X11 passive grabs or requests the desktop GlobalShortcuts portal. The desktop can reserve Print, ask for approval, or assign different keys. No desktop settings are rewritten.

| Input | Action |
|---|---|
| Tap Print | Save the frozen desktop |
| Hold Print | Adjust a region on the frame captured at press time, then Enter |
| Ctrl+Print | Drag a frozen region, release to save and open it in the picture editor |
| Shift+Print | Capture the active window |

For explicit compositor bindings, run `solar --serve --shortcuts manual` once per session and assign these commands:

| Binding | Command |
|---|---|
| Print down (no repeat) | `solar --press` |
| Print up | `solar --release` |
| Ctrl+Print | `solar --press --edit` |
| Shift+Print | `solar --press --window` |

The region editor stays on the frozen frame. Drag inside with Move to reposition or drag handles to resize. Under Hyprland, handles snap to nearby window edges. Contrast edges also work without compositor support. Alt bypasses snapping. P draws, E erases part of a mark, A adds arrows, R draws rectangles, H highlights, T adds text, D redacts, V returns to Move. The eraser preserves the frozen image. Use the side panel for stroke size and color. K opens color and I samples the image. Drag the selection handles to crop. Ctrl+R opens screen recording with the current selection. See the [Solar guide](../docs/solar.md) for live recording controls, voice and camera launchers. Copy or Ctrl+C copies the edited region without saving a file. Clicking Search sends only the edited region to Google Lens in your browser. Ctrl+Z and Ctrl+Shift+Z undo and redo. Enter saves the selected pixels with the marks. Escape cancels. The standalone `--region` command still saves on release. Add `--edit` for the inline workflow. `solar --region --open-editor` provides the Ctrl+Print workflow on desktops with command-only shortcuts. Ctrl+Print uses the service's edit action when the pointer is released. No extra Enter or notification is needed when the editor opens.

The service reads settings at startup. Hold timing defaults to 220 ms. Press starts a readback immediately; release and timer results are retained while a frame is in flight. Only one selection is active at a time. Up to three full-frame encodes can overlap. The endpoint is restricted to the current user and display.

Drag and release to capture. Hold Space during a drag to reposition. Ctrl+A then Enter captures the current output. Esc or right click cancels. In the color picker, click or use arrows and Enter. Shift+arrows move ten pixels.

## Capture paths and limits

The default `--backend auto` prefers X11, KWin ScreenShot2, or Wayland shared-memory capture, then the desktop Screenshot portal. `--backend native` disables the portal fallback; `--backend portal` requests the portal directly. Portal permissions, prompts and cancellation remain under desktop control. A portal may place its own screenshot file on disk. Solar leaves the returned file intact.

On Wayland, direct output capture uses wlr-screencopy or ext-image-copy-capture when exposed. Optional layer shell gives the frozen overlay a dedicated surface. Restricted desktops use fullscreen windows. Mixed-resolution captures use the highest participating pixel density. Single-output selections preserve the output's native pixel scale. `--cursor` is best effort on native backends.

Active window support depends on the desktop. X11 uses the focused window, KWin uses CaptureActiveWindow, Hyprland requires a matching foreign-toplevel identifier and image source, and Sway crops the visible client rectangle from the composited display. Overlapping surfaces can appear in a visible-area crop. The portal fallback needs version 3 with Active Window advertised. Unsupported window requests fail without saving an entire desktop instead.

## Tests

The default tests run on the offscreen Qt platform. They use synthetic images and temporary files. The optional integration suite needs session sockets and dbus-run-session. It supplies a private bus with test portal, hotkey and notification services, and a temporary sibling command.

```sh
cmake -S capture -B build/capture-it -DSOLAR_CAPTURE_DBUS_TESTS=ON
cmake --build build/capture-it
ctest --test-dir build/capture-it --output-on-failure
```

[Desktop configuration examples](examples/README.md) cover Hyprland Lua, legacy Hyprland, Sway, i3, KDE and GNOME.

To test the physical-key paths from a source build, run `python3 capture/tests/x11.py --bin build/capture` from the repository root. The script starts a new authenticated Xvfb server, uses xdotool and PySide6, and tests tap, hold, reverse selection, editor dispatch, active window, cancellation, color and clipboard data. It copies the capture executable to a private directory alongside a recording stub for the editor. The Rust terminal tests use `python3 tests/terminal.py --bin build/bin --drivers tct kitty sixel`, with mpv and ffmpeg on PATH. They report the output protocol that actually emitted data in the pseudo-terminal, including any fallback.

### Shortcut soak test

This test uses the actual Rust CLI, native service and xdotool key events. It creates its own Xauthority cookie, Xvfb session, HOME, settings and output directory. The Sway run nests a Wayland desktop inside Xvfb and uses the sample Sway bindings. It requires the X11 test dependencies above, plus Sway for the second command. From the project root after building the CLI and capture helper:

```sh
python3 -B capture/tests/soak.py --bin build/bin --capture-bin build/capture --cycles 25
python3 -B capture/tests/soak.py --bin build/bin --capture-bin build/capture --cycles 25 --sway
```

Each cycle taps Print, captures the focused window with Shift+Print, holds Print and drags a 200x100 region, then uses Ctrl+Print for a 100x60 reverse drag and again for Escape cancellation. A temporary editor provider records the path. The script checks image dimensions and a fixture pixel, owner and mode 0600 for every PNG, a user-only control socket, cancellation without a new file, and rejection of an explicit output collision. A pre-existing basename forces numeric suffixes. The test rechecks every saved file's digest after the final cycle. Clipboard and notifications are disabled for this soak and exercised separately.

Final isolated Arch Linux runs with Qt 6.12.1:

| Session | Cycles passed | PNGs checked | Editor calls | Cancellations | Overwrite attempts rejected |
|---|---:|---:|---:|---:|---:|
| Xvfb 960x640, X11 listener | 25/25 | 100/100 | 25/25 | 25/25 | 25/25 |
| Sway 900x580 inside Xvfb, manual controls | 25/25 | 100/100 | 25/25 | 25/25 | 25/25 |

The daemon stayed up for each series. Values below come from Linux /proc at the end of each cycle; RSS and its high-water mark are KiB. Endpoint sizes can fall under memory pressure. These samples cover the test duration only.

| Session | RSS cycle 1 | RSS cycle 25 | Peak RSS (VmHWM) | File descriptors cycle 1 / 25 |
|---|---:|---:|---:|---:|
| X11 | 53,500 | 41,336 | 55,484 | 16 / 18 |
| Sway | 76,372 | 60,712 | 84,852 | 21 / 22 |

Earlier runs exposed two failures. On bare X11, activating the selection window removed focus from the fixture, and a subsequent Shift+Print had no active window. The overlay now avoids activation and retries keyboard acquisition until the passive Print grab releases. On Sway, the release command sometimes arrived before press during very short taps. A trace showed release, press, then selection instead of a save. The service now pairs an unmatched manual release with a press inside the configured hold interval. The D-Bus integration suite also exercises the reversed command order. Use `--trace` on the soak script to log the order received by the service.

### Notification and clipboard soak test

The delivery test starts a private session bus and Mako notification daemon in nested Sway. The first command uses Xvfb for capture and the Qt X11 clipboard. The second uses Sway and wl-clipboard. Both need the Sway soak dependencies, Mako with `makoctl list -j`, D-Bus tools and the PySide6 QtDBus module. Build the CLI and capture binary into the same directory.

```sh
python3 -B capture/tests/notify.py --bin build/bin --cycles 25
python3 -B capture/tests/notify.py --bin build/bin --cycles 25 --sway
```

Each cycle triggers one capture from the persistent service and one from a standalone command. The test resets the clipboard with text before each image, checks native resolution and a known fixture pixel, and compares the clipboard PNG byte-for-byte with the saved file both before and after notification handling. It verifies the Mako summary and filename, then checks that the correct target received exactly the saved path. Open, Edit and custom actions use temporary recording executables. Reveal uses a private FileManager1 recorder. Left and right clicks use xdotool on the nested desktop. The extra Edit action uses `makoctl invoke`.

Isolated Arch Linux, Qt 6.12.1 and Mako 1.11.0:

| Capture and clipboard | PNGs verified | Open | Edit | Custom | Reveal | Extra Edit | Dismissed without launch |
|---|---:|---:|---:|---:|---:|---:|---:|
| X11 | 50/50 | 25/25 | 5/5 | 5/5 | 5/5 | 5/5 | 5/5 |
| Sway | 50/50 | 25/25 | 5/5 | 5/5 | 5/5 | 5/5 | 5/5 |

Capture service descriptor counts were unchanged between cycles 1 and 25: 11 on X11 and 16 on Sway. RSS went from 65,872 to 62,832 KiB on X11 and from 64,456 to 64,768 KiB on Sway. These measurements cover the persistent service during these runs. Mako provided the notification surface in both sessions.

### Mixed-DPI and rotated outputs

Run `python3 -B capture/tests/multidisplay.py --bin build/bin` with the Sway soak dependencies and swaybg. It starts a fresh two-output Sway session under private Xvfb for each transform and verifies the compositor's reported layout. Distinct quadrant colors on the two displays expose reversed orientation and incorrect output placement. Each layout tests the full desktop, a region on each display and the same cross-display region dragged in both directions. Pixel checks include both sides of the seam.

Isolated Arch Linux, native Wayland capture with Sway's X11 backend:

| Right output transforms | Left / right scale | Full PNG | Left crop | Right crop | Spanning crop in both directions | Passed |
|---|---|---|---|---|---|---:|
| normal, 180, flipped, flipped-180 | 1 / 1.5 | 1050x450 | 240x160 | 540x240 | 270x240 | 20/20 |
| 90, 270, flipped-90, flipped-270 | 1 / 2 | 1000x600 | 240x160 | 320x320 | 360x320 | 20/20 |

A pre-fix run with the right output rotated 90 degrees returned its bottom-right color at the panel's top-left pixel (600, 0) in the combined desktop PNG. Inverting the Wayland buffer transform before composing the desktop restored the expected color. All 40 captures passed after the fix, including 16 selections spanning both displays.

### X11 fractional scaling

Run `python3 -B capture/tests/dpi.py --bin build/bin` on an isolated machine with Xvfb, PySide6 and xdotool. The test uses a 1280x800 pattern in which each pixel has a unique color. For both a native display and a physical-size `--input` image it compares five drag results pixel-for-pixel, selects the full output with Ctrl+A and checks pointer and keyboard color picks. It repeats these checks with Qt scales of 1, 100/96, 1.25, 1.5, 1.75, 2 and 2.25.

A MATE session using Xft.dpi=100 exposed the regression. The earlier helper rounded the pointer to logical coordinates and converted those integers back to image pixels. A 120x80 drag saved a 119x81 PNG and a reversed 100x60 drag saved 100x61. The selection layer now converts to physical X11 pixel coordinates at input and only uses logical dimensions to place and paint its windows. The original helper passed 58/112 checks and the revised helper passed 112/112. The mixed-scale Wayland regression suite also passed all 40 checks.
