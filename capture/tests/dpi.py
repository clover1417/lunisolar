#!/usr/bin/env python3
"""Check native pixel coordinates on a private scaled X11 display."""

import argparse
import os
from pathlib import Path
import subprocess as sp
import time

from PySide6.QtGui import QImage, QPixmap
from PySide6.QtWidgets import QApplication, QLabel
from soak import wait_for, xdo
from x11 import private_display, stop


def pattern():
    # Each pixel has a unique color, so a shifted crop fails even if its size is correct.
    data = bytes(c for y in range(800) for x in range(1280)
                 for c in (x & 255, y & 255, x // 256 + 8 * (y // 256)))
    return QImage(data, 1280, 800, 1280 * 3, QImage.Format_RGB888).copy()


def check(binary, root, image, scale, source):
    env = os.environ | {"QT_SCALE_FACTOR": str(scale)}
    failures = []
    checks = 0

    def capture(*events, pick=False):
        nonlocal checks
        # Xvfb exposes the previously obscured fixture after each overlay closes.
        QApplication.sync()
        screen = QApplication.primaryScreen().grabWindow(0).toImage()
        if screen.convertToFormat(QImage.Format_RGB888) != image:
            raise RuntimeError("fixture was not repainted")
        checks += 1
        path = root / f"{source}-{scale}-{checks}.png"
        capture = [binary, "--backend", "native", "--no-copy", "--no-notify"]
        if source == "import":
            capture += ["--input", root / "source.png"]
        capture += ["--color"] if pick else ["--region", "--output", path]
        proc = sp.Popen(capture, env=env, stdout=sp.PIPE, text=True)

        def ready():
            if proc.poll() is not None:
                raise RuntimeError(f"selection exited early: {proc.returncode}")
            return sp.run(["xdotool", "search", "--onlyvisible", "--name", "^Solar Selection$"],
                          stdout=sp.DEVNULL, timeout=3).returncode == 0

        try:
            wait_for(ready, "selection overlay")
            time.sleep(0.06)
            xdo(*map(str, events))
            out, _ = proc.communicate(timeout=4)
            if proc.returncode:
                raise RuntimeError(f"selection failed: {proc.returncode}")
            return out.strip() if pick else QImage(str(path)).convertToFormat(QImage.Format_RGB888)
        finally:
            stop(proc)

    for x, y, u, v in [(420, 360, 539, 439), (519, 419, 420, 360), (74, 62, 193, 141),
                       (537, 433, 538, 434), (1251, 774, 1279, 799)]:
        expected = image.copy(min(x, u), min(y, v), abs(x - u) + 1, abs(y - v) + 1)
        got = capture("mousemove", x, y, "mousedown", 1, "sleep", "0.04", "mousemove", u, v, "mouseup", 1)
        if got != expected:
            failures.append(f"{x},{y} to {u},{v}: {expected.size().toTuple()} vs "
                            f"{got.size().toTuple()} at {got.pixelColor(0, 0).name()}")
    if capture("key", "ctrl+a", "Return") != image:
        failures.append("Ctrl+A did not capture every pixel")
    for x, y, keys, offset in [(420, 360, ("click", 1), 0), (519, 419, ("key", "Right", "Return"), 1)]:
        expected = image.pixelColor(x + offset, y).name().upper()
        got = capture("mousemove", x, y, *keys, pick=True)
        if got != expected:
            failures.append(f"color {x},{y} + {offset}: {expected} vs {got}")
    print(f"{source} factor {scale:.6g}: {checks - len(failures)}/{checks}", *failures, sep="\n", flush=True)
    return len(failures)


def main():
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument("--bin", type=Path, default=Path("build/bin"))
    binary = (args.parse_args().bin / "solar-capture").resolve(strict=True)
    with private_display("1280x800") as root:
        app = QApplication([])
        image = pattern()
        fixture = QLabel()
        fixture.setPixmap(QPixmap.fromImage(image))
        fixture.setGeometry(image.rect())
        fixture.show()
        app.processEvents()
        app.sync()
        if not image.save(str(root / "source.png")):
            raise RuntimeError("could not write source fixture")
        failed = sum(check(binary, root, image, scale, source)
                     for source in ("native", "import")
                     for scale in (1, 100 / 96, 1.25, 1.5, 1.75, 2, 2.25))
        if failed:
            raise RuntimeError(f"{failed} X11 pixel checks failed")


if __name__ == "__main__":
    main()
