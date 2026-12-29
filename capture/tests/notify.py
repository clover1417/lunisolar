#!/usr/bin/env python3
"""Exercise screenshot and recording notification actions on private X11 and Wayland."""

import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import subprocess as sp
import sys
import time

from soak import FIXTURE, resource_counts, setup, wait_for, xdo
from x11 import control_ready, private_display, stop


FILE_MANAGER = """
from pathlib import Path
from PySide6.QtCore import QCoreApplication, QObject, QUrl, Slot
from PySide6.QtDBus import QDBusConnection

class FileManager(QObject):
    @Slot("QStringList", str)
    def ShowItems(self, uris, token):
        with Path.home().joinpath("actions").open("a") as stream:
            for uri in uris:
                print("reveal", QUrl(uri).toLocalFile(), file=stream)

app = QCoreApplication([])
manager = FileManager()
name = "org.freedesktop.FileManager1"
bus = QDBusConnection.sessionBus()
if not bus.registerObject("/org/freedesktop/FileManager1", name, manager, QDBusConnection.ExportAllSlots):
    raise RuntimeError(bus.lastError().message())
if not bus.registerService(name):
    raise RuntimeError(bus.lastError().message())
Path.home().joinpath("manager-ready").touch()
app.exec()
"""


def notices():
    return json.loads(sp.check_output(["makoctl", "list", "-j"], timeout=3))


def launched(notification_server):
    if notification_server.poll() is not None:
        raise RuntimeError("Mako exited")
    response = sp.check_output(
        ["dbus-send", "--session", "--print-reply", "--dest=org.freedesktop.DBus",
         "/org/freedesktop/DBus", "org.freedesktop.DBus.NameHasOwner",
         "string:org.freedesktop.Notifications"], timeout=3)
    return b"boolean true" in response


def providers(root):
    for command in ("open", "edit", "custom"):
        path = root / f"record {command}"
        path.write_text(f"""#!/bin/sh
[ "$#" = 1 ] || exit 1
printf '%s %s\\n' '{command}' "$1" >> "$HOME/actions"
""")
        path.chmod(0o700)
    actions = root / "actions"
    actions.touch()
    config = root / "solar.toml"
    config.write_text(f"""[capture]
directory = {json.dumps(str(root))}
filename = "test shot.png"
on_click = "open"
clipboard = true
notification = true
[providers]
open = "reader"
edit = "editor"
[extensions.reader]
command = {json.dumps(str(root / 'record open'))}
[extensions.editor]
command = {json.dumps(str(root / 'record edit'))}
""")
    os.environ["LUNAR_SOLAR_CONFIG"] = str(config)
    return actions


class Clipboard:
    def __init__(self, wayland):
        self.app = None
        if not wayland:
            from PySide6.QtGui import QGuiApplication
            self.app = QGuiApplication([])

    def reset(self):
        # Identical desktop captures may encode to identical bytes.
        if self.app:
            self.app.clipboard().setText("before")
            self.app.processEvents()
        else:
            sp.run(["wl-copy", "--type", "text/plain", "before"], check=True, timeout=3)
            wait_for(lambda: self.paste("text/plain") == b"before", "clipboard reset")

    def paste(self, mime):
        if self.app:
            self.app.processEvents()
            return bytes(self.app.clipboard().mimeData().data(mime))
        result = sp.run(["wl-paste", "--no-newline", "--type", mime], capture_output=True, timeout=3)
        return result.stdout if result.returncode == 0 else None


