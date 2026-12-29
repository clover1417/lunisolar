#!/usr/bin/env python3
"""Exercise real keyboard and pointer events on a throwaway X server."""
import argparse
import contextlib
import os
from pathlib import Path
import subprocess as sp
import tempfile
import time
from desktops.run import fixtures, screen, running, visible

parser = argparse.ArgumentParser()
parser.add_argument("--bin", type=Path, default=Path(__file__).resolve().parents[1] / "build/bin")
parser.add_argument("--out", type=Path, default=Path("interaction-results"))
parser.add_argument("--wm", default="openbox")
parser.add_argument("--rounds", type=int, default=1)
args = parser.parse_args()
args.out = args.out.resolve()
args.bin = args.bin.resolve()
args.out.mkdir(exist_ok=True, parents=True)
if os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY"):
    raise SystemExit("Run without an existing display, inside a disposable session")


def x(*args):
    return sp.check_output(["xdotool", *map(str, args)], text=True, timeout=5).strip()


def key(*args):
    x("key", "--clearmodifiers", *args)
    time.sleep(0.14)


def capture(label):
    path = args.out / f"{label}.png"
    path.unlink(missing_ok=True)
    sp.run([args.bin / "solar-capture", "--no-notify", "--no-copy", "--output", path],
           check=True, timeout=5, stdout=sp.DEVNULL)
    return path


def check_title(title):
    for _ in range(75):
        data = x("getactivewindow", "getwindowname")
        if title in data:
            return
        time.sleep(0.05)
    raise AssertionError(f"expected {title} in {data}")


@contextlib.contextmanager
def viewer(*argv):
    with (args.out / "events.log").open("ab") as log:
        proc = sp.Popen([args.bin / "lunar", *argv], stdout=log, stderr=log)
        try:
            for _ in range(120):
                running(proc)
                found = sp.run(["xdotool", "search", "--onlyvisible", "--pid", str(proc.pid)],
                               capture_output=True, text=True, timeout=3)
                if found.returncode == 0:
                    break
                time.sleep(0.05)
            else:
                raise TimeoutError("No visible viewer")
            wid = found.stdout.splitlines()[-1]
            x("windowactivate", "--sync", wid)
            time.sleep(0.45)
            yield wid, proc
            key("ctrl+q")
            assert proc.wait(timeout=4) == 0
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()


def run():
    image, video = fixtures()
    second = image.with_name("another.png")
    sp.run(["ffmpeg", "-v", "error", "-nostdin", "-y", "-i", image, "-vf", "hflip", second], check=True)
    with tempfile.TemporaryDirectory() as tmp:
        album = Path(tmp)
        for n in (10, 1, 2, 20, 11, 3):
            (album / f"Page {n}.png").write_bytes(image.read_bytes())
        with viewer("open", album):
            check_title("Page 1.png")
            key("Next")
            check_title("Page 2.png")
            key("Next", "Next")
            check_title("Page 10.png")
            key("Prior", "Prior", "Prior", "Prior")
            check_title("Page 20.png")
            assert visible(capture("numbered"))
        print("Passed numeric folder order and wraparound", flush=True)
    with viewer("open", image, second) as (wid, proc):
        assert visible(capture("opened"))
        check_title(image.name)
        key("Right")
        check_title(second.name)
        key("Left")
        check_title(image.name)
        x("mousemove", "--window", wid, 340, 260, "click", 3)
        time.sleep(0.3)
        capture("menu")
        key("Escape")
        key("ctrl+shift+comma")
        time.sleep(0.3)
        capture("modules")
        key("Escape", "ctrl+e")
        x("mousemove", "--window", wid, 340, 260, "mousedown", 1,
          "mousemove", "--window", wid, 575, 355, "mouseup", 1)
        time.sleep(0.22)
        marked = capture("marked").read_bytes()
        key("ctrl+z")
        unmarked = capture("unmarked").read_bytes()
        assert marked != unmarked, "undo did not affect the displayed image"
        key("ctrl+shift+z")
        assert capture("redo").read_bytes() != unmarked
        key("ctrl+z", "ctrl+e")
        key("i")
        time.sleep(0.65)
        capture("metadata")
        key("Escape", "b")
        time.sleep(0.22)
        capture("files")
        key("Escape", "F11")
        time.sleep(0.22)
        assert visible(capture("fullscreen"))
        key("F11")
        running(proc)
    with viewer("compare", image, second) as (wid, proc):
        time.sleep(0.28)
        capture("comparison")
        key("Escape")
        assert visible(capture("single"))
    with viewer("play", video, "--mute", "--mpv", "ao=null", "--pause", "--start", "0.4",
                "--speed", "1.5", "--length", "2", "--volume", "55") as (wid, proc):
        time.sleep(0.8)
        assert visible(capture("video")), "no playback pixels"
        key("space", "space", "period", "comma", "ctrl+e")
        time.sleep(0.38)
        assert visible(capture("timeline"))
        key("ctrl+e", "Page_Up")
        time.sleep(0.5)
        running(proc)
    diagnostics = (args.out / "events.log").read_text(errors="replace")
    if "qrc:/" in diagnostics:
        raise RuntimeError(diagnostics[-1400:])
    print("Passed navigation, annotation, undo/redo, file panel, fullscreen, compare, playback and edit controls", flush=True)


with tempfile.TemporaryDirectory() as td:
    os.environ.update(HOME=td, XDG_CACHE_HOME=td, XDG_RUNTIME_DIR=td, XDG_DATA_HOME=td,
                      XDG_CONFIG_HOME=td, LUNAR_SOLAR_CONFIG=str(Path(td) / "lunar.toml"), QT_FORCE_STDERR_LOGGING="1",
                      QT_IM_MODULE="compose", LP_NUM_THREADS="2", NO_AT_BRIDGE="1", LIBGL_ALWAYS_SOFTWARE="1")
    mesa = Path("/usr/share/glvnd/egl_vendor.d/50_mesa.json")
    if mesa.exists():
        os.environ.update(__EGL_VENDOR_LIBRARY_FILENAMES=str(mesa), __GLX_VENDOR_LIBRARY_NAME="mesa")
    procs, _ = screen(args.wm)
    try:
        for _ in range(args.rounds):
            run()
    finally:
        for proc in procs:
            proc.terminate()
            try:
                proc.wait(timeout=2)
            except sp.TimeoutExpired:
                proc.kill()
