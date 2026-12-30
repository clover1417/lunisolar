#!/usr/bin/env python3
"""Pass the CLI's playback session to the real offscreen viewer and check decoded frames."""
from pathlib import Path
import argparse
import json
import os
import re
import shutil
import subprocess as sp
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--bin", type=Path, default=Path("build/bin"))
parser.add_argument("--report", type=Path)
args = parser.parse_args()
binary = args.bin.resolve(strict=True)
dest = args.report.resolve() if args.report else None


def movie():
    # One color per second, lossless at 20 fps. No audio stream or speakers.
    palette = [(219, 34, 32), (30, 226, 97), (65, 97, 211),
               (252, 205, 47), (203, 34, 195), (26, 210, 220)]
    data = b"".join(bytes(rgb) * (160*90*20) for rgb in palette)
    sp.run(["ffmpeg", "-v", "error", "-nostdin", "-f", "rawvideo", "-pixel_format", "rgb24",
            "-s", "160x90", "-framerate", "20", "-i", "-", "-threads", "1", "-c:v", "ffv1",
            "-g", "1", "test colors.mkv"], input=data, check=True, timeout=10)
    return palette


def seen(palette):
    color = sp.check_output(["ffmpeg", "-v", "error", "-nostdin", "-filter_threads", "1",
                             "-i", "screen.png", "-vf", "crop=32:32,scale=1:1",
                             "-pix_fmt", "rgb24", "-f", "rawvideo", "-"], timeout=6)
    assert len(color) == 3
    scores = [sum(abs(a-b) for a,b in zip(rgb, color)) for rgb in palette]
    if min(scores) > 40:
        raise ValueError(f"missing video frame, center RGB {tuple(color)}")
    return scores.index(min(scores))


cases = [
    ("paused", 400, " --start 00:02.25 --pause --volume 53 --speed 1.25 --fit 560x480", 2.20, 2.32),
    ("half", 1000, "--start 1 --speed 0.5", 1.30, 1.85),
    ("double", 850, "--start 1.5 --speed 2", 2.90, 3.70),
    ("limited", 1300, "--start 1.5 --end 2.6", 2.40, 2.70),
    ("length", 1200, "--start 0.8 --length 0.7", 1.35, 1.58),
    ("backward", 1100, "--reverse --start 0:01 --end 4.5", 3.05, 3.70),
    ("backward_end", 1400, "--reverse --start 1.4 --length 0.9", 1.30, 1.56),
    ("loop", 1600, "--loop 2..3", 2.20, 2.90),
    ("reverse_loop", 1600, "--reverse --loop 1.1..2.1", 1.15, 1.95),
]


class OffTime(AssertionError):
    pass


def probe(palette, label, interval, flags, lower, upper):
    options = flags.split()
    handle = sp.run([binary/"lunar", "play", "test colors.mkv", "--mpv", "hwdec=no", *options],
                    capture_output=True, check=True, timeout=5)
    session = json.loads(handle.stdout)
    p = sp.run([binary/"lunar-gui", "--probe-ms", str(interval), "--snapshot", "screen.png",
                "test colors.mkv"], capture_output=True, timeout=22, text=True,
               env=dict(os.environ, LUNAR_SESSION=json.dumps(session)))
    if p.returncode or "qrc:/" in p.stderr or "mpv:" in p.stderr:
        raise RuntimeError(f"viewer status {p.returncode}: {p.stderr[-500:]}")
    data = json.loads(p.stdout.splitlines()[-1])
    sec = data["seconds"]
    color = seen(palette)
    message = f"{sec:.3f} s, color {color}, speed {data['speed']}, volume {data['volume']}"
    print(f"{label}: {message}", flush=True)
    if not lower <= sec <= upper:
        raise OffTime(f"expected playhead in [{lower}, {upper}], got {sec}")
    assert color-0.1 <= sec < color+1.1, f"frame and playhead mismatch: {message}"
    assert data["reverse"] == ("--reverse" in options), data
    assert data["speed"] == float(session["options"]["speed"]), data
    assert data["volume"] == float(session["options"]["volume"]), data
    if label == "paused":
        # Verify the visible timeline as well as the decoder's playhead.
        rail = sp.check_output([
            "ffmpeg", "-v", "error", "-nostdin", "-filter_threads", "1", "-i", "screen.png",
            "-vf", "crop=528:4:16:395", "-pix_fmt", "rgb24", "-f", "rawvideo", "-"
        ], timeout=6)
        progress = {i // 3 % 528 for i in range(0, len(rail), 3)
                    if all(abs(value - expected) < 16
                           for value, expected in zip(rail[i:i + 3], (185, 174, 255)))}
        last = max(progress, default=-1)
        assert len(progress) >= last * .9, "playhead visible without the played portion of the rail"
        assert abs(last / 528 - sec / data["length"]) < .035, (
            f"visible timeline ends at {last}/528 but playback is at {sec}/{data['length']}")
    if "--fit" in options:
        assert re.search(r"Lunar frame 560x480 ", p.stdout), p.stdout
    return {**data, "color": color}


def run():
    palette = movie()
    # The provider prints the exact session created by the Rust launcher, without involving a shell.
    config = Path("config.toml")
    config.write_text('[providers]\nplayback="session"\n[extensions.session]\ncommand='
                      + json.dumps(shutil.which("python3")) + '\nargs='
                      + json.dumps(["-c", "import os; print(os.environ['LUNAR_SESSION'])"]) + '\n')
    records = {}
    for case in cases:
        try:
            try:
                records[case[0]] = probe(palette, *case)
            except OffTime as e:
                # A shared machine can freeze for most of a second. A real bug comes back.
                print(f"{case[0]}: {e}, it has to be right twice in a row now", flush=True)
                probe(palette, *case)
                records[case[0]] = probe(palette, *case)
        except Exception as e:
            print(f"{case[0]}: FAIL {e}", flush=True)
            records[case[0]] = {"error": repr(e)}
    if dest:
        dest.write_text(json.dumps(records, indent=2)+"\n")
    return int(any("error" in v for v in records.values()))


# libmpv rejects regional number formats, and containers usually run with the C locale.
locales = sp.check_output(["locale", "-a"], text=True, timeout=5).split()
regional = next((n for n in locales if not n.startswith(("C", "POSIX"))), None)
if regional:
    os.environ.pop("LC_ALL", None)
    os.environ["LC_NUMERIC"] = regional
print(f"number locale: {regional or 'C only'}", flush=True)

with tempfile.TemporaryDirectory(prefix="lunar-playback-") as td:
    os.chdir(td)
    for key in ("DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY", "LUNAR_SESSION", "QT_SCALE_FACTOR",
                "QT_SCREEN_SCALE_FACTORS", "QT_QUICK_BACKEND"):
        os.environ.pop(key, None)
    os.environ.update(HOME=td, XDG_CONFIG_HOME=td, XDG_RUNTIME_DIR=td, XDG_CACHE_HOME=td,
                      QT_QPA_PLATFORM="offscreen", QT_IM_MODULE="compose", QT_FORCE_STDERR_LOGGING="1",
                      QT_QPA_PLATFORMTHEME="basic", DBUS_SESSION_BUS_ADDRESS="unix:path=/dev/null",
                      LUNAR_SOLAR_CONFIG=str(Path(td)/"config.toml"))
    raise SystemExit(run())
