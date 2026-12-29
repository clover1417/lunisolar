#!/usr/bin/env python3
"""Repeat real Print shortcuts on private Xvfb or Sway/Xvfb and check every saved PNG."""

import argparse
from contextlib import ExitStack
from hashlib import sha256
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess as sp
import sys
import time

from x11 import control_ready, private_display, stop

FIXTURE = """
from pathlib import Path
from PySide6.QtCore import QTimer
from PySide6.QtWidgets import QApplication, QWidget
app = QApplication([])
widget = QWidget()
widget.setWindowTitle("Solar fixture")
widget.setStyleSheet("background: #3871fc;")
widget.resize(320, 200)
widget.move(0, 0)
widget.show()
def ready():
    Path.home().joinpath("ready").write_text(f"{widget.width()} {widget.height()}")
QTimer.singleShot(300, ready)
app.exec()
"""


def wait_for(predicate, message, timeout=5):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = predicate()
        if result:
            return result
        time.sleep(0.015)
    raise RuntimeError(f"timeout: {message}")


def xdo(*args):
    sp.run(["xdotool", *args], timeout=5, check=True)


def resource_counts(pid):
    process = Path("/proc") / str(pid)
    values = {}
    for line in (process / "status").read_text().splitlines():
        name, _, data = line.partition(":")
        if name in ("VmRSS", "VmHWM"):
            values[name] = int(data.split()[0])
    values["fds"] = len(list((process / "fd").iterdir()))
    return values


def setup(root, stack, sway):
    if not sway:
        return (960, 640)
    os.environ.update(WLR_BACKENDS="x11", WLR_LIBINPUT_NO_DEVICES="1", WLR_RENDERER="pixman",
                      LIBGL_ALWAYS_SOFTWARE="1", __GLX_VENDOR_LIBRARY_NAME="mesa",
                      __EGL_VENDOR_LIBRARY_FILENAMES="/usr/share/glvnd/egl_vendor.d/50_mesa.json")
    sample = Path(__file__).resolve().parents[1] / "examples" / "sway.conf"
    lines = [line for line in sample.read_text().splitlines() if line.startswith("bindsym")]
    config = root / "sway.conf"
    config.write_text("xwayland disable\noutput X11-1 mode 900x580\n" + "\n".join(lines) + "\n")
    wm = sp.Popen(["sway", "--unsupported-gpu", "-c", config], cwd=root)
    stack.callback(stop, wm)
    socket = wait_for(lambda: next(root.glob("sway-ipc.*.sock"), None), "sway IPC", 10)
    wayland = wait_for(lambda: next((p for p in root.glob("wayland-*") if p.is_socket()), None),
                       "Wayland socket", 10)
    os.environ.update(WAYLAND_DISPLAY=wayland.name, SWAYSOCK=str(socket), QT_QPA_PLATFORM="wayland")
    output = json.loads(sp.check_output(["swaymsg", "-rt", "get_outputs"], timeout=5))[0]
    xdo("mousemove", "25", "25", "click", "1")
    return (output["rect"]["width"], output["rect"]["height"])


