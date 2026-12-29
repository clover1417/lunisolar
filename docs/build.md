# Building, settings and modules

## What you need

- Rust 1.89 with Cargo, a C++20 compiler, CMake 3.22, Ninja, GNU Make and pkg-config. Lunar without the recorder builds with Rust 1.88.
- Python 3.9 for `make install` and `make uninstall`. They remember which files they put on your computer and only remove those.
- Qt 6.4 or newer: Quick, Quick Controls, Quick Dialogs, QtQml Models, Layouts, Shapes, SVG, Widgets, OpenGL, Network, Concurrent, D-Bus, Shader Tools and Test. The platform, Fusion, SVG and image format plugins are needed at runtime too. The file picker uses Qt.labs.folderlistmodel (`qml6-module-qt-labs-folderlistmodel` on Ubuntu 24.04).
- libmpv for the window, mpv for the terminal, FFmpeg with ffprobe for exports and details. yt-dlp for website links.
- Wayland client headers and wayland-scanner for Wayland. XCB, xcb-keysyms and xcb-xfixes for X11. Solar looks for LayerShellQt when it starts and uses it to place its windows on Wayland. You don't need it to build. `wl-copy` helps the Wayland clipboard.
- Tesseract 5 and Leptonica for text in pictures. ZBar for QR codes. Poppler for PDFs.
- For recording: PipeWire, PulseAudio, FFmpeg, DRM and Vulkan development files, libclang and the Wayland and X11 headers. The microphone preview uses parec.

The [CI setup](../tests/desktops/ci.sh) has the package names for each distribution.

## Build and install

```sh
make
build/bin/lunar ~/Pictures
```

The programs in `build/bin` look for `build/lib` and `build/share` beside them, so keep the folder in one piece.

```sh
make install                        # ~/.local
make install PREFIX=/usr/local
```

Installing leaves your file associations and shortcuts alone. KWin only lets a program capture the screen when its path matches its desktop entry, so give the final `PREFIX` when you install.

## Packages

The [packages](../README.md#install) come in eight parts, so you can leave out what you don't use.

| Package | What it adds | Needs |
| --- | --- | --- |
| `lunar-media` | The `lunar` command: terminal browser, playback in the terminal, export | `lunar-solar` |
| `lunar-gui` | Lunar's window and the picture editor | `lunar-media` |
| `lunar-playback` | Video and sound in that window | `lunar-gui` |
| `solar` | Screenshots, the frozen screen, the color picker | `lunar-solar` |
| `solar-record` | Recording the screen, camera and voice | `solar` |
| `lunar-text` | Reading text from pictures, PDFs and subtitles | |
| `lunar-ocr-data` | The model that recognizes the letters | |
| `lunar-solar` | What both apps share. It comes along by itself | |

With apt, dnf and zypper, `lunar-media` and `solar` bring the rest unless you tell them not to. Arch installs only what you name, so name the last part you want. `lunar-playback` brings the window and the command with it.

FFmpeg, Tesseract and a few codec libraries change too often to share between distros. The packages carry their own copies in a private folder where no other program sees them. [Which ones, and which versions](../packaging/libraries.toml)

## One app or both

```sh
make install APPS=solar       # Solar alone
make install APPS=lunar       # Lunar alone
make uninstall APPS=lunar     # take one away again
```

Each app works alone. With both, they use each other's parts:

| You do this | One app alone | Both |
| --- | --- | --- |
| Ctrl+Print | Draw on the frozen screen | The picture opens in Lunar's editor |
| Click a saved screenshot or recording | Your default app opens it | Lunar opens it |
| Capture from Lunar's window | Not available | Solar's frozen screen |
| `lunar shot`, `solar play film.mkv` | Tells you which app to install | Works |
| `config`, `modules` | That app's settings | The settings of both |

Text recognition is shared. `TEXT=0` leaves it out. Uninstalling keeps your settings and the text engine.

## Leave parts out

Turn something off for now:

```sh
lunar modules list
lunar modules disable visual_search text
lunar modules enable text
```

Or never build it. The switches are `GUI`, `PLAYBACK`, `CAPTURE`, `RECORD`, `TEXT`, `TERMINAL` and `EXPORT`. `RECORD=0` omits the [recording worker](../recorder/README.md). For a viewer-only build:

```sh
make BUILD=build/viewer CAPTURE=0 PLAYBACK=0 TEXT=0 TERMINAL=0 EXPORT=0
build/viewer/bin/lunar open photo.jpg
```

Installing a smaller build on top of a full one doesn't remove the files from the full one.

## Settings

| App | File |
| --- | --- |
| Lunar | `~/.config/lunar/lunar.toml` |
| Solar | `~/.config/solar/solar.toml` |

```sh
solar config list                          # every setting of the installed apps
solar config list --json                   # the same for scripts, with types and limits
solar config get record.fps
solar config set record.quality high
solar config unset record.quality          # back to the default
solar config unset record.codec record.color --set record.fps 60
solar config edit
solar config check
```

`lunar config` does the same for the same settings. `set` finds the file the setting belongs to, refuses a value that doesn't fit, and leaves your comments and symbolic links alone.

A setting for Solar may also sit in Lunar's file, and the other way around. The app's own file wins. If the other app's file has a mistake, you get a warning and it is skipped.

Everything has a default, so the files can be empty or missing. `solar config init` writes one that explains every option, like [this one for Solar](../assets/solar.toml) and [this one for Lunar](../assets/lunar.toml). `LUNAR_CONFIG` and `SOLAR_CONFIG` point to another file, and `LUNAR_SOLAR_CONFIG` gives both apps the same one. Turning a module on or off keeps your comments and other settings.

The Print service follows its files. After a change it checks them, waits until no screenshot is in progress and starts over with the new values. If the check fails, it keeps the old values and shows what is wrong.

`make install` also puts completions for Bash, Zsh and Fish in place, so Tab finishes commands and options.

## Your own scripts

Search, text recognition, export, playback and capture can each be handed to a program of yours. Give its full path and arguments in the settings file. It runs with your permissions, and arguments are passed as they are, without a shell. [What each one receives](extensions.md)

## Tests

`make test` runs the unit, picture, capture, text, command and export tests. It also installs [each app alone and both together](../tests/install.py), and changes [settings under a running Print service](../capture/tests/settings.py).

The recorder has its own, on a private screen that never touches yours:

```sh
python3 -B capture/tests/record.py --bin build/bin
```

That test needs Xvfb, xdotool, PySide6 and FFmpeg with libx264. It checks pixels, pause and resume, replay, interrupted files, overwrite protection and the visible Stop button beside a full-height region.

`make test` needs Python 3, FFmpeg with FFV1, DejaVu Sans and libcairo. [How the tests stay isolated](testing.md) · [Desktops](desktop-matrix.md) · [openSUSE](opensuse.md) · [Hyprland](hyprland.md)

## Sharing the text model with Glim

One model is installed under `share/lunar-text/models`. Glim still loads its own English model. It needs that model's word list to tell a real word from a misread one, and the shared model has none. With only the shared model, three of Glim's test suites failed.
