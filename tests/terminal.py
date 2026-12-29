#!/usr/bin/env python3
"""Run the real Lunar browser and mpv on a private PTY with generated test media."""

import argparse
import fcntl
from itertools import groupby
import os
from pathlib import Path
import pty
import re
import resource
import select
import signal
import struct
import subprocess as sp
import tempfile
import termios
import time


FRAME_COLORS = ("ff0000", "00ff00", "0000ff", "ffff00")


def session():
    os.setsid()
    fcntl.ioctl(0, termios.TIOCSCTTY, 0)
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))


def read_until(fd, proc, expected=None):
    deadline = time.monotonic() + 12
    data = bytearray()
    while time.monotonic() < deadline:
        if not select.select([fd], [], [], 0.05)[0]:
            if proc.poll() is not None:
                break
            continue
        data.extend(os.read(fd, 65536))
        if expected and expected in data:
            return data
    if expected or proc.poll() is None:
        raise RuntimeError(f"missing {expected or 'exit'}: {data[-240:]!r}")
    return data


def viewport(data, driver):
    if driver == "tct":
        # Count rendered cells on each cursor-addressed row, ignoring status text.
        parts = re.split(rb"\x1b\[(\d+);\d+f", data)
        widths = {row: line.count(b"48;2;") for row, line in zip(parts[1::2], parts[2::2])
                  if b"48;2;" in line}
        width, height = max(widths.values(), default=0), len(widths)
        limits = 48, 12  # 240x144 pixels in a 340x192, 68x16 PTY.
    else:
        pattern = (rb"\x1b_G[^;]*s=(\d+),v=(\d+)" if driver == "kitty"
                   else rb'\x1bP[\d;]*q"\d+;\d+;(\d+);(\d+)')
        frame = re.search(pattern, data)
        if not frame:
            raise RuntimeError(f"missing {driver} raster dimensions")
        width, height = map(int, frame.groups())
        limits = 240, 144
    if not (0 < width <= limits[0] and 0 < height <= limits[1]):
        raise RuntimeError(f"{driver} viewport {width}x{height} exceeds {limits}")
    return f", fitted {width}x{height}"


def exercise(binary, source, env, driver, browse=False, fit=False, reverse=False):
    master, slave = pty.openpty()
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 16, 68, 340, 192))
    before = termios.tcgetattr(slave)
    command = [binary, "tui", "--no-audio", "--mpv=ao=null",
               "--mpv=image-display-duration=0.2", source]
    if reverse:
        command.insert(2, "--reverse")
    if fit:
        command[2:2] = ["--fit", "240x144"]
    proc = sp.Popen(command, cwd=env["HOME"], env=env | {"LUNAR_TERM_DRIVER": driver},
                    stdin=slave, stdout=slave, stderr=slave, preexec_fn=session)
    try:
        if browse:
            initial = read_until(master, proc, b"Filter")
            if "sample 猫.ppm".encode() not in initial or b".hidden" in initial:
                raise RuntimeError("browser missed Unicode file or exposed a hidden entry")
            os.write(master, b"/zzz")
            read_until(master, proc, b"No matching entries")
            os.write(master, b"\x1b")
            read_until(master, proc, b"Filter")
            os.write(master, b"\r")
            received = read_until(master, proc, b"Filter")
            os.write(master, b"q")
            received.extend(read_until(master, proc))
        else:
            received = read_until(master, proc)
        if proc.returncode:
            raise RuntimeError(f"{driver} exit {proc.returncode}: {received[-400:]!r}")
        if termios.tcgetattr(slave) != before:
            raise RuntimeError(f"{driver} altered terminal settings")
        markers = {"kitty": b"\x1b_G", "tct": b"48;2;", "sixel": b"\x1bP"}
        used = "tct" if markers[driver] not in received and re.search(rb"\x1b\[\d+;\d+f\x1b\[48;2;",received) else driver
        if markers[used] not in received:
            raise RuntimeError(f"no {used} rendering data: {received[-250:]!r}")
        label = "browser" if browse else source.suffix
        measure = viewport(received, used) if fit else ""
        if source.suffix == ".mkv":
            # Decode the terminal cells. mpv can redraw a frame more than once.
            cells = re.findall(rb"48;2;(\d+);(\d+);(\d+)m", received)
            colors = tuple(bytes(map(int, rgb)).hex() for rgb, _ in groupby(cells))
            expected = FRAME_COLORS[::-1] if reverse else FRAME_COLORS
            if colors != expected:
                raise RuntimeError(f"expected TCT frames {expected}, got {colors[:12]}")
            if b"deprecated" in received:
                raise RuntimeError(f"deprecated mpv flag: {received[:350]!r}")
            measure += f", {'reverse' if reverse else 'forward'} frames {len(colors)}"
        print(f"{label}: {driver} -> {used}{measure}, exit 0, terminal restored")
    finally:
        if proc.poll() is None:
            os.killpg(proc.pid, signal.SIGKILL)
        proc.wait()
        os.close(master)
        os.close(slave)


