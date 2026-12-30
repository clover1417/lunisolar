# Reproduction and interpretation

All local tests use generated fixtures or an explicitly supplied media sample. Desktop tests require disposable graphical sessions. The [desktop matrix](desktop-matrix.md) records distributions, versions, per-session coverage and exceptions. Containers share the host kernel. Passing an isolated compositor test does not establish that every login-session service or user-specific binding works.

## Build and component checks

```sh
make test
make format-check lint
make test BUILD=build/lean GUI=0 CAPTURE=0 TEXT=0 TERMINAL=0 EXPORT=0
make install PREFIX=/usr DESTDIR="$PWD/build/package"
python3 tests/integration.py "$PWD/build/package/usr/bin" 1 1 1 1 1 1
```

For a minimal GUI test use a fresh tree: `make test BUILD=build/image PLAYBACK=0 CAPTURE=0 TEXT=0 TERMINAL=0 EXPORT=0`. `make test` takes the switches in the Makefile and passes them to the integration test. The default suite checks the CLI, TOML round-trips, extensions, document edits, capture, playback frames, text extraction and ffmpeg exports. Staged-install tests catch differences in loader paths and shared model resolution.

With the terminal and export features compiled, `make test` also runs [the provider contract test](../tests/providers.py). It copies the launcher alone into an empty prefix, registers 12 local command providers and exercises all four hooks. The test checks normalized playback options, resolved URLs, literal filenames, hook order, removed helpers and disabled modules. The resolver and player are both local recorders. The visual-search provider needs the separate GUI action test below.

## Media tests

```sh
python3 tests/terminal.py --bin build/bin --drivers tct kitty sixel
python3 tests/terminal-browser.py --bin build/bin
python3 tests/terminal-retry.py --bin build/bin
python3 tests/streaming.py build/bin
python3 tests/playback.py --report build/playback.json
python3 tests/exports.py --report build/export-frames.json
python3 tests/timing.py --report build/timing.json
python3 tests/image-startup.py --n 30 --report build/image-startup.json
python3 tests/formats.py --audio-source /path/to/local/movie-with-audio.mov --report build/formats.json
```

