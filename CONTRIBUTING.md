# Contributing to lunar and solar

Both apps are for linux only. They depend on wayland, X11, pipewire and the desktop portals.

## Get it running

Install [what you need](docs/build.md#what-you-need), then:

```sh
make
build/bin/lunar ~/Pictures
build/bin/solar shot --output /tmp/first.png
```

Everything runs from `build/bin`, so your installed copy is never touched. Just don't move single files out of `build`, because the programs look for their libraries beside them.

Only working on one part? Leave the rest out and it builds much faster:

```sh
make BUILD=build/viewer CAPTURE=0 PLAYBACK=0 TEXT=0 TERMINAL=0 EXPORT=0
```

## Before you send a change

```sh
make test
make format-check lint
```

`make test` makes its own pictures and videos and never reads your settings. If you changed something people can see, run the private screen tests too. They open a display of their own and leave your desktop alone. [Every test and what it proves](docs/testing.md)

A pull request builds and tests everything again on debian, ubuntu, fedora, opensuse and arch, on x86_64 and ARM64. You don't need those systems yourself.

Changed how something looks? Put a before and an after picture in the pull request. If it shows up in lunar's demo in the README, run `make demo` and it records the whole thing again by itself, on a display of its own, into `build/demo/lunar.webp`. Changed recording? Say which graphics card you used, because a virtual machine doesn't have one.

## Folders

| Folder | What's in it |
| --- | --- |
| [src/](src) | The `lunar` and `solar` commands, settings, export. Rust |
| [gui/](gui) | Lunar's window. Qt Quick and C++ |
| [capture/](capture) | Solar's frozen screen and drawing tools. C++ |
| [recorder/](recorder) | From the compositor to the video encoder. Rust |
| [text/](text) | Text recognition and how its model was trained. Rust |
| [assets/](assets) | Icons, desktop entries and example settings |
| [tests/](tests) | Tests that use the finished programs the way a person would |

One rust program answers to both names and decides what to start. Lunar and solar share their drawing code, so when you fix an arrow in one it's fixed in both.

## Things that have to stay true

1. **Each app works alone.** Someone with only solar must never see an error about lunar. `make test` installs each one alone and both together.
2. **The original stays as it was.** Every export is a new file.
3. **Nothing leaves the computer until someone clicks.** Search and Translate are the only parts that send anything out.
4. **Bad settings don't break the Print key.** They're reported, and the last good ones keep working.
5. **Drawings stay editable.** A stroke can still be moved, scaled or partly erased after it's drawn.

## How a release is made

A version tag starts [the release workflow](.github/workflows/release.yml), unless the commit under it says `[skip ci]`, because github then skips the tag as well. It builds once per processor on debian 12. That's the oldest system we support, and what runs there also runs on the newer ones. Then every package is installed, used and removed on each distro before a draft release appears. From there it goes [through sweethome](https://github.com/clover1417/sweethome/blob/main/RELEASING.md) to people's package managers.

The packages carry [a few libraries of their own](packaging/libraries.toml), pinned by version and checksum. Distros don't update those copies, which means that when one of them gets a security fix, we have to ship it. [A daily check](.github/workflows/security.yml) fails when that happens. You can run it yourself:

```sh
python3 tools/security.py
```

## Desktops differ

Something that works on hyprland can fail on plasma or gnome. The [desktop matrix](docs/desktop-matrix.md) shows what was tried and where. If yours isn't there, a report that it works is as useful as a bug.
