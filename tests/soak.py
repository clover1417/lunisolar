#!/usr/bin/env python3
"""Repeated open, playback and edit transitions with pixel checks on an isolated Xvfb."""
import argparse
from datetime import datetime, timezone
import fcntl
import json
import os
from pathlib import Path
import subprocess as sp
import tempfile
import time
from desktops.run import fixtures, screen, visible, running


def stamp():
    return datetime.now(timezone.utc).isoformat(timespec="seconds")


def write(kind, **fields):
    with (report/"samples.jsonl").open("a") as log:
        log.write(json.dumps(dict(utc=stamp(), event=kind, **fields))+"\n")


def x(*argv):
    return sp.check_output(["xdotool", *map(str, argv)], text=True, timeout=4).strip()


def memory(pid):
    stats = {}
    for line in Path(f"/proc/{pid}/status").read_text().splitlines():
        key = line.split(":", 1)[0]
        if key in ("VmRSS", "VmHWM", "Threads"):
            stats[key] = int(line.split()[1])
    stats["fds"] = len(list(Path(f"/proc/{pid}/fd").iterdir()))
    return stats


def check(viewer, target):
    out = Path.home()/"capture.png"
    start = time.monotonic()
    while time.monotonic()-start < 6:
        running(viewer)
        if target.name in x("getactivewindow", "getwindowname"):
            out.unlink(missing_ok=True)
            sp.run([binpath/"solar-capture", "--no-notify", "--no-copy", "--output", out],
                   stdout=sp.DEVNULL, timeout=5, check=True)
            if visible(out):
                return
        time.sleep(0.15)
    raise RuntimeError(f"Missing title or pixels for {target.name}")


def session(index, image, movie):
    command = [binpath/"lunar", "open", image, movie, "--pause", "--mute", "--mpv", "ao=null",
               "--mpv", "hwdec=no", "--start", "0.5"]
    with (report/"viewer.log").open("ab") as output:
        viewer = sp.Popen(command, stdout=output, stderr=output)
        try:
            for _ in range(120):
                running(viewer)
                if sp.run(["xdotool", "search", "--onlyvisible", "--pid", str(viewer.pid)],
                          capture_output=True, timeout=3).returncode == 0:
                    break
                time.sleep(0.05)
            else:
                raise RuntimeError("No viewer window")
            check(viewer, image)
            write("launch", index=index, binary_mtime=binpath.joinpath("lunar-gui").stat().st_mtime,
                  **memory(viewer.pid))
            for i in range(1, args.cycles+1):
                if time.time() >= deadline or stop.exists():
                    break
                x("key", "--delay", "80", "ctrl+e", "r", "ctrl+z", "ctrl+e", "Next")
                time.sleep(0.85)
                check(viewer, movie)
                x("key", "--delay", "130", "space", "space", "period", "ctrl+e", "ctrl+e", "Prior")
                time.sleep(0.35)
                check(viewer, image)
                stats = memory(viewer.pid)
                write("pass", index=index, cycle=i, **stats)
                if stats["VmRSS"] > 768 * 1024:
                    raise MemoryError("Viewer resident set exceeded 768 MiB")
                if i < args.cycles:
                    wait(args.interval)
            x("key", "ctrl+q")
            rc = viewer.wait(timeout=8)
            if rc:
                raise RuntimeError(f"Viewer exited {rc}")
            write("exit", index=index)
        finally:
            if viewer.poll() is None:
                viewer.kill()
                viewer.wait()


def wait(seconds):
    until = min(time.time()+seconds, deadline)
    while not stop.exists() and time.time() < until:
        time.sleep(min(1, max(0, until-time.time())))


def run():
    image, movie = fixtures()
    index, failures = 0, 0
    write("start", until=args.until, session_cycles=args.cycles, interval=args.interval, wm=args.wm)
    while time.time() < deadline and not stop.exists():
        index += 1
        try:
            session(index, image, movie)
        except Exception as err:
            write("failure", index=index, reason=repr(err))
            failures += 1
            wait(max(30, args.interval))
        if args.once:
            break
    write("end", sessions=index, failures=failures)
    return int(failures != 0)


parser = argparse.ArgumentParser()
parser.add_argument("--bin", type=Path, default=Path(__file__).resolve().parents[1]/"build/bin")
parser.add_argument("--report", required=True, type=Path)
parser.add_argument("--wm", default="openbox")
parser.add_argument("--until", help="ISO 8601 deadline including timezone")
parser.add_argument("--cycles", type=int, default=40)
parser.add_argument("--interval", type=float, default=20)
parser.add_argument("--once", action="store_true")
args = parser.parse_args()
if os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY"):
    parser.error("Needs a private display, refusing an existing session")
if not args.once and not args.until:
    parser.error("Choose --once or --until")
if args.cycles <= 0 or args.interval < 0:
    parser.error("Invalid timing")
deadline = datetime.fromisoformat(args.until).timestamp() if args.until else time.time()+3600
binpath = args.bin.resolve()
report = args.report.resolve()
report.mkdir(exist_ok=True, parents=True)
lock = (report/"runner.lock").open("a")
fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
stop = report/"stop"
with tempfile.TemporaryDirectory(prefix="lunar-soak-") as td:
    os.environ.update(HOME=td, XDG_CACHE_HOME=td, XDG_RUNTIME_DIR=td, XDG_CONFIG_HOME=td, XDG_DATA_HOME=td,
                      LUNAR_SOLAR_CONFIG=td+"/lunar.toml", QT_FORCE_STDERR_LOGGING="1", LP_NUM_THREADS="2",
                      NO_AT_BRIDGE="1", QT_IM_MODULE="compose", LIBGL_ALWAYS_SOFTWARE="1")
    mesa = Path("/usr/share/glvnd/egl_vendor.d/50_mesa.json")
    if mesa.exists():
        os.environ.update(__EGL_VENDOR_LIBRARY_FILENAMES=str(mesa), __GLX_VENDOR_LIBRARY_NAME="mesa")
    desktops, _ = screen(args.wm)
    try:
        raise SystemExit(run())
    finally:
        for process in desktops:
            process.terminate()
            try:
                process.wait(timeout=3)
            except sp.TimeoutExpired:
                process.kill()
                process.wait()
