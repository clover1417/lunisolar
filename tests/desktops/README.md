# Testing real linux displays

Run from the project root as a regular user. A full run needs the CLI, GUI,
libmpv plugin and capture module installed together. On every pull request the
[GitHub Actions workflow](../../.github/workflows/desktops.yml) installs the
[distribution packages](ci.sh) in disposable containers, then takes a screenshot
on an xfce desktop in a virtual machine and opens it in lunar. On ubuntu and debian,
install `qml6-module-qt-labs-folderlistmodel` for the qt quick folder picker.
The corresponding shared library alone does not provide the QML import.

```sh
make test CHECK_DBUS=1
python3 tests/desktops/run.py --jobs 2 openbox i3 sway labwc
python3 tests/desktops/run.py --repeat 5 --report build/repeated openbox sway
python3 tests/image-startup.py --n 1 --report build/desktop-results/startup.json
python3 tests/playback.py --report build/desktop-results/playback.json
python3 tests/exports.py --report build/desktop-results/exports.json
python3 tests/streaming.py
python3 tests/terminal.py --drivers tct kitty sixel
env -u DISPLAY -u WAYLAND_DISPLAY python3 tests/gui-actions.py --out build/desktop-results/gui-actions
env -u DISPLAY -u WAYLAND_DISPLAY dbus-run-session -- python3 tests/interactions.py
```

Each trial runs a private D-Bus session, home directory and display. X11 targets
use a cookie-protected xvfb with TCP disabled. Wayland compositors run headless
or nested. The runner builds a fresh environment without the caller's display,
session bus, clipboard or desktop shortcuts. For additional isolation, run in
a disposable container with no host display, input, session or home mounts.
The tests use synthetic media and disable clipboard and notification delivery.

With no target names, the runner selects installed targets and records missing
dependencies in the report. A missing explicitly selected target is an error.
An empty selection, failed check or timeout exits nonzero.

| Session | Targets |
| --- | --- |
| Private X server | `xvfb` (no WM) |
| X11 window managers and shells | `xfwm4`, `marco`, `cinnamon`, `kwin-x11`, `openbox`, `i3`, `awesome`, `bspwm`, `icewm`, `fluxbox`, `herbstluftwm`, `fvwm3`, `jwm`, `blackbox` |
| Headless wayland | `sway`, `labwc`, `cage`, `river-classic`, `weston`, `kwin`, `gnome` |
| Wayland nested in private xvfb | `weston-x11` |
| Nested in virtual kwin | `niri`, `hyprland`, `cosmic` |

On debian 12, use `python3 tests/desktops/run.py --jobs 1 sway cage weston-x11`
for the wayland checks. The distribution's cage requires `xwayland`. Its
Weston 10.0.1 kiosk shell failed to deliver frame callbacks on the headless
backend, including to weston's own test clients. The `weston-x11` target runs
Weston on a private virtual X server, then removes the X display from the
viewer environment. The viewer must report wayland and render both fixtures.
The `weston` target still tests the headless backend directly.

Use `--gpu` to permit hardware rendering when a compositor needs a render node.
The default forces software rendering. Hyprland uses the lua configuration
API. River Classic 0.3 includes a window manager. Newer river requires a
separate one. KWin native screenshots require the installed
`share/applications/org.lunarsolar.Solar.Capture.desktop` to reference the tested executable
at its actual absolute path. The runner keeps kwin's permission checks enabled.

## Reading a run

The default output is `build/desktop-results/results.json` with one log per
target and trial. `--bin` selects a different installation's binary directory.
`--report` selects a fresh output directory name for comparison between runs.

* `display` checks the X server's geometry and the window manager's EWMH
  registration, or queries the wayland compositor for a live output.
* `image` and `video` launch the actual viewer on generated PNG and FFV1 media.
  FFmpeg reads the rendered snapshots. Both reference colors must be visible
  and qt must report the expected platform.
* `open` and `capture` start the CLI on an image with spaces in the filename,
  then verify its colors in a screenshot of the private desktop. The runner
  performs this check on X11, kwin and compositors offering a supported
  screencopy protocol. It never accepts a portal prompt. Inspect the checks
  array before counting capture coverage.
* `image_ready_ms` and `video_ready_ms` come from the viewer's frame signal.
  They exclude the extra delay for reading the snapshot. `seconds` includes
  display setup, fixture generation, validation and process cleanup. Comparing
  these times requires equivalent machines, rendering paths and concurrency.

`--probe` starts displays without lunar. `--gui-only` skips the CLI and capture.
`--capture-only` validates a native screenshot where direct capture is available.
These modes cover fewer checks than the full run. The separate interaction test
drives a virtual X11 pointer and keyboard. The terminal test runs through a
private PTY and reports any mpv driver fallback.

The offscreen startup test checks PNG module loading and a JPEG with a PNG
extension. With `--n 1` it records a single timed launch per image and cache
state after warmups. Use a larger sample for timing comparisons.
