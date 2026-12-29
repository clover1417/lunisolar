"""Mako workflow for the disposable compositor in hyprland.py."""

from contextlib import ExitStack
import os
from pathlib import Path
import socket
import subprocess as sp
import time

from PySide6.QtGui import QImage

from hyprland import CTRL, ENTER, PRINT, Q, S, ctl, editor_center, selection
from notify import Clipboard, launched, notices
from soak import wait_for
from x11 import stop


def layer():
    for output in ctl("layers").values():
        for level in output["levels"].values():
            for item in level:
                if item["namespace"] in ("notifications", "mako") and item["h"] > 20:
                    return item


def events(sock):
    data = bytearray()
    while True:
        try:
            chunk = sock.recv(65536)
        except BlockingIOError:
            return data.splitlines()
        if not chunk:
            raise RuntimeError("Hyprland closed its event socket")
        data.extend(chunk)


def picture(shot, editing):
    active = ctl("activewindow")
    if active.get("class") != "org.lunarsolar.Lunar" or shot.name not in active["title"]:
        return
    if active["xwayland"]:
        raise RuntimeError("viewer started on XWayland")
    # Use a second screencopy client to verify the pixels actually reached the output.
    if editing:
        x, y = editor_center(active)
    else:
        x = active["at"][0] + active["size"][0] // 2
        y = active["at"][1] + active["size"][1] // 2
    data = sp.check_output(["grim", "-g", f"{x-60},{y-30} 120x60", "-t", "ppm", "-"], timeout=3)
    image = QImage.fromData(data)
    if all(image.pixelColor(i, 30).name() == "#3871fc" for i in (10, 60, 110)):
        return x, y


def export(seat, shot, center, editing):
    x, y = center
    seat.drag((x - 64, y), (x + 64, y))
    seat.tap(S, CTRL)
    time.sleep(0.45)
    seat.tap(ENTER)
    copy = shot.with_stem(shot.stem + "-edit")
    wait_for(copy.exists, f"exported {copy.name}")
    fmt = QImage.Format_ARGB32
    before, after = (QImage(str(path)).convertToFormat(fmt) for path in (shot, copy))
    if after.isNull() or after.size() != before.size():
        raise RuntimeError("export size mismatch")
    if editing:
        x, y = after.width() // 2, after.height() // 2
        for i in (x - 4, x, x + 4):
            if not any(after.pixelColor(i, j).green() > before.pixelColor(i, j).green() + 10 for j in range(y - 4, y + 5)):
                raise RuntimeError(f"pen stroke missing in {copy.name} at x={i}")
    elif before != after:
        raise RuntimeError("viewer modified a screenshot on drag")
    time.sleep(0.22)
    seat.tap(Q, CTRL)
    wait_for(lambda: len(ctl("clients")) == 1, "GUI closed")
    return copy


def workflow(seat, fixture, action):
    root = Path.home()
    directory = root / "Pictures/Screenshots"
    clipboard = Clipboard(True)
    saved = set()
    with ExitStack() as stack:
        mako = sp.Popen(["mako"])
        stack.callback(stop, mako)
        wait_for(lambda: launched(mako), "Mako service")
        clipboard.reset()
        listener = stack.enter_context(socket.socket(socket.AF_UNIX))
        listener.connect(str(root / "hypr" / os.environ["HYPRLAND_INSTANCE_SIGNATURE"] / ".socket2.sock"))
        listener.setblocking(False)

        def captured(size, notify=True):
            path, = wait_for(lambda: set(directory.glob("*.png")) - saved, "new screenshot")
            saved.add(path)
            png = path.read_bytes()
            image = QImage.fromData(png, "PNG")
            if image.size().toTuple() != size or image.pixelColor(50, 50).name() != "#3871fc":
                raise RuntimeError(f"unexpected screenshot: {path.name}, {image.size()}")
            wait_for(lambda: clipboard.paste("image/png") == png, "exact PNG in Wayland clipboard")
            if not notify:
                return path, png
            notice, = wait_for(notices, "Mako notification")
            if (notice["app_name"] != "Solar" or notice["summary"] != "Screenshot saved"
                    or notice["body"] != path.name
                    or notice["actions"].get("default") != action.title()):
                raise RuntimeError(f"unexpected notification: {notice}")
            print(f"{path.name} {size}, clipboard matched, Mako actions: {notice['actions']}", flush=True)
            return path, png

        def quiet(tap=False):
            clients = ctl("clients")
            stream = events(listener)
            if (len(clients) != 1 or clients[0]["address"] != fixture["address"] or selection()
                    or any(msg.startswith(b"openwindow>>") for msg in stream)
                    or tap and b"openlayer>>solar-selection" in stream):
                raise RuntimeError(f"unexpected window or selection: {stream!r}")

        def check(path, png):
            if path.read_bytes() != png or clipboard.paste("image/png") != png:
                raise RuntimeError(f"original or clipboard changed: {path.name}")
            if set(directory.iterdir()) != saved or mako.poll() is not None:
                raise RuntimeError("unexpected output files or Mako exit")

        seat.tap(PRINT)
        path, png = captured(seat.size)
        surface = wait_for(layer, "Mako layer")
        point = surface["x"] + surface["w"] // 2, surface["y"] + surface["h"] // 2
        time.sleep(0.3)
        quiet(tap=True)
        seat.drag(point, point)
        wait_for(lambda: not notices(), "notification dismissed on left click")
        center = wait_for(lambda: picture(path, action == "edit"), "clicked screenshot in viewer", 10)
        if sum(msg.startswith(b"openwindow>>") for msg in events(listener)) != 1:
            raise RuntimeError("expected a single GUI window after the click")
        saved.add(export(seat, path, center, action == "edit"))
        check(path, png)
        print(f"clicked {point}: {action} export verified", flush=True)

        seat.key(PRINT, True)
        wait_for(selection, "held Print")
        seat.key(PRINT, False)
        seat.drag((180, 120), (379, 219))
        seat.tap(ENTER)
        path, png = captured((200, 100))
        start = time.monotonic()
        wait_for(lambda: not notices(), "unattended notification expiry", 8)
        expiry = round((time.monotonic() - start) * 1000)
        quiet()
        check(path, png)
        print(f"held selection notice expired after {expiry} ms, no GUI", flush=True)

        seat.tap(PRINT, CTRL)
        wait_for(selection, "Ctrl+Print")
        seat.drag((449, 319), (350, 260))
        path, png = captured((100, 60), notify=False)
        wait_for(lambda: picture(path, True), "Ctrl+Print opened editor on release", 10)
        if sum(msg.startswith(b"openwindow>>") for msg in events(listener)) != 1:
            raise RuntimeError("expected one automatic editor")
        if notices():
            raise RuntimeError("Ctrl+Print notification covering editor controls")
        seat.tap(Q, CTRL)
        wait_for(lambda: len(ctl("clients")) == 1, "automatic editor closed")
        check(path, png)
        return {"action": action, "mako_layer": [surface["w"], surface["h"]], "click": point,
                "captures": 3, "clipboard_pairs": 3, "exports": 1, "hold_expiry_ms": expiry}
