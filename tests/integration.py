#!/usr/bin/env python3
"""Isolated CLI and pixel-level integration checks. No connection to a real desktop."""
from pathlib import Path
import json
import os
import re
import shutil
import struct
import subprocess as sp
import sys
import tempfile

BIN = Path(sys.argv[1]).resolve()
GUI, VIDEO, CAPTURE, TEXT, EXPORT, TERMINAL = (bool(int(i)) for i in sys.argv[2:])
LUNAR = BIN / "lunar"
count = 0


def run(*args, data=None, success=True, env=None, timeout=25):
    global count
    res = sp.run(args, input=data or b"", capture_output=True, timeout=timeout, env=env)
    log = res.stderr.decode(errors="replace")
    if (res.returncode == 0) != success or res.returncode < 0 or "qrc:/" in log:
        raise AssertionError(f"{args} returned {res.returncode}: {log}")
    count += 1
    return res.stdout


def cli(*args, **kwargs):
    return run(LUNAR, *args, **kwargs).decode()


def ff(*args, data=None):
    return run("ffmpeg", "-v", "error", "-nostdin", "-filter_threads", "1", *args, data=data)


def pixels(image):
    return ff("-i", image, "-vf", "scale=80:80", "-frames:v", "1", "-pix_fmt", "rgb24", "-f", "rawvideo", "-")


def verify_colors(png, mirrored=False):
    b = pixels(png)
    red = teal = 0
    for i, (r, g, blue) in enumerate(struct.iter_unpack("BBB", b)):
        if (i % 80 < 40) != mirrored:
            red += r > 170 and g < 92 and blue < 140
        else:
            teal += r < 80 and g > 150 and blue > 128
    assert min(red, teal) > 350, (png, red, teal)


def media():
    left = bytes((235, 37, 70))
    right = bytes((22, 204, 158))
    row = left * 160 + right * 160
    ppm = b"P6\n320 180\n255\n" + row * 180
    Path("color.ppm").write_bytes(ppm)
    ff("-i", "color.ppm", "-frames:v", "1", "red & green.png")
    if EXPORT or VIDEO:
        alt = right * 160 + left * 160
        ff("-f", "rawvideo", "-pix_fmt", "rgb24", "-s", "320x180", "-framerate", "12",
           "-i", "-", "-c:v", "ffv1", "movie.mkv", data=(row * 180) * 12 + (alt * 180) * 12)
    return Path("red & green.png")


def smoke(file, options=None, data=None, check=True):
    env = dict(os.environ, LUNAR_SESSION=json.dumps(options or {}))
    target = Path("frame.png")
    target.unlink(missing_ok=True)
    output = run(BIN / "lunar-gui", "--snapshot", target, "--smoke", file, data=data, env=env)
    assert b"platform=offscreen" in output and re.search(rb"ready_ms=\d+", output)
    if check:
        verify_colors(target)


def check_config():
    assert not Path("config.toml").exists()
    cli("config", "init")
    cli("config", "check")
    cli("config", "init", success=False)
    cli("modules", "disable", "comparison", "extensions")
    assert "disabled" in cli("modules")
    cli("compare", "invalid", "invalid", success=False)
    cli("modules", "enable", "comparison", "extensions")
    table = {m["module"]: m for m in json.loads(cli("modules", "list", "--json"))}
    assert table["terminal"]["installed"] == TERMINAL
    assert table["export"]["installed"] == EXPORT
    assert table["comparison"]["installed"] == GUI
    assert table["playback"]["installed"] == (GUI and VIDEO)
    assert "# lunar modules disable" in Path("config.toml").read_text()
    cli("modules", "disable", "misspelled", success=False)
    cli("play", "missing", "--loop", "9:1", success=False)
    cli("open", "--speed", "NaN", success=False)
    cli("open", "--mpv", "vo=image", success=False)
    cli("open", "nonexistent.png", success=False)


def check_extensions(image):
    config = Path("config.toml")
    original = config.read_text()
    config.write_text(f"""
[providers]
ocr = "custom"
open = "custom"
[extensions.custom]
command = "{shutil.which('printf')}"
args = ["%s\\\\n"]
[hooks]
on_image_open = ["custom"]
""")
    cli("config", "check")
    assert cli("ocr", image).strip() == str(image.resolve())
    assert cli("open", image).strip() == str(image.resolve())
    assert cli("hook", "on_image_open", image).strip() == str(image)
    name = "$(echo hello) ; /bin/false"
    assert cli("run", "custom", "--", name).strip() == name
    cli("modules", "disable", "extensions")
    cli("run", "custom", success=False)
    config.write_text(original)