def controls(binary, source, env):
    master, slave = pty.openpty()
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 22, 96, 760, 356))
    before = termios.tcgetattr(slave)
    command = [binary, "tui", "--mpv=ao=null", "--mpv=loop-file=inf", source]
    proc = sp.Popen(command, cwd=env["HOME"], env=env | {"LUNAR_TERM_DRIVER": "tct"},
                    stdin=slave, stdout=slave, stderr=slave, preexec_fn=session)
    try:
        read_until(master, proc, b"Space Pause")
        for key, expected in [(b" ", b"Paused"), (b"?", b"Slower"), (b"\t", b"Space Play"),
                              (b"]", b"1.25"), (b"m", b"Muted"),
                              (b"\x1b[<0;3;22M\x1b[<0;3;22m", b"Space Pause")]:
            os.write(master, key)
            read_until(master, proc, expected)
        os.write(master, b"q")
        read_until(master, proc)
        assert proc.returncode == 0 and termios.tcgetattr(slave) == before
        print("Controls: pause, menu, speed, mute, mouse resume, quit and terminal restored")
    finally:
        if proc.poll() is None:
            os.killpg(proc.pid, signal.SIGKILL)
        proc.wait()
        os.close(master)
        os.close(slave)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", type=Path, default=Path("build/bin"))
    parser.add_argument("--drivers", choices=["tct", "kitty", "sixel"], nargs="+", default=["tct"])
    args = parser.parse_args()
    binary = (args.bin / "lunar").resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="lunar-terminal-") as tmp:
        root = Path(tmp)
        env = {key: os.environ[key] for key in ("PATH", "LD_LIBRARY_PATH") if key in os.environ}
        env.update(HOME=tmp, LANG="C.UTF-8", TERM="xterm-256color", XDG_RUNTIME_DIR=tmp,
                   LUNAR_SOLAR_CONFIG=str(root / "lunar.toml"), DBUS_SESSION_BUS_ADDRESS=f"unix:path={tmp}/no-bus",
                   PULSE_SERVER=f"unix:{tmp}/no-pulse")
        image = root / "sample 猫.ppm"
        image.write_bytes(b"P6\n24 16\n255\n" + bytes([120, 180, 240]) * (24 * 16))
        (root / ".hidden").write_text("")
        exercise(binary, root, env, "tct", browse=True)
        for driver in dict.fromkeys(args.drivers):
            exercise(binary, image, env, driver)
            exercise(binary, image, env, driver, fit=True)
        video = root / "motion.mkv"
        frames = b"".join(bytes.fromhex(c) * (96 * 64) for c in FRAME_COLORS)
        sp.run(["ffmpeg", "-nostdin", "-v", "error", "-f", "rawvideo", "-pixel_format", "rgb24",
                "-video_size", "96x64", "-framerate", "4", "-i", "pipe:0", "-c:v", "ffv1",
                "-g", "1", "-threads", "1", video], input=frames, env=env, check=True, timeout=8)
        controls(binary, video, env)
        exercise(binary, video, env, "tct")
        exercise(binary, video, env, "tct", reverse=True, fit=True)


if __name__ == "__main__":
    main()
