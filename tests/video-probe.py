#!/usr/bin/env python3
"""Feed one local clip on stdin, render it muted on an isolated KWin display."""
import argparse
import json
import math
import os
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tempfile
from desktops.run import screen

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("decoders", nargs="*", default=["auto-safe"])
parser.add_argument("--speeds", type=float, nargs="+", default=[1.0])
args = parser.parse_args()
if any(not math.isfinite(n) or n <= 0 for n in args.speeds):
    parser.error("expected positive playback speeds")
if os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY") or sys.stdin.isatty():
    raise SystemExit("Private desktop and redirected file required")
binary = Path(__file__).resolve().parents[1] / "build/bin/lunar-gui"
with tempfile.TemporaryDirectory() as home:
    os.environ.update(HOME=home, XDG_RUNTIME_DIR=home, XDG_CACHE_HOME=home, XDG_CONFIG_HOME=home,
                      NO_AT_BRIDGE="1", QT_IM_MODULE="compose", QT_FORCE_STDERR_LOGGING="1",
                      XDG_DATA_DIRS=f"{binary.parent.parent}/share:/usr/share")
    source = Path(home)/"clip.mov"
    with source.open("wb") as target:
        shutil.copyfileobj(sys.stdin.buffer, target)
    servers, _ = screen("kwin")
    try:
        info = sp.check_output(["wayland-info"], text=True, timeout=6)
        for line in info.splitlines():
            if "refresh" in line.lower() or "current" in line.lower():
                print("Virtual display", line.strip(), flush=True)
        failed = []
        for mode, speed in ((m, s) for m in args.decoders for s in args.speeds):
            settings = {"options": {"hwdec": mode, "mute": "yes", "speed": str(speed)}}
            env = dict(os.environ, LUNAR_SESSION=json.dumps(settings))
            out = sp.run([binary, "--probe-ms", "3600", source], env=env, timeout=24,
                         text=True, capture_output=True, check=True)
            print(mode, out.stdout.strip(), flush=True)
            if out.stderr:
                print(out.stderr[-1200:], file=sys.stderr)
            stats = json.loads(out.stdout.splitlines()[-1])
            if stats["seconds"] < speed or not math.isclose(stats["speed"], speed, rel_tol=0.001):
                failed.append((mode, speed))
        if failed:
            raise RuntimeError(f"Incorrect rate or insufficient progress on {failed}")
    finally:
        for proc in servers:
            proc.terminate()
            try:
                proc.wait(timeout=2)
            except sp.TimeoutExpired:
                proc.kill()
                proc.wait()
