# openSUSE tumbleweed

The final build passed **27/27 fresh display sessions** on tumbleweed x86_64 snapshot `20261223`. Each run checked the display, rendered a PNG and a silent FFV1 movie, launched `lunar open`, then checked that a native desktop screenshot contained both expected colors.

| Environment | Fresh sessions |
|---|---:|
| Xvfb without a window manager | 3/3 |
| Openbox, i3, bspwm, fluxbox and herbstluftwm on xvfb | 15/15 |
| Headless sway, labwc and cage | 9/9 |

The [desktop suite](../tests/desktops/run.py) ran serially with software rendering and a private home and D-Bus per session:

```sh
python3 -B tests/desktops/run.py --bin build/bin --report build/tumbleweed \
  --jobs 1 --repeat 3 xvfb openbox i3 bspwm fluxbox herbstluftwm sway labwc cage
```

## Which binaries ran

The launcher (`714e6a0f4801`) and text helper (`7d631733f741`) came from the arch release build. Tumbleweed built the GUI (`772b587090bb`), video plugin (`c62dd4d83490`) and capture helper (`57f82806c4a2`) from source. Values are SHA-256 prefixes. The guest used glibc 2.44, qt 6.12.1, mpv 0.42.0 and ffmpeg 8.1.3.

The arch GUI failed to load on tumbleweed. Its ahead-of-time QML code requested `Qt_6_PRIVATE_API` from `libQt6Qml.so.6`. Tumbleweed provided `Qt_6.12.1_PRIVATE_API`. Building the viewer against tumbleweed's own qt fixed it that day.

Since then the viewer [asks for no private qt symbols at all](../gui/CMakeLists.txt), so the same package runs on tumbleweed, fedora, debian, ubuntu and arch.

### Playback build regression

The minimal guest had `mpv-devel`, including `mpv/client.h` and `/usr/lib64/libmpv.so`. Its `mpv.pc` advertised version 2.6.0 and `-lmpv`, but `pkg-config --libs mpv` rejected missing private development packages. With the previous build rules, cmake 4.5.1 still configured successfully. The resulting plugin lacked a dependency on `libmpv.so.2` and failed at runtime with unresolved mpv symbols.

[The updated build](../gui/CMakeLists.txt) locates the public header and library directly and passes `--no-undefined` to the linker. On the same guest:

- Applying only the linker check to the old build caught the missing mpv symbols at link time.
- The updated plugin linked against `libmpv.so.2`, and `ldd -r` found no unresolved symbols. Hiding the public header in a disposable mount caused cmake to fail at configuration with `Could not find MPV_INCLUDE_DIR using the following files: mpv/client.h`.
- With the previous native GUI (`2cd12c80a5d2`) and the arch capture helper (`a8d58641e072`), the updated plugin passed 9/9 runs across xvfb, openbox and sway. Switching to native capture passed 27/27 across the nine environments above. These comparison runs are separate from the final build count.

## Additional checks on the final build

| Suite | Observed result |
|---|---|
| CTest and [integration](../tests/integration.py) | 1/1 GUI and 2/2 capture tests, 54 integration commands |
| [Playback](../tests/playback.py) and [streaming](../tests/streaming.py) | 9/9 timed frame and playhead checks, including reverse and loops. Local HTTP Range, HLS, metadata and disabled-stream checks passed. |
| [Terminal](../tests/terminal.py) | Browser and eight media runs restored PTY settings. Kitty and TCT rendered directly. Both sixel requests fell back to TCT. Forward and reverse each produced four expected frames. |
| [Editor](../tests/gui-actions.py) and [controls](../tests/interactions.py) | Pointer edits at six window sizes, export and collision handling, navigation, comparison, playback, module toggling, and edited-image and paused-frame delivery to local providers passed. |
| [Text](../text/tests/smoke.py) | OCR, PDF text and scans, subtitles, embedded captions and video frame extraction passed. |
| [X11 scaling](../capture/tests/dpi.py) | 112/112 crop and color checks across seven scale factors, using native and imported images. |
| [Mixed displays](../capture/tests/multidisplay.py) | 40/40 dimension and pixel checks across eight sway output transforms, including rotated, reflected and spanning selections. |
| [Shortcuts](../capture/tests/soak.py) | Five cycles each on X11 and sway. All 40 PNGs passed dimensions, color, mode and overwrite checks. Cancellation and editor dispatch passed. |
| [Notifications](../capture/tests/notify.py) | 10/10 on each backend with mako 1.11.0, including open, edit, custom, action menu, dismissal and reveal. Clipboard PNG bytes matched before and after each action. The test used local recording providers. |

## Test boundary

The isolated root used RPMs from the [tumbleweed OSS repository](https://download.opensuse.org/tumbleweed/repo/oss/), revision `1798059198`. The repository signature matched [opensuse's published key](https://news.opensuse.org/2023/01/23/new-4096-bit-signing-key/). SHA-512 checks covered the primary metadata and each of 567 RPMs, including the 535-package base. The final tests used a read-only package layer for the extra compositors, capture development files and test dependencies.

Extracting packages without installation scripts initially left the guest without a MIME database. Sway's wallpaper loader rejected both fixture PNGs and the first mixed-display check saw black. Generating the guest cache with `update-mime-database` and mounting it at `/usr/share/mime` fixed the fixture without changing lunar.

The tests used bubblewrap with the host kernel, private displays, isolated networking and software rendering. They do not cover booting opensuse, physical displays, hardware decoding or a user's desktop permission policy.
