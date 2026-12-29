#!/usr/bin/env python3
"""Exercise Solar's Lua shortcuts in nested Hyprland on a private virtual KWin output."""

import argparse
from contextlib import ExitStack
from hashlib import sha256
import json
import os
from pathlib import Path
import socket
import struct
import subprocess as sp
import sys
import tempfile
import time

from PySide6.QtGui import QImage
from soak import FIXTURE, wait_for
from x11 import control_ready, stop


ROOT = Path(__file__).resolve().parents[2]
EXAMPLE = ROOT / "capture/examples/hyprland.lua"
PRINT, CTRL, SHIFT, ESCAPE, ENTER, S, Q = 99, 29, 42, 1, 28, 31, 16


def ctl(command):
    return json.loads(sp.check_output(["hyprctl", "-j", command], timeout=4))


def selection():
    return "solar-selection" in json.dumps(ctl("layers"))


def word(value):
    return struct.pack("=I", value)


class VirtualSeat:
    """Minimal Wayland v1 client for the test compositor's virtual keyboard and pointer."""

    def __init__(self, sock, compositor, size):
        self.socket = sock
        self.size = size
        self.registry = {}
        self.last_id = 2
        self.socket.settimeout(3)
        self.socket.connect(str(Path.home() / os.environ["WAYLAND_DISPLAY"]))
        peer = self.socket.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12)
        if struct.unpack("3i", peer)[0] != compositor.pid:
            raise RuntimeError("Wayland peer is not the Hyprland child")

        self.send(1, 1, 2)  # wl_display.get_registry
        self.sync()
        seat = self.bind("wl_seat")
        keyboard = self.bind("zwp_virtual_keyboard_manager_v1")
        pointer = self.bind("zwlr_virtual_pointer_manager_v1")
        self.keyboard = self.new_id()
        self.pointer = self.new_id()
        self.send(keyboard, 0, seat, self.keyboard)
        self.send(pointer, 0, seat, self.pointer)
        keymap = sp.check_output(["xkbcli", "compile-keymap", "--layout", "us"], timeout=5) + b"\0"
        with os.fdopen(os.memfd_create("private-keymap"), "wb") as fd:
            fd.write(keymap)
            fd.flush()
            self.send(self.keyboard, 0, 1, len(keymap), fd=fd.fileno())
        self.sync()

    def new_id(self):
        self.last_id += 1
        return self.last_id

    def bind(self, interface):
        if interface not in self.registry:
            raise RuntimeError(f"compositor does not offer {interface}")
        proxy = self.new_id()
        self.send(2, 0, self.registry[interface], interface, 1, proxy)
        return proxy

    def send(self, target, request, *args, fd=None):
        data = b""
        for value in args:
            if isinstance(value, str):
                raw = value.encode() + b"\0"
                data += word(len(raw)) + raw + bytes(-len(raw) % 4)
            else:
                data += word(value)
        header = word(target) + word((len(data) + 8) << 16 | request)
        extra = [] if fd is None else [(socket.SOL_SOCKET, socket.SCM_RIGHTS, word(fd))]
        if self.socket.sendmsg([header, data], extra) != len(data) + 8:
            raise RuntimeError("short Wayland write")

    def sync(self):
        callback = self.new_id()
        self.send(1, 0, callback)
        while True:
            target, header = struct.unpack("=II", self.socket.recv(8, socket.MSG_WAITALL))
            event = header & 0xffff
            data = self.socket.recv((header >> 16) - 8, socket.MSG_WAITALL)
            if target == 1 and event == 0:
                raise RuntimeError(f"Wayland error: {data[12:]!r}")
            if target == 2 and event == 0:
                name, n = struct.unpack("=II", data[:8])
                self.registry[data[8:8 + n - 1].decode()] = name
            if target == callback:
                return

    @staticmethod
    def timestamp():
        return int(time.monotonic() * 1000) & 0xffffffff

    def key(self, code, down):
        self.send(self.keyboard, 1, self.timestamp(), code, int(down))
        if code in (CTRL, SHIFT):
            self.send(self.keyboard, 2, (4 if code == CTRL else 1) if down else 0, 0, 0, 0)
        self.sync()

    def tap(self, code, modifier=None):
        if modifier:
            self.key(modifier, True)
        self.key(code, True)
        time.sleep(0.06)
        self.key(code, False)
        if modifier:
            self.key(modifier, False)

    def drag(self, start, end):
        for (x, y), down in ((start, 1), (end, 0)):
            self.send(self.pointer, 1, self.timestamp(), x, y, *self.size)
            self.send(self.pointer, 4)
            self.sync()
            time.sleep(0.06)
            self.send(self.pointer, 2, self.timestamp(), 0x110, down)
            self.send(self.pointer, 4)
            self.sync()
            time.sleep(0.06)