def run(args):
    with private_display() as root, ExitStack() as stack:
        def start(*cmd):
            process = sp.Popen(cmd, cwd=root, stdout=sp.DEVNULL)
            stack.callback(stop, process)
            return process

        cli = (args.bin / "solar").resolve(strict=True)
        actions = providers(root)
        width, height = setup(root, stack, True)
        bus = root / "session-bus"
        os.environ["DBUS_SESSION_BUS_ADDRESS"] = f"unix:path={bus}"
        start("dbus-daemon", "--session", "--nofork", f"--address=unix:path={bus}")
        wait_for(bus.is_socket, "private D-Bus")
        mako = start("mako")
        wait_for(lambda: launched(mako), "Mako service")
        start(sys.executable, "-c", FILE_MANAGER)
        wait_for((root / "manager-ready").exists, "private file-manager service")
        widget = start(sys.executable, "-c", FIXTURE)
        wait_for((root / "ready").exists, "fixture")
        if not args.sway:
            # Only Mako and the colored fixture need Wayland for the X11 run.
            del os.environ["WAYLAND_DISPLAY"]
            os.environ["QT_QPA_PLATFORM"] = "xcb"
        clipboard = Clipboard(args.sway)
        from PySide6.QtGui import QImage

        capture = [cli, "capture", "--backend", "native"]
        daemon = start(*capture, "--serve", "--shortcuts", "manual")
        wait_for(lambda: control_ready(root), "capture service")
        expected = []
        standalone = ("edit", "custom", "menu", "dismiss", "reveal")
        counts = dict.fromkeys(("open", *standalone), 0)
        size = (width, height) if args.sway else (960, 640)
        targets = {"edit": "edit", "reveal": "reveal", "custom": str(root / "record custom")}

        def exercise(index, action):
            path = root / ("test shot.png" if index == 0 else f"test shot-{index}.png")
            clipboard.reset()
            if action == "open":
                for flag in ("--press", "--release"):
                    sp.run([*capture, flag], timeout=4, check=True)
            else:
                target = targets.get(action, "open")
                out = sp.check_output([*capture, "--on-click", target], text=True, timeout=5)
                if out.strip() != str(path):
                    raise RuntimeError(f"unexpected path: {out}")
            wait_for(path.exists, f"saved {path.name}")
            data = path.read_bytes()
            image = QImage.fromData(data, "PNG")
            if (image.width(), image.height()) != size or image.pixelColor(60, 50).name() != "#3871fc":
                raise RuntimeError(f"unexpected desktop image: {path}")
            wait_for(lambda: clipboard.paste("image/png") == data, f"clipboard bytes: {path.name}")
            handle(path, action, "Screenshot saved")
            if clipboard.paste("image/png") != data:
                raise RuntimeError(f"clipboard changed on {action}: {path.name}")
            counts[action] += 1

        def handle(path, action, summary):
            current = wait_for(notices, "notification")
            if len(current) != 1 or current[0]["app_name"] != "Solar" or current[0]["body"] != path.name:
                raise RuntimeError(f"unexpected notifications: {current}")
            notice = current[0]
            if notice["summary"] != summary or "default" not in notice["actions"]:
                raise RuntimeError(f"unexpected notification: {notice}")
            if ("more" in notice["actions"]) != (summary != "Screenshot saved"):
                raise RuntimeError(f"unexpected recording actions: {notice}")
            time.sleep(0.08)
            if actions.read_text().splitlines() != expected:
                raise RuntimeError("action ran without a click")
            if action == "menu":
                sp.run(["makoctl", "invoke", "-n", str(notice["id"]), "edit"], check=True, timeout=3)
            else:
                xdo("mousemove", str(width - 110), "25", "click", "3" if action == "dismiss" else "1")
            wait_for(lambda: not notices(), f"notification closed: {path.name}")
            if action != "dismiss":
                verb = "edit" if action == "menu" else action
                expected.append(f"{verb} {path}")
            wait_for(lambda: actions.read_text().splitlines() == expected, f"{action}: {path.name}")
            if daemon.poll() is not None or widget.poll() is not None or mako.poll() is not None:
                raise RuntimeError("capture service, fixture or notification daemon exited")

        for cycle in range(args.cycles):
            exercise(cycle * 2, "open")
            exercise(cycle * 2 + 1, standalone[cycle % len(standalone)])
            state = resource_counts(daemon.pid)
            if not cycle:
                first = state
            print(f"cycle {cycle + 1}: {counts}", flush=True)

        for index, action in enumerate(counts):
            path = root / f"test recording {index}.mp4"
            path.touch()
            target = targets.get(action, "open")
            flags = ["--replay"] if index % 2 else []
            clipboard.reset()
            worker = start(*capture, "--recorded", path, "--on-click", target, *flags)
            handle(path, action, "Replay saved" if flags else "Recording saved")
            if worker.wait(timeout=3) != 0 or clipboard.paste("text/plain") != b"before":
                raise RuntimeError(f"delivery failed or clipboard changed: {path.name}")
        print(f"Recording and replay actions: {', '.join(counts)}", flush=True)
        print(json.dumps({"platform": "sway" if args.sway else "x11", "notifications": sum(counts.values()),
                          "actions": counts, "first": first, "last": state}))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", type=Path, default=Path("build/bin"))
    parser.add_argument("--cycles", type=int, default=25)
    parser.add_argument("--sway", action="store_true", help="use the native Wayland capture and clipboard")
    args = parser.parse_args()
    if args.cycles < 1:
        parser.error("--cycles must be positive")
    run(args)


if __name__ == "__main__":
    main()
