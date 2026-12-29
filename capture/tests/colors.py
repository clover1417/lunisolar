"""Check H.264 colors and recovery after SIGKILL on a private X11 display."""
from itertools import cycle
import json
import os
from pathlib import Path
import signal
import struct
import subprocess as sp
import sys
import time

from x11 import private_display, stop

worker = Path(sys.argv[1] if len(sys.argv) > 1 else "build/bin/solar-record").resolve(strict=True)
colors = [(0, 0, 0), (255, 255, 255), (200, 100, 20), (56, 113, 252), (12, 214, 85)]


def paint(rgb):
    sp.run(["xsetroot", "-solid", "#%02x%02x%02x" % rgb], check=True, timeout=5)


def record(movie):
    return sp.Popen([worker, "--software", "--codec", "h264", "--sound", "off", "--mic", "off",
                     "--no-indicator", "--no-notify", "--no-inhibit", "--fps", "20", "--output", movie])


def decode(movie, verifier):
    result = sp.run(["ffmpeg", "-v", "error", "-xerror", "-i", movie, "-vf", "crop=8:8:32:32",
                     "-fps_mode", "passthrough", "-pix_fmt", "rgb24", "-f", "rawvideo", "-"],
                    capture_output=True, timeout=10, env=verifier)
    if result.returncode or result.stderr:
        raise RuntimeError(f"{movie.name}: ffmpeg exited {result.returncode}: {result.stderr.decode()}")
    frames = result.stdout
    stride = 8 * 8 * 3
    if not frames or len(frames) % stride:
        raise RuntimeError(f"{movie.name}: incomplete RGB output ({len(frames)} bytes)")
    return [tuple(frames[i:i+3]) for i in range(0, len(frames), stride)]


def boxes(data):
    offset = 0
    while offset + 8 <= len(data):
        size, kind = struct.unpack_from(">I4s", data, offset)
        if size < 8 or offset + size > len(data):
            return  # The next box may still be in the writer's buffer.
        payload = data[offset+8:offset+size]
        if kind in (b"moov", b"trak", b"mdia", b"minf", b"stbl", b"moof", b"traf"):
            yield from boxes(payload)
        else:
            yield kind, payload
        offset += size


def fragment_samples(movie):
    # This recording has one video track. Hybrid MP4/MOV puts the first
    # samples in stsz and later runs in trun. Count only complete media data.
    counts = []
    pending = 0
    for kind, payload in boxes(movie.read_bytes()):
        if kind == b"stsz":
            pending += struct.unpack_from(">I", payload, 8)[0]
        elif kind == b"trun":
            pending += struct.unpack_from(">I", payload, 4)[0]
        elif kind == b"mdat" and pending:
            counts.append(pending)
            pending = 0
    return counts


def interrupted(movie, verifier):
    proc = record(movie)
    try:
        deadline = time.monotonic() + 20
        for rgb in cycle(colors):
            if proc.poll() is not None:
                raise RuntimeError(f"{movie.name}: recorder exited {proc.returncode} before SIGKILL")
            written = fragment_samples(movie) if movie.exists() else []
            if len(written) >= 4:
                break
            if time.monotonic() >= deadline:
                raise TimeoutError(f"{movie.name}: only these fragments reached disk: {written}")
            paint(rgb)
            time.sleep(.1)
        proc.kill()
        if proc.wait(timeout=10) != -signal.SIGKILL:
            raise RuntimeError(f"{movie.name}: expected SIGKILL, got exit status {proc.returncode}")
    finally:
        stop(proc)

    # Another fragment may have landed between reading the file and SIGKILL.
    saved = fragment_samples(movie)
    if saved[:len(written)] != written:
        raise RuntimeError(f"{movie.name}: fragments changed after SIGKILL: {written} -> {saved}")
    decoded = len(decode(movie, verifier))
    if decoded != sum(saved):
        raise RuntimeError(f"{movie.name}: decoded {decoded} frames, expected {sum(saved)} from {saved}")
    print(f"{movie.name}: decoded all {decoded} frames from {len(saved)} fragments after SIGKILL")


with private_display("320x240") as root:
    movie = root / "colors.mp4"
    paint(colors[0])
    proc = record(movie)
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
    samples = decode(movie, verifier)
    for expected in colors:
        def error(seen):
            return max(abs(a - b) for a, b in zip(seen, expected))
        best = min(samples, key=error)
        print(expected, "decoded as", best)
        assert sum(error(sample) <= 6 for sample in samples) >= 2, (expected, samples)

    for extension in ("mp4", "mov"):
        interrupted(root / f"interrupted.{extension}", verifier)