def editor_center(window):
    width, height = window["size"]
    header = 46 if width < 640 else 54
    rail = 44 if width < 640 else 54 if width < 900 else 64
    dock = rail + min(220, max(158, round(width * .2)))
    return window["at"][0] + (width + dock) // 2, window["at"][1] + (height + header) // 2


def selection_actions(seat):
    from notify import Clipboard

    clipboard = Clipboard(True)
    clipboard.reset()
    center = seat.size[0] // 2

    def hit(tool):
        point = (28, 86 + tool * 48)
        seat.drag(point, point)

    def annotate():
        seat.key(PRINT, True)
        wait_for(selection, "inline editor")
        seat.key(PRINT, False)
        seat.drag((center - 200, 210), (center + 199, 409))
        hit(1)  # Pen
        seat.drag((center - 100, 310), (center + 100, 310))
        hit(3)  # Eraser
        seat.drag((center, 280), (center, 340))

    annotate()
    seat.drag((seat.size[0] - 350, 30), (seat.size[0] - 350, 30))  # Copy
    wait_for(lambda: not selection(), "copy selection button")
    data = wait_for(lambda: clipboard.paste("image/png"), "copied crop")
    image = QImage.fromData(data)
    colors = [image.pixelColor(x, 100).name() for x in (150, 200, 250)]
    if image.size().toTuple() != (400, 200) or colors != ["#61c2ff", "#3871fc", "#61c2ff"]:
        raise RuntimeError(f"partial eraser changed the drawing or source: {image.size()} {colors}")

    annotate()
    seat.drag((seat.size[0] - 280, 30), (seat.size[0] - 280, 30))  # Search
    wait_for(lambda: not selection(), "search selection button")
    sent = Path.home() / "provider.png"
    if QImage(str(sent)) != image or clipboard.paste("image/png") != data:
        raise RuntimeError("visual search did not receive the edited crop or changed the clipboard")
    wait_for(lambda: not list(Path.home().glob("solar-selection-*.png")), "search file cleanup")
    print("Toolbar pen, partial erase, copy and search matched pixel for pixel", flush=True)


