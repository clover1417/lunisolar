# Arch packages from your own build

Want the finished packages? [Install them from sweethome](../../README.md#install). This page is for making your own on arch or cachyos, out of the code you just changed.

```sh
make test
make install PREFIX=/usr DESTDIR="$PWD/build/package"
bash packaging/arch/build.sh build/package build/packages
bash tests/arch-packages.sh build/package build/packages
```

Run them as a normal user. You need python 3.11 and the arch build tools. The last folder must not exist yet.

| Step | What it does |
| --- | --- |
| [build.sh](build.sh) | Splits the staged files into eight packages with [makepkg](https://man.archlinux.org/man/makepkg.8.en). It never installs anything |
| [arch-packages.sh](../../tests/arch-packages.sh) | Installs, removes and reinstalls them with pacman in a throwaway system made with bubblewrap. It can't change the packages on your computer |

If both are happy:

```sh
cd build/packages
sha256sum --check SHA256SUMS
sudo pacman -U ./*.pkg.tar.zst
```

## How they differ from the released ones

These use the ffmpeg, tesseract and leptonica installed on your computer, so they fit your system today and may need a rebuild after a big update. The released packages carry their own copies and are built by [tools/package.py](../../tools/package.py).

## The parts

[What each package adds](../../docs/build.md#packages). A few things that are easy to trip over:

- `lunar-media` was called `lunar` in the first arch builds. It replaces that one when you update.
- The terminal browser and export live inside the shared command. To leave them out, build with `TERMINAL=0 EXPORT=0`.
- `lunar-text` reads PDFs with digital text and subtitles on its own. Pictures and scans also need `lunar-ocr-data`, or your own model in `LUNAR_OCR_MODEL`.
- No package becomes your default app, starts at login or takes a shortcut.