def export_tests(image):
    original = image.read_bytes()
    cli("export", image, "flip.png", "--mirror")
    verify_colors("flip.png", mirrored=True)
    cli("export", image, "out.png", "--rotate", "90", "--resize", "72x128")
    assert struct.unpack(">II", Path("out.png").read_bytes()[16:24]) == (72, 128)
    cli("export", image, image, success=False)
    assert image.read_bytes() == original
    cli("export", image, "fail.png", "--crop", "1,wrong", success=False)
    cli("export", "movie.mkv", "no.mkv", "--copy", "--reverse", success=False)
    cli("export", "movie.mkv", "reverse.mkv", "--video-codec", "ffv1", "--reverse", "--speed", "2")
    verify_colors("reverse.mkv", mirrored=True)
    cli("export", "movie.mkv", "trim.mkv", "--start", "0:01.1", "--length", "0.7", "--video-codec", "ffv1")
    verify_colors("trim.mkv", mirrored=True)
    cli("export", "movie.mkv", "copy.mkv", "--copy")
    verify_colors("copy.mkv")
    cli("export", "movie.mkv", "late.png", "--start", "1.4")
    verify_colors("late.png", mirrored=True)
    cli("export", image, "bad-output.png", "--video-codec", "missing-encoder", success=False)
    assert not list(Path.cwd().glob(".lunar-*")) and not Path("bad-output.png").exists()


def suite():
    check_config()
    image = media()
    check_extensions(image)
    assert json.loads(cli("info", image, "--json"))["streams"][0]["width"] == 320
    if CAPTURE:
        help_text = cli("capture", "--help")
        assert "--hold-ms" in help_text and "--setup" in help_text
        cli("capture", "--setup", "--region", success=False)
        cli("capture", "--setup", "--input", image, success=False)
        cli("capture", "--setup", "--output", "no-setup.png", success=False)
        assert not Path("no-setup.png").exists()
        cli("capture", "--input", image, "--output", "saved.png", "--no-copy", "--no-notify")
        verify_colors("saved.png")
        cli("capture", "--input", image, "--output", "saved.png", "--no-copy", "--no-notify", success=False)
    if TEXT:
        line = "Học tiếng Việt · 日本語 · العربية"
        Path("sub.srt").write_text(f"1\n00:00:00,000 --> 00:00:01,500\n{line}\n\n")
        assert line in cli("ocr", "sub.srt")
    if GUI:
        smoke(image)
        # A finished load must leave the two solid-color center patches unobstructed.
        for edge in ("iw/2-24", "iw/2+6"):
            patch = ff("-i", "frame.png", "-vf", f"crop=18:48:{edge}:ih/2-24",
                       "-frames:v", "1", "-pix_fmt", "rgb24", "-f", "rawvideo", "-")
            for channel in range(3):
                samples = patch[channel::3]
                assert max(samples) - min(samples) < 8, "overlay left over loaded pixels"
        smoke("-", {"edit": True, "fit": "940x620"}, image.read_bytes())
        if VIDEO:
            smoke("movie.mkv", {"options": {"pause": "yes", "hwdec": "no"}})
        bad = Path("broken.png")
        bad.write_bytes(b"not a png")
        run(BIN / "lunar-gui", "--smoke", bad, success=False)
    if EXPORT:
        export_tests(image)
    if TERMINAL:
        assert "--reverse" in cli("tui", "--help")


with tempfile.TemporaryDirectory(prefix="lunar-tests-") as td:
    os.chdir(td)
    for k in ("DISPLAY", "WAYLAND_DISPLAY", "LUNAR_SESSION", "XAUTHORITY", "QT_QUICK_BACKEND", "XDG_CURRENT_DESKTOP"):
        os.environ.pop(k, None)
    os.environ.update(HOME=td, XDG_CACHE_HOME=td, XDG_DATA_HOME=td, XDG_CONFIG_HOME=td,
                      XDG_RUNTIME_DIR=td, LUNAR_SOLAR_CONFIG=str(Path(td, "config.toml")),
                      QT_QPA_PLATFORM="offscreen", QT_IM_MODULE="compose", QT_FORCE_STDERR_LOGGING="1",
                      DBUS_SESSION_BUS_ADDRESS="unix:path=/dev/null", QT_QPA_PLATFORMTHEME="basic")
    suite()
print(f"{count} integration commands passed")