def exercise(seat, fixture):
    shots = Path.home() / "shots"
    files = []

    def check(size):
        path = shots / (f"screen-{len(files)}.png" if files else "screen.png")
        wait_for(path.exists, str(path))
        image = QImage(str(path))
        if image.size().toTuple() != size or image.pixelColor(50, 50).name() != "#3871fc":
            raise RuntimeError(f"wrong capture: {path.name} {image.size()}")
        files.append(path)
        print(f"{path.name}: {size}, fixture color verified", flush=True)
        return path

    seat.tap(PRINT)
    check(seat.size)
    if selection() or len(ctl("clients")) != 1:
        raise RuntimeError("tap opened a selection or application window")
    seat.tap(PRINT, SHIFT)
    check(tuple(fixture["size"]))

    start = time.monotonic()
    seat.key(PRINT, True)
    wait_for(selection, "hold selection while Print is down")
    held_ms = round((time.monotonic() - start) * 1000)
    seat.key(PRINT, False)
    if held_ms < 230 or not selection():
        raise RuntimeError(f"unexpected selection after {held_ms} ms")
    seat.drag((180, 120), (379, 219))
    if not selection() or set(shots.iterdir()) != set(files):
        raise RuntimeError("held region did not stay editable")
    seat.drag((379, 219), (399, 229))
    seat.tap(ENTER)
    check((220, 110))

    seat.tap(PRINT, CTRL)
    wait_for(selection, "Ctrl+Print selection")
    seat.tap(ESCAPE)
    wait_for(lambda: not selection(), "Escape cancellation")
    if set(shots.iterdir()) != set(files):
        raise RuntimeError("cancellation produced a file")

    selection_actions(seat)
    if set(shots.iterdir()) != set(files) or len(ctl("clients")) != 1:
        raise RuntimeError("copy or search saved an extra screenshot or opened a window")

    seat.tap(PRINT, CTRL)
    wait_for(selection, "Ctrl+Print selection after cancellation")
    seat.drag((449, 319), (350, 260))
    original = check((100, 60))
    wait_for(lambda: not selection(), "release saved and closed the region")
    before = original.read_bytes()

    def editor():
        active = ctl("activewindow")
        if active.get("class") == "org.lunarsolar.Lunar" and original.name in active["title"]:
            return active

    active = wait_for(editor, "Lunar editor", 10)
    time.sleep(0.6)
    cx, cy = editor_center(active)
    seat.drag((cx - 75, cy - 35), (cx + 75, cy + 35))
    seat.tap(S, CTRL)
    time.sleep(0.45)
    seat.tap(ENTER)
    edited = original.with_stem(original.stem + "-edit")
    wait_for(edited.exists, "exported annotation")
    image = QImage(str(edited))
    if image.size().toTuple() != (100, 60) or original.read_bytes() != before:
        raise RuntimeError("export changed size or original")
    # A 4px on-screen brush spans less than one source pixel at this zoom.
    for x, y in ((42, 26), (50, 30), (58, 34)):
        samples = (image.pixelColor(i, j) for i in range(x - 2, x + 3) for j in range(y - 2, y + 3))
        if not any(c.green() > 125 and c.blue() > 240 for c in samples):
            raise RuntimeError(f"missing blended pen mark near {x},{y}")
    time.sleep(0.22)
    seat.tap(Q, CTRL)
    wait_for(lambda: len(ctl("clients")) == 1, "editor closed")
    if set(shots.iterdir()) != {*files, edited}:
        raise RuntimeError("extra screenshot or export")
    return {"captures": len(files), "hold_visible_ms": held_ms, "cancellation": True,
            "editor": active["class"], "export": edited.name}


