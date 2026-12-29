#!/usr/bin/env python3
"""Observe direct open, whole-folder open and rapid page changes on a private X11 screen."""

import argparse
import json
import math
import os
from pathlib import Path
from statistics import median
import subprocess as sp
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "capture/tests"))
from x11 import private_display, stop


def page(n):
    return f"Page {n}.png"


def create(root, count):
    from PySide6.QtGui import QImage, QColor
    colors = ("#e7244e", "#16cc9e", "#226eb3", "#edb245", "#9536e7")
    tiles = []
    for i, color in enumerate(colors):
        tile = root / f"tile{i}.png"
        raster = QImage(640, 360, QImage.Format_RGB32)
        raster.fill(QColor(color))
        assert raster.save(str(tile))
        tiles.append(tile)
    album = root / f"{count} images"
    album.mkdir()
    for n in range(count, 0, -1):
        os.link(tiles[n % len(tiles)], album / page(n))
    return album, colors


def control(*args):
    return sp.check_output(["xdotool", *map(str, args)], text=True, timeout=5).strip()


def observe(app, screen, cli, album, colors, folder, immediate=False):
    def color():
        app.processEvents()
        pixel = screen.grabWindow(0, 480, 320, 1, 1).toImage()
        return pixel.pixelColor(0, 0).name() if not pixel.isNull() else None

    def check(n):
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            if color() == colors[n % len(colors)]:
                title = control("getwindowname", window)
                if title.startswith(page(n) + " "):
                    return
            time.sleep(0.01)
        raise RuntimeError(f"want {page(n)}: {control('getwindowname', window)}, {color()}")

    assert color() not in colors
    launch = time.perf_counter()
    selection = [album] if folder else [album / page(1)]
    if immediate:
        selection.append(album / page(2))
    viewer = sp.Popen([cli, "open", *selection, "--fit", "960x640"],
                      stderr=sp.PIPE, text=True)
    try:
        visible = None
        while True:
            pixel = color()
            now = time.perf_counter()
            if pixel and visible is None:
                r, g, b = bytes.fromhex(pixel[1:])
                if r < 60 and g > 150 and b > 100 and g > b:
                    visible = now
            if pixel == colors[1]:
                break
            if viewer.poll() is not None or now - launch > 10:
                raise RuntimeError(f"no first image in {album}: {pixel}")
            time.sleep(0.002)
        first = now
        window = control("search", "--onlyvisible", "--pid", viewer.pid).splitlines()[-1]
        control("windowfocus", "--sync", window)
        if not immediate:
            check(1)
            # Allow the background directory scan to finish before testing navigation.
            time.sleep(0.6)
        before = time.perf_counter()
        control("key", "--delay", "2", *["Next"] * (1 if immediate else 17))
        check(2 if immediate else 18)
        after = time.perf_counter()
        if not immediate:
            control("key", "--delay", "2", *["Prior"] * 16)
            check(2)
            time.sleep(0.25)
            check(2)
        control("key", "ctrl+q")
        _, errors = viewer.communicate(timeout=5)
        if viewer.returncode or "qrc:/" in errors:
            raise RuntimeError(f"{viewer.returncode}: {errors}")
        return dict(visible_ms=round((visible-launch)*1000, 2), exact_ms=round((first-launch)*1000, 2),
                    forward_ms=round((after-before)*1000, 2))
    finally:
        stop(viewer)


def run(args):
    with private_display() as root:
        os.environ.update(LIBGL_ALWAYS_SOFTWARE="1", QT_QPA_PLATFORMTHEME="basic", NO_AT_BRIDGE="1",
                          QT_QUICK_BACKEND="software")
        from PySide6.QtGui import QGuiApplication
        app = QGuiApplication([])
        screen = app.primaryScreen()
        cli = args.bin.resolve(strict=True) / "lunar"
        sets = {size: create(root, size) for size in (20, 10000)}
        observe(app, screen, cli, *sets[20], folder=False, immediate=True)
        groups = [(size, mode) for size in sets for mode in ("file", "folder")]
        rows = {f"{size}-{mode}": [] for size, mode in groups}
        for i in range(args.n + 1):
            for size, mode in groups[::(-1 if i % 2 else 1)]:
                trial = observe(app, screen, cli, *sets[size], mode == "folder")
                if i:
                    rows[f"{size}-{mode}"].append(trial)
        for key, values in rows.items():
            print(key, "runs", len(values))
            for field in ("visible_ms", "exact_ms", "forward_ms"):
                ordered = sorted(row[field] for row in values)
                print(field, "median", round(median(ordered), 2), "p95",
                      ordered[math.ceil(0.95*len(ordered))-1])
        if args.report:
            args.report.write_text(json.dumps(rows, indent=2)+"\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", type=Path, default=Path("build/bin"))
    parser.add_argument("--report", type=Path)
    parser.add_argument("--n", type=int, default=20)
    options = parser.parse_args()
    if options.n <= 0:
        parser.error("n must be positive")
    run(options)
