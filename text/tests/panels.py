"""Check live OCR on a 1920 x 1080 desktop with four dense panels."""
import argparse
import ctypes as ct
import json
from pathlib import Path
import random
import subprocess
import tempfile

from smoke import c

WIDTH, HEIGHT = 1920, 1080
PANELS = [(x, y) for y in (20, 540) for x in (35, 965)]

c.cairo_image_surface_create_for_data.argtypes = [ct.c_void_p] + [ct.c_int] * 4
c.cairo_image_surface_create_for_data.restype = ct.c_void_p
c.cairo_rectangle.argtypes = [ct.c_void_p] + [ct.c_double] * 4
c.cairo_rectangle.restype = None
c.cairo_fill.argtypes = [ct.c_void_p]
c.cairo_fill.restype = None


def fixture(path, theme):
    rng = random.Random(307)
    pixels = bytearray([24]) * (WIDTH * HEIGHT * 4)
    noisy = theme in ("noise", "noise-icons", "light")
    grid = theme == "table"
    background = (.98,) * 3 if theme == "light" else (.15,) * 3
    foreground = (.08,) * 3 if theme == "light" else (.95, .95, .97)
    if noisy:
        for left, top in PANELS:
            for y in range(top, top + 480):
                start = (y * WIDTH + left) * 4
                values = rng.randbytes(890)
                for channel in range(3):
                    pixels[start + channel:start + 890 * 4:4] = values
    data = (ct.c_ubyte * len(pixels)).from_buffer(pixels)
    surface = c.cairo_image_surface_create_for_data(data, 1, WIDTH, HEIGHT, WIDTH * 4)
    ctx = c.cairo_create(surface)

    def rectangle(x, y, width, height, color):
        c.cairo_set_source_rgb(ctx, *color)
        c.cairo_rectangle(ctx, x, y, width, height)
        c.cairo_fill(ctx)

    markers = set()
    c.cairo_select_font_face(ctx, b"Adwaita Sans", 0, 0)
    c.cairo_set_font_size(ctx, 14)
    for left, top in PANELS:
        if grid:
            rectangle(left, top, 890, 480, (.2,) * 3)
            for y in range(top, top + 480, 23):
                rectangle(left, y, 890, 1, (.7,) * 3)
            for x in range(left, left + 890, 410):
                rectangle(x, top, 1, 480, (.7,) * 3)
        else:
            rectangle(left + 12, top + 12, 866, 456, background)
        for offset in (0, 410 if grid else 427):
            for n in range(20):
                x, y = left + offset + 48, top + n * 23 + (17 if grid else 30)
                if theme == "noise-icons":
                    rectangle(x - 25, y - 13, 14, 14, [rng.uniform(.31, .98) for _ in range(3)])
                    rectangle(x - 22, y - 10, 6, 6, (.96,) * 3)
                c.cairo_set_source_rgb(ctx, *foreground)
                c.cairo_move_to(ctx, x, y)
                c.cairo_show_text(ctx, f"Marker {n:02}  Open the photo album".encode())
                markers.add((x, y))
    c.cairo_destroy(ctx)
    assert c.cairo_surface_write_to_png(surface, bytes(path)) == 0
    c.cairo_surface_destroy(surface)
    return markers


def measure(binary, path, markers):
    data = subprocess.check_output([binary, "--live", path], input=b"", timeout=30)
    layout, *rows, done = (json.loads(line) for line in data.splitlines())
    assert (layout["width"], layout["height"]) == (WIDTH, HEIGHT)
    assert done == {"done": True}
    assert sorted(row["line"] for row in rows) == list(range(len(layout["lines"])))
    # Count each printed label at most once, even if the detector returns nested lines.
    found = set()
    for row in rows:
        for word in row["words"]:
            if word["text"] != "Marker" or not 30 <= word["width"] <= 64:
                continue
            x = word["x"] + word["width"] / 2
            y = word["y"] + word["height"] / 2
            for left, baseline in markers:
                if left <= x < left + 64 and baseline - 16 <= y < baseline + 3:
                    found.add((left, baseline))
                    break
    return found


def run(binary):
    failed = []
    with tempfile.TemporaryDirectory(prefix="lunar-panels-") as tmp:
        path = Path(tmp) / "panels.png"
        for theme in ("flat", "noise", "noise-icons", "table", "light"):
            markers = fixture(path, theme)
            found = measure(binary, path, markers)
            missing = sorted(markers - found)
            print(f"{theme}: {len(found)}/{len(markers)} markers", flush=True)
            if missing:
                failed.append(f"{theme}: {len(missing)} missing, first at {missing[0]}")
    assert not failed, f"Missing panel text: {failed}"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    run(parser.parse_args().binary)