def run(binary, notification):
    sys.path.insert(0, str(ROOT / "tests"))
    from desktops.run import WAYLAND, screen

    root = Path.home()
    if root != Path.cwd() or root != Path(os.environ["XDG_RUNTIME_DIR"]) or list(root.glob("wayland-*")):
        raise RuntimeError("expected a new private session directory")
    config = root / "hyprland.lua"
    config.write_bytes((ROOT / "tests/desktops/hyprland.lua").read_bytes() + b"\n" + EXAMPLE.read_bytes())
    WAYLAND["hyprland"] = ["Hyprland", "--config", config]
    solar = root / "solar.toml"
    if notification:
        # Exercise all screenshot defaults, changing only the optional action.
        solar.write_text('[capture]\non_click = "edit"\n' if notification == "edit" else "")
    else:
        solar.write_text(f"""[capture]
directory = "{root}/shots"
filename = "screen.png"
notification = false
clipboard = false
hold_ms = 250
[providers]
visual_search = "local"
[extensions.local]
command = "{sys.executable}"
args = ["-c", "import shutil, sys; shutil.copyfile(sys.argv[-1], '{root}/provider.png')"]
""")
    os.environ.update(LUNAR_SOLAR_CONFIG=str(solar), PATH=str(binary) + ":" + os.environ["PATH"])
    with ExitStack() as stack:
        sessions, native = screen("hyprland")
        for proc in sessions:
            stack.callback(stop, proc)
        wait_for(lambda: control_ready(root), "service from hyprland.start", 12)
        instances = ctl("instances")
        if len(instances) != 1 or instances[0]["pid"] != sessions[-1].pid or not native:
            raise RuntimeError("unexpected compositor instance or capture protocols")
        os.environ["HYPRLAND_INSTANCE_SIGNATURE"] = instances[0]["instance"]
        if any(ctl("configerrors")):
            raise RuntimeError(ctl("configerrors"))
        bindings = sorted((b["modmask"], b["release"]) for b in ctl("binds") if b["key"] == "Print")
        if bindings != [(0, False), (0, True), (1, False), (4, False)]:
            raise RuntimeError(f"unexpected Print bindings: {bindings}")
        monitor, = ctl("monitors")
        fixture = sp.Popen([sys.executable, "-c", FIXTURE])
        stack.callback(stop, fixture)
        wait_for((root / "ready").exists, "fixture window")
        window = ctl("activewindow")
        if window.get("title") != "Solar fixture":
            raise RuntimeError(f"unexpected active window: {window}")
        sock = stack.enter_context(socket.socket(socket.AF_UNIX))
        seat = VirtualSeat(sock, sessions[-1], (monitor["width"], monitor["height"]))
        if notification:
            from hyprland_notify import workflow
            result = workflow(seat, window, notification)
        else:
            result = exercise(seat, window)
        if not control_ready(root):
            raise RuntimeError("service exited")
        result.update(hyprland=ctl("version")["version"], bindings=bindings,
                      display=seat.size, fixture=window["size"])
        return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", type=Path, default=ROOT / "build/bin")
    parser.add_argument("--notification", choices=["open", "edit"],
                        help="test the indicated click action with Mako, clipboard and the real GUI")
    parser.add_argument("--mako-stdin", action="store_true",
                        help="read Mako settings from stdin into the disposable home")
    parser.add_argument("--inside", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.mako_stdin and not args.notification:
        parser.error("--mako-stdin requires --notification")
    if any(os.environ.get(k) for k in ("DISPLAY", "WAYLAND_DISPLAY", "HYPRLAND_INSTANCE_SIGNATURE")):
        parser.error("refusing to use an existing desktop")
    if Path("/dev/input").exists() or Path("/dev/uinput").exists() or list(Path("/dev/dri").glob("card*")):
        parser.error("requires a disposable container with only a GPU render node")
    binary = args.bin.resolve(strict=True)
    if args.inside:
        result = run(binary, args.notification)
        print("Solar Hyprland:", json.dumps(result), flush=True)
        return
    for path in [EXAMPLE, *(binary / name for name in ("solar", "solar-capture", "lunar-gui"))]:
        print(sha256(path.read_bytes()).hexdigest(), path, flush=True)
    # The compositor appends its long instance signature to its AF_UNIX socket paths.
    with tempfile.TemporaryDirectory(prefix="lh-", dir="/tmp") as tmp:
        env = {key: os.environ[key] for key in ("USER", "PATH", "LD_LIBRARY_PATH") if key in os.environ}
        env.update(HOME=tmp, XDG_RUNTIME_DIR=tmp, TMPDIR=tmp, LANG="C.UTF-8", HYPRLAND_NO_SD_NOTIFY="1",
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={tmp}/no-system-bus", QT_IM_MODULE="compose",
                   NO_AT_BRIDGE="1", LP_NUM_THREADS="2", QT_FORCE_STDERR_LOGGING="1")
        if args.mako_stdin:
            settings = sys.stdin.buffer.read()
            if not settings.strip():
                parser.error("empty Mako configuration")
            config = Path(tmp) / ".config/mako/config"
            config.parent.mkdir(parents=True)
            config.write_bytes(settings)
        command = ["dbus-run-session", "--", sys.executable, "-B", Path(__file__).resolve(),
                   "--bin", binary, "--inside"]
        if args.notification:
            command += ["--notification", args.notification]
        sp.run(command, env=env, cwd=tmp, check=True, timeout=60)


if __name__ == "__main__":
    main()
