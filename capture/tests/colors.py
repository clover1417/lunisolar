"""Record a private X11 display and check both H.264 metadata and decoded RGB."""
import json
import os
from pathlib import Path
import subprocess as sp
import sys
import time

from x11 import private_display, stop

worker = Path(sys.argv[1] if len(sys.argv) > 1 else "build/bin/solar-record").resolve(strict=True)
colors = [(0, 0, 0), (255, 255, 255), (200, 100, 20), (56, 113, 252), (12, 214, 85)]


def paint(rgb):
    sp.run(["xsetroot", "-solid", "#%02x%02x%02x" % rgb], check=True, timeout=5)


with private_display("320x240") as root:
    movie = root / "colors.mp4"
    paint(colors[0])
    proc = sp.Popen([worker, "--software", "--codec", "h264", "--sound", "off", "--mic", "off",
                     "--no-indicator", "--no-notify", "--no-inhibit", "--fps", "20", "--output", movie])
    try:
        deadline = time.monotonic() + 20
        while proc.poll() is None and time.monotonic() < deadline:
            if (root / "solar-record.sock").exists():
                status = sp.check_output([worker, "status"], timeout=5)
                if json.loads(status)["ms"] >= 300:
                    break
            time.sleep(.05)
        else:
            raise RuntimeError(f"Recording failed to start: {proc.poll()}")
        for rgb in colors[1:]:
            paint(rgb)
            time.sleep(.4)
        sp.run([worker, "stop"], check=True, timeout=10)
        assert proc.wait(timeout=10) == 0
    finally:
        stop(proc)

    verifier = None
    if "--viewer" in sys.argv:
        snapshot = root / "playback.png"
        env = dict(os.environ, QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
        frame = sp.check_output([worker.with_name("lunar-gui"), "--snapshot", snapshot, "--smoke", movie],
                                env=env, timeout=20, text=True)
        assert "ready_ms=" in frame and snapshot.stat().st_size, frame
        print(frame.strip())
        # Use the same real OpenH264 for the independent command line decoder
        # on systems with noopenh264. Neither app inherits the verifier path.
        verifier = dict(os.environ, LD_LIBRARY_PATH=str(worker.parents[1] / "lib/lunar"))
    info = sp.check_output(["ffprobe", "-v", "error", "-show_streams", "-of", "json", movie],
                           timeout=10, env=verifier)
    stream, = json.loads(info)["streams"]
    for key, value in {"color_space": "bt709", "color_range": "tv", "color_transfer": "bt709",
                       "color_primaries": "bt709", "codec_name": "h264"}.items():
        assert stream.get(key) == value, (key, stream.get(key))
    frames = sp.check_output(["ffmpeg", "-v", "error", "-xerror", "-i", movie, "-vf", "crop=8:8:32:32",
                              "-pix_fmt", "rgb24", "-f", "rawvideo", "-"], timeout=10, env=verifier)
    samples = [tuple(frames[i:i+3]) for i in range(0, len(frames), 8 * 8 * 3)]
    for expected in colors:
        def error(seen):
            return max(abs(a - b) for a, b in zip(seen, expected))
        best = min(samples, key=error)
        print(expected, "decoded as", best)
        assert sum(error(sample) <= 6 for sample in samples) >= 2, (expected, samples)