def run(args):
    with private_display() as root, ExitStack() as stack:
        binary = root / "bin"
        binary.mkdir()
        shutil.copy2(args.bin / "solar", binary / "solar")
        shutil.copy2(args.bin / "lunar", binary / "lunar")
        shutil.copy2(args.capture_bin / "solar-capture", binary / "solar-capture")
        directory = root / "shots"
        directory.mkdir()
        original = directory / "frame.png"
        original.write_bytes(b"preserve this file")
        editor = root / "editor"
        editor.write_text("#!/bin/sh\nprintf '%s\\n' \"$1\" >> \"$HOME/edits\"\n")
        editor.chmod(0o700)
        event_log = root / "edits"
        event_log.touch()
        config = root / "solar.toml"
        config.write_text(f"""[capture]
directory = {json.dumps(str(directory))}
filename = "frame.png"
notification = false
clipboard = false
hold_ms = 150
[providers]
edit = "recorder"
[extensions.recorder]
command = {json.dumps(str(editor))}
""")
        os.environ.update(PATH=str(binary) + ":" + os.environ["PATH"], LUNAR_SOLAR_CONFIG=str(config))
        screen = setup(root, stack, args.sway)
        if args.trace:
            os.environ["QT_LOGGING_RULES"] = "solar.capture.debug=true"
        widget = sp.Popen([sys.executable, "-c", FIXTURE], cwd=root)
        stack.callback(stop, widget)
        ready = root / "ready"
        wait_for(lambda: ready.exists() and ready.stat().st_size, "fixture")
        window = tuple(int(value) for value in ready.read_text().split())
        if not args.sway:
            xdo("search", "--name", "^Solar fixture$", "windowfocus")
        command = ["solar", "capture"]
        daemon = sp.Popen([*command, "--serve", "--backend", "native", "--shortcuts",
                           "manual" if args.sway else "auto"], cwd=root, stdout=sp.DEVNULL)
        stack.callback(stop, daemon)
        control = wait_for(lambda: control_ready(root), "daemon")
        if stat.S_IMODE(control.stat().st_mode) != 0o700:
            raise RuntimeError("unexpected control socket mode")
        from PySide6.QtGui import QImage
        snapshots = {}
        records = []
        edits = []

        def saved(expected):
            path = directory / f"frame-{len(snapshots) + 1}.png"
            wait_for(path.exists, str(path))
            meta = path.stat()
            if meta.st_uid != os.getuid() or stat.S_IMODE(meta.st_mode) != 0o600:
                raise RuntimeError(f"unexpected permissions: {path}")
            image = QImage(str(path))
            if (image.width(), image.height()) != expected:
                raise RuntimeError(f"{path}: expected {expected}, received {image.size()}")
            if image.pixelColor(60, 50).name() != "#3871fc":
                raise RuntimeError(f"{path}: fixture color missing")
            snapshots[path] = sha256(path.read_bytes()).digest()
            return path

        for cycle in range(1, args.cycles + 1):
            xdo("key", "Print")
            first = saved(screen)
            xdo("key", "Shift+Print")
            saved(window)
            xdo("keydown", "Print", "sleep", "0.34", "keyup", "Print", "sleep", "0.12",
                "mousemove", "52", "68", "mousedown", "1", "sleep", "0.04",
                "mousemove", "251", "167", "mouseup", "1", "key", "Return")
            saved((200, 100))
            xdo("key", "Ctrl+Print", "sleep", "0.32", "mousemove", "255", "180", "mousedown", "1",
                "sleep", "0.04", "mousemove", "156", "121", "mouseup", "1")
            edits.append(str(saved((100, 60))))
            wait_for(lambda: event_log.read_text().splitlines() == edits, "one editor per Ctrl+Print")
            xdo("key", "Ctrl+Print", "sleep", "0.28", "key", "Escape", "sleep", "0.12")
            denied = sp.run([*command, "--input", first, "--output", first],
                            capture_output=True, timeout=5)
            if denied.returncode != 1 or b"already exists" not in denied.stderr:
                raise RuntimeError(f"existing output not rejected: {denied.stderr!r}")
            if len(list(directory.glob("*.png"))) != len(snapshots) + 1:
                raise RuntimeError("unexpected capture after cancellation")
            if daemon.poll() is not None or widget.poll() is not None:
                raise RuntimeError("service or fixture exited")
            records.append(resource_counts(daemon.pid))
            print(f"{args.cycles=}, completed={cycle}, saved={len(snapshots)}, {records[-1]}", flush=True)
        if original.read_bytes() != b"preserve this file":
            raise RuntimeError("preexisting file changed")
        for path, checksum in snapshots.items():
            if sha256(path.read_bytes()).digest() != checksum:
                raise RuntimeError(f"capture changed: {path}")
        print(json.dumps({"platform": "sway" if args.sway else "x11", "screen": screen,
                          "window": window, "cycles": len(records), "saved": len(snapshots),
                          "edits": len(edits), "first": records[0], "last": records[-1]}))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", type=Path, default=Path("build/bin"))
    parser.add_argument("--capture-bin", type=Path)
    parser.add_argument("--sway", action="store_true")
    parser.add_argument("--trace", action="store_true", help="log shortcut order and capture decisions")
    parser.add_argument("--cycles", type=int, default=25)
    args = parser.parse_args()
    if args.cycles < 1:
        parser.error("--cycles must be positive")
    args.capture_bin = args.capture_bin or args.bin
    run(args)


if __name__ == "__main__":
    main()
