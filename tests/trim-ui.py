#!/usr/bin/env python3
"""Drive Lunar's trim controls on a private desktop and compare decoded video and audio."""

import argparse
from array import array
from fractions import Fraction
import json
import os
from pathlib import Path
import subprocess as sp
import tempfile
import time

from desktops.run import capture, running, screen


def output(*args, data=None):
    return sp.check_output(args, timeout=20, input=data)


def fixture(path):
    # Frame IDs survive lossy export. Each second has a distinct test tone.
    frames = b"".join(bytes(210 if i & (1 << bit) else 30 for bit in range(8)) * 2
                      for i in range(192))
    output("ffmpeg", "-v", "error", "-f", "rawvideo", "-pix_fmt", "gray", "-s", "8x2",
           "-framerate", "24", "-i", "-", "-f", "lavfi", "-i",
           "aevalsrc=0.4*sin(2*PI*(300+100*floor(t))*t):s=48000:d=8",
           "-vf", "scale=640:360:flags=neighbor,format=yuv420p", "-c:v", "ffv1", "-g", "1",
           "-c:a", "pcm_s16le", path, data=frames)


def frame_ids(path, crop=""):
    raw = output("ffmpeg", "-v", "error", "-i", path, "-vf", crop + "scale=8:2:flags=neighbor",
                 "-pix_fmt", "gray", "-fps_mode", "passthrough", "-f", "rawvideo", "-")
    return [sum((raw[i+b] > 120) << b for b in range(8)) for i in range(0, len(raw), 16)]


def decode(path):
    probe = json.loads(output("ffprobe", "-v", "error", "-show_entries",
                              "format=duration:stream=codec_type,codec_name,width,height,avg_frame_rate,sample_rate",
                              "-of", "json", path))
    video = next(s for s in probe["streams"] if s["codec_type"] == "video")
    audio = next(s for s in probe["streams"] if s["codec_type"] == "audio")
    ids = frame_ids(path)
    samples = array("h", output("ffmpeg", "-v", "error", "-i", path, "-ac", "1", "-f", "s16le", "-"))
    tones = []
    for start in range(12000, len(samples) - 24000, 48000):
        section = samples[start:start+24000]
        tones.append(2 * sum(a <= 0 < b for a, b in zip(section, section[1:])))
    print(path.name, video, audio, probe["format"], len(ids), "frames", ids[:1], ids[-1:],
          len(samples), "samples", tones, "Hz", flush=True)
    assert (video["width"], video["height"], Fraction(video["avg_frame_rate"])) == (640, 360, 24)
    assert audio["sample_rate"] == "48000"
    return ids, tones, float(probe["format"]["duration"]), len(samples)


def check(path, source, start, end):
    frames, tones, seconds, samples = decode(path)
    assert frames == source[0][start*24:end*24], "wrong video frames"
    assert abs(seconds - (end-start)) <= 1/24, "wrong container duration"
    assert abs(samples - (end-start)*48000) <= 1024, "wrong audio duration"
    assert len(tones) == end-start
    assert all(abs(a-b) <= 2 for a, b in zip(tones, source[1][start:end])), "wrong audio interval"


