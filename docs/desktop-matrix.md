# Linux desktop verification

**102 of 102 display jobs passed** on six x86-64 linux userspaces, across
75 X11 and 27 wayland sessions covering 25 target names. Each job rendered a PNG and an FFV1 movie.
FFmpeg found both reference colors in all 204 snapshots. The 96 jobs with
direct screenshot support also passed `lunar open` and a desktop capture.
GNOME Shell and the five weston sessions used the viewer checks only.
Another [66/66 sessions](#supplemental-desktop-sessions) passed in the
supplemental run, including plasma Shell, mate, xfce, lxqt and LXDE.
In the [X11 shortcut tests](#x11-print-shortcuts), four desktops already
owned Print. Automatic tap and hold worked in the other 14 sessions.
The manual capture commands worked in all 18.

The December 25, 2026 release snapshot was taken at 02:24:44 (UTC+07:00).
The application suites finished at 02:32:48 and the serial display run
finished at 02:38:19. These results cover virtual displays on one shared
kernel. The separate [weston controls](#weston-on-debian-12) include a
failed headless backend, retained in the original results.

| Userspace | qt | mpv | ffmpeg | X11 | wayland | Direct captures |
| --- | --- | --- | --- | ---: | ---: | ---: |
| CachyOS with arch packages | 6.12.1 | 0.42.0 | 9.1 | 14 | 10 | 22 |
| debian 12.15 | 6.4.2 | 0.35.1 | 5.1.9 | 13 | 3 | 15 |
| ubuntu 24.04 | 6.4.2 | 0.37.0 | 6.1.1 | 13 | 4 | 16 |
| debian 13 | 6.8.2 | 0.40.0 | 7.1.6 | 13 | 4 | 16 |
| ubuntu 26.04 | 6.10.2 | 0.41.0 | 8.0.1 | 13 | 4 | 16 |
| fedora 44 | 6.11.3 | 0.41.0 | 8.1.4 | 9 | 2 | 11 |

## What ran

* **All six:** Xvfb without a WM, Xfwm4, marco, openbox, i3, bspwm, icewm,
  Fluxbox, herbstluftwm and sway.
* **All except Debian 12:** Labwc.
* **Both Ubuntu and Debian versions plus CachyOS:** Awesome, FVWM3, JWM,
  Blackbox, cage and weston. Debian 12 ran weston nested in xvfb. The other
  four ran the headless backend.
* **CachyOS:** Cinnamon, kwin wayland, gnome shell, hyprland, niri, cosmic
  compositor and river Classic in addition to the sets above.

The tests ran real window managers and compositors. Xfwm4 coverage, for
example, exercises that window manager rather than every service in an
Xfce login. Private X servers, session buses and compositors ran in rootless
Bubblewrap namespaces with fresh homes and runtime directories. X11 screens
were 1280x800. Five cachyos wayland targets used the intel render node:
KWin, gnome shell, hyprland, niri and cosmic. The other jobs forced software
rendering. The test processes had no host display, input devices or external
network. Portal consent was outside this matrix.

All six ran the rust CLI with SHA-256
`714e6a0f4801e2ad828a42887d0d102f0f52c1d10d49c970fc55e7d64823fb12`.
The qt modules used each userspace's build tools and libraries, and the
text executable linked to that target's tesseract and leptonica. The
viewer, video plugin and text executables matched the earlier builds by
SHA-256. Each userspace rebuilt the capture executable from the same
source after the [fractional DPI fix](#x11-fractional-dpi). All six used
the same OCR model, SHA-256
`c0ccfca53651d4ee5cf829343740eb902973f68d9089330b4642ca24424c2581`.

## Application checks

| Probe | Result |
| --- | --- |
| [CLI integration](../tests/integration.py) | 54 commands per userspace, 324 total, including conflicting capture setup options. |
| [Startup](../tests/image-startup.py) | All six loaded only `libqjpeg` and `libqsvg` among the tracked modules while viewing PNG. The viewer also opened a JPEG with a PNG filename while external helpers were unavailable. |
| [Playback](../tests/playback.py) | 54/54 cases. A six-color silent movie checked the rendered frame against the reported playhead for pause, speed, trims, reverse and loops. Volume was checked as player state. |
| [Exports](exports.md) | 216/216 cases. Compared 62,382 frame indices, 420 pairs of 10-bit HLG frames and 3,669,120 PCM samples. Maximum video-only timestamp error: 0.5 ms. |
| [Editor and file actions](../tests/gui-actions.py) | 6/6 passed. Checked drags at six sizes, folder picker opening and dismissal, save and rename, removal of a source PNG text marker, OCR inputs, module settings across relaunch and local providers receiving a paused frame. |
| [Desktop entry](../tests/desktop-entry.py) | 6/6 passed. GIO launched the installed viewer, opened two paths containing punctuation and Unicode, and used private PNG and Matroska default associations. The tests checked window focus, class, icon, fixture colors and unchanged input files. |
| [Openbox interactions](../tests/interactions.py) | 6/6 passed keyboard and pointer tests for navigation, annotation, undo/redo, file panel, fullscreen, comparison, playback and editing. |
| [Streaming](../tests/streaming.py) | 6/6 passed loopback HTTP Range, HLS segments, ffprobe and the disabled-streaming guard. |
| [Terminal](../tests/terminal.py) | 54/54 PTY runs restored terminal state. Each userspace rendered four colors in forward and reverse order and passed four viewport checks. |
| [Text extraction](../text/tests/smoke.py) | 6/6 passed OCR, stdin, region, native text, PDF text and scans, SRT, WebVTT, embedded captions, video frame and invalid input checks. |
| Capture setup cancellation | 6/6 openbox sessions. `solar --setup` focused the setup window. Escape returned 130 with no path printed and no PNG in the private directory. |

The capture unit and private D-Bus tests passed in all six userspaces.
The D-Bus tests exercise calls and replies against mocks. Document tests
passed in the earlier round with the same viewer builds.
The [mixed-scale sway tests](../capture/tests/multidisplay.py) on cachyos
passed 40/40 with the same capture executable. Two nested outputs used
scales 1 and 1.5 or 2. Eight rotation and reflection combinations each
passed full desktop, left, right, spanning and reverse-drag checks, including
the reference colors at the seam. See `arch-ship8-multidisplay.log`.

### Terminal viewport

The private terminal was 68x16 cells, reporting 340x192 pixels. For
`--fit 240x144`, the test decoded raster headers and counted painted
terminal cells. The true-color limit was 48x12 cells.

| Userspace | True-color cells | Kitty request | Sixel request |
| --- | --- | --- | --- |
| cachyos | 39x11 | 240x144 pixels | 39x11 true-color cells |
| debian 12 | 36x12 | 36x12 true-color cells | 198x132 pixels |
| Both ubuntu roots and debian 13 | 36x12 | 216x144 pixels | 198x132 pixels |
| fedora | 36x12 | 216x144 pixels | 36x12 true-color cells |

Debian 12's mpv 0.35.1 accepts `play-dir`. The newer versions accept
`play-direction` and warn that `play-dir` is deprecated. Three reverse
playback cases failed on the older library before the compatibility fix.
They passed on the revised viewer. A separate terminal test checked the
four decoded frame colors in reverse order.

## X11 fractional DPI

MATE on debian 13 set `Xft.dpi` to 100. Qt reported 1229x768 logical
units for a 1280x800 display. The old helper rounded mouse positions to
logical coordinates and then converted the rectangle back to pixels.
A drag from (420, 360) through (539, 439) saved 119x81 instead of 120x80.
At (420, 360) the picker returned `#A3680B` instead of `#A4680C`.

The revised helper retains physical X11 pixel coordinates for the crop
and color picker. Qt still uses logical units to place the overlay.
The same mapping applies to imported frames that match the display size.
Changing only the direct capture backend left the imported-image
failures intact.

The paired debian 13 controls ran in mate and xfce at each session's
default scale, rounded scale, 125% and 150%. Five drags per scale
included reverse selection and the last display pixel. Each crop was
compared byte for byte in RGB against a coordinate-coded frame. Picker
checks used the same coordinates and expected colors.

| Check | Original | Native-only change | Release |
| --- | ---: | ---: | ---: |
| Desktop region dimensions, three separate drags per scale | 17/24 | 24/24 | 24/24 |
| Native desktop RGB crops | 25/40 | 40/40 | 40/40 |
| Native desktop color picks | 35/40 | 40/40 | 40/40 |
| Imported PNG RGB crops | 25/40 | 25/40 | 40/40 |
| Imported PNG color picks | 35/40 | 35/40 | 40/40 |

The pre-fix rebuild matched the earlier binary by SHA-256. Detailed
results, coordinates and diagnostic log paths are in
`supplement/ship8-dpi.json`. These controls cover single-output X11 and
full-size imported PNGs.

The separate [X11 DPI test](../capture/tests/dpi.py) passed 112/112 on
CachyOS. It used both native and imported images at scale factors 1,
100/96, 1.25, 1.5, 1.75, 2 and 2.25. At each scale it checked five
regions, selecting the entire output and two color picks, including a
one-pixel keyboard move. See `arch-ship8-dpi.log`.

## Weston on debian 12

In the earlier `release6` run, 101 of 102 display jobs passed. On debian 12, weston
10.0.1 with the headless backend and kiosk shell timed out on movie startup.
A protocol trace showed one frame callback request and no matching response
in 2.5 seconds with each of `weston-simple-shm` and `weston-simple-egl`.
The lunar clients showed the same pattern.

The final matrix runs that version of weston and its kiosk shell on the
X11 backend inside private xvfb 21.1.7. After starting weston, the runner
removes `DISPLAY` and `XAUTHORITY` from the viewer environment. Qt must report
Wayland and both snapshots must pass the normal pixel checks. Five independent
trials of this setup passed before the full serial run. The headless
`weston` target remains available to reproduce the timeout. Cage 0.1.4
also required xwayland 22.1.9 in this package root.

The seatless weston desktop shell was a separate control. The reference
clients received frame callbacks, while qt 6.4.2 crashed in
`QWaylandInputDevice::textInput()` during QML initialization. The trace
showed no advertised `wl_seat`. Three image/movie trials passed with
`QT_IM_MODULE=compose` set only for the control process. Neither the
application nor the display runner forces that setting on wayland.

## Qt 6.4 wayland window teardown

An earlier ubuntu 24.04 weston movie probe crashed after reporting a frame.
GDB showed `QSGRenderThread` entering `wl_egl_window_get_attached_size`
through qt's wayland EGL code while the main thread destroyed the window.
The revised viewer selects qt's basic render loop on qt 6.4 wayland when
the user has no override. On both sway and weston, GDB at
`QQuickWindow::grabWindow()` showed the main thread and no separate
`QSGRenderThread`. Qt reported OpenGL with the basic render loop. All
40 uninstrumented follow-up trials passed, 20 on each compositor.

## Other controls and limits

* Qt Quick's folder picker on ubuntu 24.04 needed
  `qml6-module-qt-labs-folderlistmodel`. The matching ubuntu package
  (`6.4.2+dfsg-4build3`) was verified against the Noble index and mounted
  read-only. Qt 6.4 opens the picker inside the viewer's X11 window.
  Comparing captures before opening, during selection and after Escape
  caught the missing dependency in a negative control. A separate contrast
  check found a grayscale range of 25 to 239 in the corrected title area,
  compared with 239 to 246 earlier.
* On cachyos, xvfb initially exposed a 1280x1024 output for the requested
  1280x800 screen. The geometry assertion failed until the runner also set
  the output dimensions on versions supporting `-crtcs`. The openbox
  checks wait for the workspace and client list properties before launching
  the first viewer.
* An earlier software OpenGL build passed 6 of 18 cold-cache video color
  checks despite normal viewer exits. After the bilinear scaler change, 24
  of 24 fresh-home checks passed across the ubuntu and debian roots.
* The debian 12 loader warned about weak references to `GLIBC_2.39`
  in the shared rust CLI. The 54 debian 12 integration commands returned
  the expected statuses despite the warnings.
* Frame timings are application-reported first-frame signals. The startup
  probe used one recorded launch per fixture and cache state after warmups.
  These measurements cannot establish a performance ranking.
* The userspaces were disposable package roots, with some packages unpacked
  directly. Boot, maintainer scripts, display managers, physical hotkeys,
  display hardware and complete desktop logins require separate coverage.

### COSMIC

Nested cosmic logged two display-buffer submission errors. Both viewer
snapshots and the desktop capture passed the color checks. Three control
sessions ran for eight seconds each under virtual kwin on the same render
node with no viewer. Both capture clients requested screenshots at three
and four seconds. Each returned two files with PNG headers reporting
1280x764 pixels.

| Empty desktop | EGL `BAD_SURFACE` queries | Failed buffer submissions |
| --- | ---: | ---: |
| Idle | 1 | 0 |
| Two `grim` captures | 3 | 2 |
| Two `solar-capture` captures | 3 | 2 |

The idle baseline reproduced the surface query error. Both capture clients
reproduced the submission failures. These controls do not isolate the
responsible graphics component.

## Reproduction and evidence

The [desktop runner](../tests/desktops/README.md) documents the commands
and target selection. The [CI workflow](../.github/workflows/desktops.yml), which runs on every pull request,
and [container setup](../tests/desktops/ci.sh) passed actionlint, ShellCheck
and bash syntax validation. The six userspaces ran locally. No github jobs
were submitted.

The lab with the recorded binaries is the sibling directory `../.lunar-lab/`.
It isn't part of this repository, so in a fresh clone use the desktop runner
above. Run this from the project root to repeat **only the 102 display checks**
against the recorded binaries:

```sh
bash ../.lunar-lab/ship8-displays
```

The local script takes an exclusive lock, checks both manifests and runs
one display at a time in the existing offline package roots. It prints a
fresh UTC round ID and saves `<round>/summary.json` without replacing earlier
results. The six root IDs are `arch`, `bookworm`, `24.04`, `trixie`, `26.04`
and `fedora`.

### Lab records

* `ship8-summary.json` combines the application suites and serial display
  round `displays-20261224T193252.361160065Z`. Each stage's exit code is in
  `<id>-ship8.status`. Logs are `<id>-ship8-*.log`. Per-target display logs
  and JSON results are under `ship8-work-<id>/<round>/`, plus
  `<round>-gpu/` on arch.
* `ship8.sha256` records the source snapshot and host binaries, with
  manifest SHA-256 `9aedf453577087788a9119e644901e85f5ef4e02118cdd7d9fa71052eae0a267`.
  The installed binary manifest `ship8-installed.sha256` has SHA-256
  `0d7f413789d174dd83d4adfd50b50b98337b51af65170ae1877a8f31940eb50f`.
* `bundle6-summary.json` preserves the prior 102-job pass with the earlier
  OCR model and capture executable. Its serial display round is
  `displays-20261224T182539.375665017Z`.
* `release6-summary.json` preserves an earlier six-root run, including
  the headless weston failure, the five separate nested trials, mixed-scale
  Sway, cosmic and qt 6.4 controls. See `release6.sha256`,
  `release6-installed.sha256`, `arch-release6-transforms.log` and
  `release6-control-*.log`. The earlier executable failed two added PCM
  checks. See `{arch,bookworm}-release6-late-{suite,offset}.log`.
* Debian 12 weston traces are in `snapshot-work-bookworm/wlctrl/` and
  `release6-work-bookworm/gdb/`. The ubuntu 24.04 crash trace is
  `snapshot-work-24.04/traces/lunar-ta5xl2xj.txt`. The follow-up GDB
  traces and 40 uninstrumented trials are under
  `release6-work-24.04/trace/` and `release6-work-24.04/basic/`.
* The earlier five-root matrix reports are `regression-summary.json`,
  `verified-summary.json`, `synced-summary.json` and `final-summary.json`.
  `synced-picker-summary.json` includes the folder picker negative control.
  The separate qt fallback probes for QOI, PCX, TGA and JP2 used
  `check-still.py` and wrote `<id>-fallback.log`.

## Supplemental desktop sessions

A separate run added 22 configurations on the same `ship8` binaries.
Three fresh sessions per configuration passed **66/66 display checks**:
54 X11 and 12 wayland. These checks are separate from the 102 jobs above.
The 132 viewer snapshots contained both fixture colors. All 63 sessions
that exposed a direct capture backend also passed a stricter desktop
check: after opening the fixture with `lunar open`, red and teal each had
to increase by at least 64 pixels against an empty desktop sampled at
64x36. The smallest observed increase was 256.

| Userspace and protocol | Components present during the tests |
| --- | --- |
| cachyos, wayland | Plasma Shell 6.8.4 on kwin 6.8.4. The shell's D-Bus layout contained a desktop and a bottom panel with seven widgets in all three sessions. |
| debian 13, X11 | Xfce Session 4.20.2 with Xfwm4, xfdesktop, the panel and settings daemon. MATE Session 1.26.1 with marco, caja, the panel and settings daemon. |
| debian 13, X11 | LXQt Session 2.1.1 with openbox, lxqt Panel and PCManFM-Qt. LXSession 0.5.6 with the LXDE profile, openbox, LXPanel and pcmanfm. |
| debian 13, X11 | Standalone kwin 6.3.6, dwm 6.5, Qtile 0.31.0, XMonad 0.17.2, spectrwm, cwm, ratpoison, evilwm, Window Maker, twm, flwm, Notion, Metacity and pekwm. |
| debian 13, wayland | Xfce Session 4.20.2 on labwc 0.8.3 with xfdesktop, the panel and settings daemon. Separate wayfire 0.9.0 and wlmaker 0.5 sessions. wlmaker supplied viewer checks only. |

The X11 harness checked that a window manager owned root-window
substructure redirection, including on managers without EWMH support.
The desktop tests required the named processes before and after lunar ran.
LXQt used an explicit openbox selection in the test profile. twm used
automatic placement, and twm and evilwm used the X11 fixed font. Plasma and
Wayfire received the intel render node. The other sessions used software
rendering. These tests did not exercise a display manager, logind,
screen locking or normal system services.

The first xfce and mate probes failed during desktop startup in the
unpacked debian root. The private overlay supplied GTK image loaders and
generated MIME and loader caches before the measured runs. The overlay
used 286 packages, totaling 98,036,212 archive bytes. Each SHA-256 was
checked against debian's signed index.

Wayfire and wlmaker logged nine and eight messages per trial, respectively,
about configuring an uninitialized `xdg_surface`. A standalone qt 6.8.2
`QQuickWindow` reproduced three such messages
on each compositor and rendered the expected pixel. In separate intervals,
`weston-simple-shm` issued 61 and 63 frame requests respectively without
those messages. wlmaker also logged two during the idle interval.

The evidence is under `../.lunar-lab/supplement/`, outside this repository. See
`ship8-summary.json`, `arch/plasma-s8*/`, `debian/s8{a,b,c}/` and
`logs/reference-*.log`. Earlier exploratory results and the preceding
66-session run are in `logs/probe*.status` and `summary.json`.
From the project root, this repeats the 21 debian configurations with
the recorded runtime and takes the main display lock. The local lab
reserves minutes 00 through 06 and 57 through 59 of each hour:

```sh
bash ../.lunar-lab/supplement/ship8-round "extra-$(date +%s)"
```

## X11 Print shortcuts

The 18 debian 13 X11 configurations above each ran two fresh instances
of `solar --serve`, one with `--shortcuts manual` and one with
`--shortcuts auto`. An independent XCB probe checked the three Print
chords before, during and after each service. It tested four modifier
states: neither lock, Caps Lock, Num Lock and both. The harness sent
key and pointer events through `xdotool` on the private xvfb display.

| Desktop profile | Print tap and hold | Shift+Print | Ctrl+Print |
| --- | --- | --- | --- |
| 14 standalone window managers | 14/14 | 14/14 | 14/14 |
| mate, LXDE, lxqt | Reserved by desktop | 3/3 | 3/3 |
| xfce | Reserved by desktop | Reserved by desktop | 1/1 |

Each reservation was present before lunar started, across all four lock
states. The automatic service warned in all four affected sessions.
Sending an occupied chord produced no lunar capture. After shutdown, all
18 sessions had their original key reservations.

Automatic mode saved 63 PNGs: 14 desktop captures, 14 held selections,
17 focused windows and 18 edit selections. The harness checked screen
and focused-window sizes, the 120x80 forward drag, the 100x60 reverse
drag and fixture colors. A recording editor provider received the
selected path. Escape cancelled selection without another file in 18/18.

The [manual commands](../capture/README.md#shortcuts) sent directly to
the service passed all four capture actions and cancellation in 18/18
sessions, saving 72 PNGs. This verified the commands independently of
the desktop's shortcut configuration. Automatic and manual runs checked
owner-only PNG permissions and unchanged file hashes. See
`supplement/ship8-keys-summary.json`, `supplement/debian/keys8/` and
`supplement/logs/keys8.status`.
