# Solar recording worker

`solar-record` is solar's rust recording process. The CLI passes in the user's choices, the qt controls use its local socket, and the worker writes the final file. It prints each saved path on its own line.

From the repository root:

```sh
make recorder
build/bin/solar-record --help
cargo test --locked --manifest-path recorder/Cargo.toml
```

## Sources

- `list --json --devices-only` lists screens, windows, microphones, cameras and applications playing audio. Omit `--devices-only` to also open each candidate encoder and test a frame. Window geometry is nullable on wayland.
- `--screen NAME`, `--window ID` and `--region 'X,Y WxH'` capture the desktop. A region may also specify its screen. Wayland supports compositor capture and the desktop's ScreenCast portal. `--portal` requests the chooser explicitly. X11 uses the X server. A portal can require a selection even if the caller already supplied a name.
- `--mic-only default` records voice alone. `--audio-only` combines the selected `--sound` and `--mic` sources without opening a display. The default audio file is M4A, or MKA for Matroska.
- `--camera-only /dev/video0 --mic default` records a camera with a microphone. This path runs without a desktop capture session. With `--viewfinder`, a private PPM preview is atomically published to `$XDG_RUNTIME_DIR/solar-view.ppm` at up to 10 Hz, with the longer side at most 640 pixels. The worker removes it when capture ends.
- System audio is selected with `--sound system`, individual apps with repeated `--sound app:NAME`, and silence with `--sound off`. `--tracks separate` includes a mix followed by one track per source when there are multiple sources.
- `--mic-standby default` reserves audio in the file without opening a microphone. The first unmute opens the device. Muting releases the microphone. `--mic off` leaves it out of the file entirely.

Source titles and file names use the supplied app name when available. `SOLAR_DIR` chooses the folder. `SOLAR_FILENAME` supports date fields and `%app`, and `SOLAR_APP_FOLDERS=1` creates a subfolder per application. Explicit paths take precedence. The worker creates private files and refuses to overwrite an existing path.

## Control and storage

The controls send newline-delimited commands over `$XDG_RUNTIME_DIR/solar-record.sock`. The same commands are available as `solar-record status`, `solar-record pause`, etc. `watch` streams JSON until the final `saved`, `discarded` or `failed` status. `--arm` prepares a recording and waits at zero until `go`. The launching UI owns the countdown and controls in this case. Outside that mode the worker starts the indicator unless `--no-indicator` is set.

`pause` and `resume` omit the intervening time. `stop`, SIGINT and SIGTERM finish the file. `stop at MS` trims a recording without re-encoding, keeping the original if trimming fails. `discard` removes the active recording. `--replay SECONDS` keeps a keyframe-aligned rolling buffer. `--replay-storage disk` uses temporary unlinked segments in the recording directory. `save [SECONDS]` creates a replay clip. `record start` and `record stop` write a regular file alongside replay, sharing the encoder.

FFmpeg handles video conversion, compression and muxing. Compatible wayland compositors and hardware encoders can share DMA-BUF frames. The portal path accepts mapped RGB frames. HDR output is currently unavailable. Audio uses pulseaudio or pipewire's pulseaudio service. The mixer aligns sources to the recording timeline and fills device interruptions with silence while the worker reconnects.

## Integration tests

`tests/session.py` is for an isolated 1920x1080 xvfb or headless wayland test session. It requires private pipewire and D-Bus services, a virtual default microphone called `testmic`, a virtual default output, and mpv playing a generated audiovisual pattern with an audible pulse every second. Run with `solar-record`, `pw-link`, `pactl`, `ffprobe` and `ffmpeg` on PATH, `SOLAR_PRIVATE_TEST=1`, and no physical cameras. The test connects the generated signal to the virtual microphone. It checks device selection, pause and resume, mute and release, timing, permissions, replay in both storage modes, and decoding.

`CHECK_ENCODERS=1` adds the full encoder probe. `SYNTHETIC_CAMERA=1` adds the camera and live preview checks and requires a worker built with `--features fault-injection`. Only that build accepts a generated ffmpeg camera input. It also supports `SOLAR_FAULT=lost` or `slow` for encoder recovery tests.

Parts of the wayland capture code derive from [wl-screenrec 0.3.3](https://github.com/rosalyntg/wl-screenrec/tree/v0.3.3), under the [Apache 2.0 license](LICENSE).