- The terminal test uses a private PTY and checks output markers and restoration of termios flags. A retry in TCT is reported separately. The terminal-browser test needs python 3.11+ and checks numeric order for folders, filenames with leading zeros and Unicode names. The retry test uses a temporary player stub on a private PTY to check retry limits, both driver crash orders, explicit options, URLs, standard input, playlists and terminal restoration.
- Streaming runs a local HTTP server bound to 127.0.0.1, observes a range request and HLS segment downloads, and verifies disabling streaming prevents a new request. This does not test a third-party video site.
- Playback checks exercise the rust flag parser using a provider that prints its session. The test passes that exact session into the graphical player, reads the playhead and compares the central pixels with six one-second color bands. It checks half and double speed, absolute and relative limits, pause, volume, initial size, backward playback and loops in both directions.
- [Export tests](exports.md) decode individual frame identifiers and verify timing. The optional audio input enables sample-accurate comparisons.
- Timing runs fresh GUI processes and excludes the first pass from its summary. Readiness is an internal metric. For an independent visible-pixel test use `display-timing.py` below.
- The linux image-startup test reads the private process's memory map while it shows a PNG. It checks for unrelated video, text and image modules. It measures startup with reused and empty qt caches for three image sizes. Pass `--baseline PATH_TO_OLDER_BIN` to alternate a comparison build with the current GUI. Two preliminary launches per group are excluded. An empty qt cache does not flush the OS file cache.
- Format tests create a two-color fixture in each supported encoder, open it through the viewer and check rendered pixels. EXR uses an [sRGB transfer function](https://www.w3.org/TR/css-color-4/#color-conversion-code) to check the linear source. The optional audio checks decode a short segment of an existing local track into each format and verify that muted playback advances. They do not check speakers or sound quality. To compare decoders across distributions, add `--write-fixtures NEW_DIRECTORY` once on a system with all the encoders. This saves private copies of the test inputs, including audio when supplied. Check for a complete set of 22 silent or 29 combined files. Run `python3 tests/formats.py --read-fixtures DIRECTORY --report build/replay.json` in each test environment with the same files.
- `build/bin/lunar-gui --smoke --snapshot frame.png media.mkv` records a window image. `--probe-ms 3600` reports source frame rate, playhead position, hardware decoder, graphics renderer and drops. Source frame rate is independent of display refresh rate. The interval starts after a ready signal. The `ready_ms` measurement starts inside the GUI executable and stops at the next qt frame swap after image decode or player restart. It excludes the rust launcher, subsequent snapshot delay and compositor presentation. Snapshot tests check actual content separately.

## Private display tests

Run within a disposable session with its own D-Bus, home, display server and runtime directory. The launcher in [CI](../tests/desktops/ci.sh) sets up test dependencies. These commands refer to the project root.

```sh
python3 tests/desktops/run.py --bin build/bin --report build/screens openbox sway
python3 tests/interactions.py --bin build/bin --out build/action-screens
python3 tests/gui-actions.py --bin build/bin --out build/exports-ui
python3 tests/player-controls.py --bin build/bin --out build/player-controls
python3 tests/display-timing.py --report build/display-timing.json
python3 tests/library.py --bin build/bin --report build/library.json
python3 tests/desktop-entry.py --prefix build/package/usr --out build/desktop-entry
python3 tests/soak.py --report build/soak --once --cycles 20 --interval 1
```

The interactive test drives real key and pointer events, exercises image navigation, menu and panel opening, drawing, undo, redo, fullscreen, comparison and video controls. It compares screenshots across edits, checks file titles and rejects QML diagnostics. The [hyprland test](hyprland.md) checks the example lua bindings using a child compositor, a virtual keyboard and the real editor. The [gnome test](portal.md) checks a named permission dialog, authorization reuse across processes, denials and cancellation. The [capture tests](../capture/README.md) additionally cover the screenshot daemon, portal replies, key timing, the clipboard, collisions and file permissions.

The player controls test moves a real pointer over a plain movie and takes screenshots half a second and three seconds after it stops. Controls and pointer must be there first and gone later, playing and paused, over the seek bar and buttons, in a window, in fullscreen and in a narrow window. An open menu, a held slider, trimming and audio files must keep them. It also checks the time label over the seek bar, double click and the volume notice.

The GUI action test opens genuine qt dialogs. It draws in both directions at six window sizes, compares original and saved pixels, tries a name collision, opens and dismisses the folder chooser, toggles the text module across relaunches and passes the same paused frame to two local providers. The source PNG contains a test text chunk. Rendered inputs and exported PNGs must omit it. Temporary rendered inputs must disappear once those processes finish. Qt versions can display the chooser in the viewer or in a separate window. The assertion checks screen changes on open and return after Escape.

The [desktop entry test](../tests/desktop-entry.py) needs python 3.9+, linux pidfd support, openbox, xvfb, GIO, xdotool and xprop. Use a fresh output directory and a staged full installation. Run it inside a disposable D-Bus session, with no existing display. It populates MIME associations only in the temporary home. It exercises application-menu activation without a file, a multiple-file selection with punctuation and Unicode names, and MIME activation of a PNG and a silent movie. Each window must belong to the staged viewer, have the expected title, class and icon, display the source colors for media and exit after Ctrl+Q. All three input hashes must remain unchanged.

The display timing test needs pyside6, xvfb and xdotool. It launches `lunar open` and polls a row of virtual display pixels for both fixture colors. It then runs xdotool to send Print to the listening capture service and waits for the saved file path. The test decodes every PNG and checks dimensions, permissions and colors. The clock includes process dispatch and input synthesis. It excludes clipboard, notification delivery and physical presentation. This uses a 960x640 virtual screen and the qt software renderer.

The [library test](../tests/library.py) uses the same xvfb size and software backend. It creates temporary albums of 20 and 10,000 hard links to five solid-color PNGs. For each size, it alternates direct file and folder launches. It times the first teal center pixel separately from the exact source color after the arrival animation. Page Down and Page Up bursts check the final window titles and pixels after 17 forward and 16 backward moves. This measures directory enumeration, sorting and input handling on a temporary filesystem. It does not simulate reading 10,000 distinct photographs from disk.

For a longer run, replace `--once` with `--until` and an ISO 8601 date/time including its time zone. The soak alternates a picture and a muted movie in the same viewer, checks the active file and screen colors, then samples resident memory, high-water mark, threads and file descriptors. Each session closes and relaunches after the configured number of cycles. Results go to `samples.jsonl` and `viewer.log`. Creating a file named `stop` in that report directory requests an orderly shutdown. The runner takes an exclusive lock scoped to its report directory.

For the additional GPU test, expose a render node to a disposable kwin environment and redirect a local clip to `python3 tests/video-probe.py auto-safe`. For a rate comparison, append `--speeds 1 0.5 0.25`. Each value uses a new muted viewer process on the same virtual display. The test prints the mode reported by `wayland-info` along with the decoder and renderer drop counts. It never needs control of the active desktop or access to a physical display. Test reports should distinguish the GPU path from the CPU/offscreen path.
