#!/usr/bin/env python3
"""Test real Wayland multi-output selection with nested Sway inside a private Xvfb."""

import argparse
from contextlib import ExitStack
import json
import math
import os
from pathlib import Path
import subprocess as sp
import time

from PySide6.QtGui import QColor, QImage, QPainter
from soak import wait_for, xdo
from x11 import private_display, stop


LEFT = ("#d63547", "#3b63cf", "#23b087", "#f27f34")
RIGHT = ("#3a974e", "#b745ac", "#fab631", "#226398")


def wallpaper(path, colors, width, height):
    image = QImage(width, height, QImage.Format_RGB32)
    w, h = width // 2, height // 2
    painter = QPainter(image)
    for i, color in enumerate(colors):
        painter.fillRect(i % 2 * w, i // 2 * h, w, h, QColor(color))
    painter.end()
    if not image.save(str(path)):
        raise RuntimeError(f"could not create {path}")


def sway(*args):
    return json.loads(sp.check_output(["swaymsg", "-r", *args], timeout=3))


def desktop(root, stack, scale, transform):
    os.environ.update(WLR_BACKENDS="x11", WLR_X11_OUTPUTS="2", WLR_LIBINPUT_NO_DEVICES="1",
                      WLR_RENDERER="pixman", LIBGL_ALWAYS_SOFTWARE="1")
    cfg = root / "sway.conf"
    swapped = transform.endswith(("90", "270"))
    mode = "600x400" if swapped else "600x450"
    right_width = 200 if swapped else 400
    wallpaper(root / "left.png", LEFT, 300, 300)
    wallpaper(root / "right.png", RIGHT, int(right_width * scale), int(300 * scale))
    cfg.write_text(f"""xwayland disable
output X11-1 mode 300x300 position 0 0 bg "{root / 'left.png'}" stretch
output X11-2 mode {mode} scale {scale} transform {transform} position 300 0 bg "{root / 'right.png'}" stretch
""")
    wm = sp.Popen(["sway", "--unsupported-gpu", "-c", cfg], cwd=root)
    stack.callback(stop, wm)
    socket = wait_for(lambda: next(root.glob("sway-ipc.*.sock"), None), "Sway IPC", 10)
    display = wait_for(lambda: next((p for p in root.glob("wayland-*") if p.is_socket()), None),
                       "Wayland socket", 10)
    os.environ.update(SWAYSOCK=str(socket), WAYLAND_DISPLAY=display.name, QT_QPA_PLATFORM="wayland")

    def configured():
        outputs = sway("-t", "get_outputs")
        layout = {o["name"]: (o["rect"], o["scale"], o["transform"]) for o in outputs}
        return layout == {
            "X11-1": (dict(x=0, y=0, width=300, height=300), 1, "normal"),
            "X11-2": (dict(x=300, y=0, width=right_width, height=300), scale, transform),
        }

    wait_for(configured, f"output layout at scale {scale}", 10)
    # Sway initially places both X11 backend windows at 0,0, obscuring the first.
    ids = sp.check_output(["xdotool", "search", "--onlyvisible", "--name", ".*"], text=True, timeout=3)
    for wid in ids.splitlines():
        geometry = sp.check_output(["xdotool", "getwindowgeometry", wid], text=True, timeout=3)
        if f"Geometry: {mode}" in geometry:
            xdo("windowmove", wid, "300", "0")
            return 300 + right_width
    raise RuntimeError(f"no nested Sway output of size {mode}")


def pointer(point, scale, transform):
    x, y = point
    if x >= 300:
        u, v = math.ceil((x - 300) * scale), math.ceil(y * scale)
        w, h = (400, 600) if transform.endswith(("90", "270")) else (600, 450)
        if transform.startswith("flipped"):
            u = w - u
        if transform.endswith("90"):
            u, v = h - v, u
        elif transform.endswith("180"):
            u, v = w - u, h - v
        elif transform.endswith("270"):
            u, v = v, w - u
        x, y = 300 + u, v
    xdo("mousemove", str(x), str(y))
    time.sleep(0.06)


def capture(binary, path, scale, transform, start=None, end=None):
    cmd = [binary, "--no-copy", "--no-notify", "--backend", "native", "--output", path]
    if start:
        cmd.append("--region")
    process = sp.Popen(cmd, stdout=sp.DEVNULL)
    try:
        if start:
            time.sleep(0.4)
            pointer(start, scale, transform)
            # X11's own implicit grab would confine motion events to the first
            # backend window. Press on Sway's seat and move through both outputs.
            sway("seat seat0 cursor press button1")
            try:
                pointer(end, scale, transform)
            finally:
                sway("seat seat0 cursor release button1")
        if process.wait(5):
            raise RuntimeError(f"capture failed: {path.name}")
        return QImage(str(path))
    finally:
        stop(process)


def check(image, name, bounds, desktop_width, scale):
    x, y, width, height = bounds
    ratio = scale if x + width > 300 else 1
    expected = int(width * ratio), int(height * ratio)
    size = image.width(), image.height()
    if size != expected:
        raise RuntimeError(f"{name} {bounds}: expected {expected}, got {size}")
    cols = {0, size[0] // 6, 5 * size[0] // 6, size[0] - 1}
    if x < 300 < x + width:
        seam = int((300 - x) * ratio)
        cols.update((seam - 1, seam))
    for row in (0, size[1] // 4, 3 * size[1] // 4, size[1] - 1):
        for col in sorted(cols):
            gx, gy = x + (col + 0.5) / ratio, y + (row + 0.5) / ratio
            colors, split = (LEFT, 150) if gx < 300 else (RIGHT, (300 + desktop_width) / 2)
            expected_color = colors[2 * (gy >= 150) + (gx >= split)]
            color = image.pixelColor(col, row).name()
            if color != expected_color:
                raise RuntimeError(f"{name} at {col},{row}: expected {expected_color}, got {color}")
    print(f"{name}: {bounds} -> {size}, colors checked", flush=True)


def run(binary, scale, transform):
    with private_display() as root, ExitStack() as stack:
        width = desktop(root, stack, scale, transform)
        time.sleep(0.35)
        print(f"left: 1x, right: {scale}x, transform: {transform}", flush=True)
        full = capture(binary, root / "desktop.png", scale, transform)
        check(full, "desktop", (0, 0, width, 300), width, scale)
        for name, start, end in [
            ("left", (30, 70), (269, 229)),
            ("right", (320, 70), (width - 21, 229)),
            ("spanning", (210, 70), (389, 229)),
            ("reverse", (389, 229), (210, 70)),
        ]:
            image = capture(binary, root / f"crop-{name}.png", scale, transform, start, end)
            a, b = sorted((start[0], end[0]))
            c, d = sorted((start[1], end[1]))
            check(image, name, (a, c, b - a + 1, d - c + 1), width, scale)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", type=Path, default=Path("build/bin"))
    args = parser.parse_args()
    binary = (args.bin / "solar-capture").resolve(strict=True)
    for transform in ("normal", "180", "flipped", "flipped-180"):
        run(binary, 1.5, transform)
    for transform in ("90", "270", "flipped-90", "flipped-270"):
        run(binary, 2, transform)


if __name__ == "__main__":
    main()
