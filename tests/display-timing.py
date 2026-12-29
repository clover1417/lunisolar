#!/usr/bin/env python3
"""Time first actual X11 pixels and saved PNGs on a disposable Xvfb."""
import argparse
import json
import math
import os
from pathlib import Path
import select
from statistics import median
import subprocess as sp
import sys
import time

from desktops.run import fixtures, running

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "capture/tests"))
from x11 import control_ready, private_display, stop


def colors(row):
    a = row.pixelColor(0, 0)
    b = row.pixelColor(row.width()-1, 0)
    return a.red() > 160 and a.green() < 78 and b.green() > 150 and b.red() < 60


def sample(qt, desktop, target, shutter, i):
    launched = time.perf_counter()
    view = sp.Popen([binpath/"lunar", "open", target, "--fit", "960x640"])
    try:
        while time.perf_counter()-launched < 8:
            running(view)
            qt.processEvents()
            row = desktop.grabWindow(0, 300, 320, 360, 1).toImage()
            if not row.isNull() and colors(row):
                break
            time.sleep(0.002)
        else:
            raise RuntimeError("no two-color image")
        ready = time.perf_counter()
        time.sleep(0.24)
        pressed = time.perf_counter()
        sp.run(["xdotool", "key", "--delay", "1", "Print"], check=True, timeout=3)
        if not select.select([shutter.stdout], [], [], 5)[0]:
            raise RuntimeError("Print did not generate a capture")
        output = Path(shutter.stdout.readline().strip())
        saved = time.perf_counter()
        running(shutter)
        from PySide6.QtGui import QImage
        img = QImage(str(output))
        assert output.parent == target.parent / "shots" and output.suffix == ".png", output
        assert img.width() == 960 and img.height() == 640 and colors(img.copy(300, 320, 360, 1))
        assert output.stat().st_mode & 0o777 == 0o600
        ids = sp.check_output(["xdotool", "search", "--onlyvisible", "--pid", str(view.pid)],
                              text=True, timeout=3).splitlines()
        sp.run(["xdotool", "windowfocus", "--sync", ids[-1]], check=True, timeout=3)
        sp.run(["xdotool", "key", "ctrl+q"], check=True, timeout=3)
        assert view.wait(timeout=5) == 0
        qt.processEvents()
        assert not colors(desktop.grabWindow(0, 300, 320, 360, 1).toImage())
        return dict(trial=i, launch_ms=round((ready-launched)*1000, 2),
                    print_ms=round((saved-pressed)*1000, 2), size=output.stat().st_size)
    finally:
        stop(view)


def stats(values):
    return dict(median=round(median(values), 2), p95=sorted(values)[math.ceil(len(values)*0.95)-1])


def run(root):
    os.environ.update(LIBGL_ALWAYS_SOFTWARE="1", LP_NUM_THREADS="2", QT_QPA_PLATFORMTHEME="basic",
                      LUNAR_SOLAR_CONFIG=str(root/"lunar.toml"), XDG_CACHE_HOME=str(root/"cache"),
                      XDG_CONFIG_HOME=str(root/"config"), NO_AT_BRIDGE="1",
                      QT_QUICK_BACKEND="software")
    from PySide6.QtGui import QGuiApplication
    qt = QGuiApplication([])
    desktop = qt.primaryScreen()
    image, _ = fixtures()
    shutter = sp.Popen([binpath/"lunar", "capture", "--serve", "--backend", "native",
                        "--directory", root/"shots", "--no-notify", "--no-copy"],
                       stdout=sp.PIPE, text=True)
    try:
        for _ in range(120):
            running(shutter)
            if control_ready(root):
                break
            time.sleep(0.025)
        else:
            raise RuntimeError("capture process did not start")
        results = [sample(qt, desktop, image, shutter, i) for i in range(args.n+1)]
    finally:
        stop(shutter)
    summary = {k: stats([r[k] for r in results[1:]]) for k in ("launch_ms", "print_ms")}
    print(summary)
    if args.report:
        args.report.write_text(json.dumps(dict(samples=results, summary=summary), indent=2)+"\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", type=Path, default=Path("build/bin"))
    parser.add_argument("--n", type=int, default=20)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    if args.n <= 0:
        parser.error("--n must be positive")
    binpath = args.bin.resolve(strict=True)
    with private_display() as root:
        run(root)