def exercise(binary, directory, mode, width):
    height = 360 if width == 480 else 800
    label = f"{mode}-{width}"
    movie = Path.home() / f"{label}.mkv"
    target = movie.with_name(movie.stem + "-edit.mp4")
    fixture(movie)
    original = movie.read_bytes()
    expected = decode(movie)
    assert expected[0] == list(range(192))
    log = directory / f"{label}.log"
    fit = ["--fit", "480x360"] if width == 480 else ["--fullscreen"]
    with log.open("wb") as events:
        process = sp.Popen([binary / "lunar", "play", movie, "--start", "2", "--pause",
                            "--mpv", "ao=null", *fit], stdout=events, stderr=events)
    try:
        for _ in range(150):
            running(process)
            result = sp.run(["xdotool", "search", "--onlyvisible", "--pid", str(process.pid)],
                            text=True, capture_output=True, timeout=3)
            if result.returncode == 0:
                break
            time.sleep(.05)
        else:
            raise RuntimeError(log.read_text())
        wid = result.stdout.splitlines()[-1]
        output("xdotool", "windowactivate", "--sync", wid)
        time.sleep(.9)
        geometry = output("xdotool", "getwindowgeometry", "--shell", wid).decode().splitlines()
        assert f"WIDTH={width}" in geometry and f"HEIGHT={height}" in geometry, geometry
        bounds = dict(entry.split("=", 1) for entry in geometry)
        center = f"crop={width}:2:{bounds['X']}:{int(bounds['Y']) + height//2},"

        def key(*keys):
            output("xdotool", "key", "--clearmodifiers", *keys)
            time.sleep(.28)

        def snap(state):
            path = directory / f"{label}-{state}.png"
            capture(binary, path)
            return path

        def drag(start, end):
            y = str(height - 83)
            output("xdotool", "mousemove", "--window", wid, str(start), y, "mousedown", "1",
                   "sleep", ".06", "mousemove", "--window", wid, str(end), y, "sleep", ".06", "mouseup", "1")
            time.sleep(.18)

        key("ctrl+e")
        snap("opened")
        if mode == "drag":
            edge = 16 if width == 480 else 28
            quarter = (width - 2 * edge) // 4
            drag(edge, edge + quarter)
            drag(width - edge, width - edge - quarter)
        else:
            key("i")
            key("Right")
            key("o")
        snap("selected")
        key("space")
        playing = snap("preview")
        time.sleep(.25)
        key("space")
        paused = snap("paused")
        key("ctrl+s")
        snap("dialog")
        key("Return")
        for _ in range(200):
            if target.exists():
                break
            running(process)
            time.sleep(.05)
        snap("result")
        assert target.is_file(), log.read_text()
        assert original == movie.read_bytes(), "source changed"
        check(target, expected, 2, 6 if mode == "drag" else 7)
        first, second = frame_ids(playing, center)[0], frame_ids(paused, center)[0]
        assert 48 <= first < second < 144, f"preview frames {first}, {second} outside clip or stalled"
        assert "qrc:/" not in log.read_text(), log.read_text()
        print("PASS", label, flush=True)
    finally:
        process.terminate()
        process.wait(timeout=5)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", type=Path, default=Path("build/bin"))
    parser.add_argument("--out", type=Path, default=Path("trim-results"))
    args = parser.parse_args()
    if os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY"):
        parser.error("run without an existing display in a disposable session")
    binary = args.bin.resolve(strict=True)
    args.out.mkdir(exist_ok=True, parents=True)
    directory = Path(tempfile.mkdtemp(dir=args.out.resolve(), prefix="trim-"))
    print(directory, flush=True)
    with tempfile.TemporaryDirectory(prefix="lunar-trim-") as home:
        os.environ.update(HOME=home, XDG_RUNTIME_DIR=home, XDG_CONFIG_HOME=home, XDG_CACHE_HOME=home,
                          XDG_DATA_HOME=home, LUNAR_SOLAR_CONFIG=str(Path(home)/"lunar.toml"),
                          QT_FORCE_STDERR_LOGGING="1", QT_IM_MODULE="compose", NO_AT_BRIDGE="1",
                          LIBGL_ALWAYS_SOFTWARE="1", LP_NUM_THREADS="2",
                          DBUS_SESSION_BUS_ADDRESS=f"unix:path={home}/no-session-bus")
        sessions, _ = screen("openbox")
        failures = []
        try:
            for mode in ("drag", "keys"):
                for width in (480, 1280):
                    try:
                        exercise(binary, directory, mode, width)
                    except Exception as error:
                        print("FAIL", mode, width, repr(error), flush=True)
                        failures.append((mode, width))
        finally:
            for session in sessions:
                session.terminate()
                session.wait(timeout=5)
        assert not failures, failures


if __name__ == "__main__":
    main()
