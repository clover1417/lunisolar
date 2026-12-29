# Contributing to Lunar and Solar

Linux only, on purpose. Both apps lean on Wayland, X11, PipeWire and the desktop portals, and doing those well on every distro is already a full job.

## Get it running

Install [what you need](docs/build.md#what-you-need), then:

```sh
make
build/bin/lunar ~/Pictures
build/bin/solar shot --output /tmp/first.png
```

Everything runs from `build/bin`, so your installed copy is never touched. Keep the `build` folder in one piece, because the programs find their libraries beside them.

Only working on one part? Leave the rest out and it builds much faster:

```sh
make BUILD=build/viewer CAPTURE=0 PLAYBACK=0 TEXT=0 TERMINAL=0 EXPORT=0
```

## Before you send a change

```sh
make test
make format-check lint
```

`make test` makes its own pictures and videos and keeps its own settings, so it never reads yours. If you changed something people can see, run the private screen tests too. They open a display of their own and leave your desktop alone. [Every test and what it proves](docs/testing.md)

A pull request builds and tests everything again on Debian, Ubuntu, Fedora, openSUSE and Arch, on x86_64 and ARM64. You don't need those systems yourself.

Changed how something looks? Put a before and an after picture in the pull request. If it shows up in Lunar's demo in the README, run `make demo` and it records the whole thing again by itself, on a display of its own, into `build/demo/lunar.webp`. You don't have to act it out by hand. Changed recording? Say which graphics card you used, because a virtual machine doesn't have one.

## Where things live

| Folder | What's in it |
| --- | --- |
| [src/](src) | The `lunar` and `solar` commands, settings, export. Rust |
| [gui/](gui) | Lunar's window. Qt Quick and C++ |
| [capture/](capture) | Solar's frozen screen and drawing tools. C++ |
| [recorder/](recorder) | From the compositor to the video encoder. Rust |
| [text/](text) | Text recognition and how its model was trained. Rust |
| [assets/](assets) | Icons, desktop entries and example settings |
| [tests/](tests) | Tests that use the finished programs the way a person would |

One Rust program answers to both names and decides what to start. Lunar and Solar draw with the same document and drawing code, so a fix to an arrow in one fixes it in both.

## Promises to keep

1. **Each app works alone.** Someone with only Solar must never see an error about Lunar. `make test` installs each one alone and both together.
2. **The original stays as it was.** Every export is a new file.
3. **Nothing leaves the computer until someone clicks.** Search and Translate are the only parts that send anything out.
4. **A typo never takes the Print key away.** Bad settings are reported and the last good ones keep working.
5. **Ink stays ink.** A stroke can still be moved, scaled or partly rubbed out after it is drawn.

## How a release is made

A version tag starts [the release workflow](.github/workflows/release.yml). It builds once per processor on Debian 12, the oldest system we support, so the result also runs on the newer ones. Then every package is installed, used and removed on each distro before a draft release appears. From there it goes [through sweethome](https://github.com/clover1417/sweethome/blob/main/RELEASING.md) to people's package managers.

The packages carry [a few libraries of their own](packaging/libraries.toml), pinned by version and checksum. When one of them gets a security fix, nobody's distro will bring it. We have to. [A daily check](.github/workflows/security.yml) fails when that happens. You can run it yourself:

```sh
python3 tools/security.py
```

## Desktops differ

Something that works on Hyprland can fail on Plasma or GNOME. The [desktop matrix](docs/desktop-matrix.md) shows what was tried and where. If yours isn't there, a report that it works is as useful as a bug.
