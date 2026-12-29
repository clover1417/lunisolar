#!/usr/bin/env python3
"""Exercise Solar's real X11 shortcuts, frozen selection, editor and clipboard on a private Xvfb."""

import argparse
from contextlib import contextmanager
import os
from pathlib import Path
import secrets
import select
import shutil
import socket
import struct
import subprocess as sp
import tempfile
import time


def stop(proc):
    if proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(3)
        except sp.TimeoutExpired:
            proc.kill()
            proc.wait()


def control_ready(root):
    for path in root.glob("solar-capture-*"):
        if path.is_socket():
            with socket.socket(socket.AF_UNIX) as client:
                client.settimeout(0.5)
                if client.connect_ex(str(path)) == 0:
                    # listen() precedes X11 shortcut registration. Wait for the
                    # event loop to accept and close this empty connection.
                    client.shutdown(socket.SHUT_WR)
                    if not client.recv(1):
                        return path
    return None


def run_test(binary, root):
    from PySide6.QtGui import QImage
    from PySide6.QtWidgets import QApplication, QWidget

    app = QApplication([])
    widget = QWidget()
    widget.resize(320, 200)
    widget.move(0, 0)
    widget.setWindowTitle("Solar test surface")
    widget.setStyleSheet("background: #3871fc;")
    widget.show()
    app.processEvents()

    def xdo(*args):
        sp.run(["xdotool", *map(str, args)], timeout=3, check=True)

    def until(predicate, label):
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            app.processEvents()
            if predicate():
                return
            time.sleep(0.01)
        raise RuntimeError(f"timeout: {label}")

    def overlay():
        return sp.run(["xdotool", "search", "--onlyvisible", "--name", "^Solar Selection$"],
                      stdout=sp.DEVNULL, timeout=2).returncode == 0

    def check_png(name, dimensions, rgb):
        path = root / name
        until(path.exists, name)
        image = QImage(str(path))
        if (image.width(), image.height()) != dimensions:
            raise RuntimeError(f"{name}: unexpected image size {image.size()}")
        if image.pixelColor(25, 25).name() != rgb:
            raise RuntimeError(f"{name}: incorrect frame color")
        until(lambda: bytes(app.clipboard().mimeData().data("image/png")) == path.read_bytes(),
              f"clipboard mismatch: {name}")
        print(f"{name} {dimensions} {rgb} and PNG clipboard")

    xdo("windowfocus", str(int(widget.winId())))
    capture = root / "solar-capture"
    shutil.copy2(binary, capture)
    editor = root / "lunar"
    editor.write_text("#!/bin/sh\nprintf '%s\\n' \"$@\" > \"$HOME/actions\"\n")
    editor.chmod(0o700)
    (root / "lunar-gui").symlink_to(editor)
    command = [capture, "--backend", "native", "--no-notify"]
    service = sp.Popen([*command, "--serve", "--directory", root, "--filename", "shot.png", "--hold-ms", "220"])
    try:
        until(lambda: control_ready(root), "service startup")
        xdo("key", "Print")
        check_png("shot.png", (960, 640), "#3871fc")
        if overlay():
            raise RuntimeError("tap unexpectedly opened an overlay")
        xdo("key", "Shift+Print")
        check_png("shot-1.png", (320, 200), "#3871fc")
        xdo("keydown", "Print")
        try:
            until(overlay, "held Print selection")
        finally:
            xdo("keyup", "Print")
        widget.setStyleSheet("background: #e56629;")
        widget.repaint()
        app.processEvents()
        xdo("mousemove", "10", "10", "mousedown", "1", "mousemove", "209", "109", "mouseup", "1")
        time.sleep(0.16)
        if not overlay() or (root / "shot-2.png").exists():
            raise RuntimeError("hold released before inline edit")
        xdo("mousemove", "209", "109", "mousedown", "1", "mousemove", "316", "149", "mouseup", "1")
        def hint():
            return app.primaryScreen().grabWindow(0, 734, 110, 165, 30).toImage()

        def resized():
            corner = app.primaryScreen().grabWindow(0, 319, 149, 1, 1).toImage()
            return corner.pixelColor(0, 0).name() == "#ffffff"

        # Let the toolbar fade in only after the resize is visible.
        until(resized, "resize handle at the snapped corner")
        xdo("mousemove", 491, 381, "sleep", "0.36")
        idle = hint()
        xdo("mousemove", 932, 126)
        until(lambda: hint() != idle, "eraser hint on hover")
        hovered = hint()
        xdo("mousemove", 491, 381)
        until(lambda: hint() == idle, "eraser hint cleared")
        xdo("key", *(["Tab"] * 10))
        until(lambda: hint() == hovered, "eraser hint on Tab")
        focused = hint()
        assert hovered != idle and focused == hovered, "expected identical eraser hint on Tab and hover"
        xdo("key", "space", "k", "sleep", "0.28")
        xdo("mousemove", 768, 241, "mousedown", 1, "mousemove", 817, 241, "mouseup", 1)
        xdo("key", "Escape")
        xdo("sleep", "0.08", "key", "p", "mousemove", "60", "60", "mousedown", "1", "sleep", "0.03",
            "mousemove", "142", "84", "mouseup", "1", "sleep", "0.04")
        xdo("key", "ctrl+z", "ctrl+y", "Return")
        check_png("shot-2.png", (310, 140), "#3871fc")
        annotated = QImage(str(root / "shot-2.png"))
        if annotated.pixelColor(91, 62).name() != "#61c2ff":
            raise RuntimeError("pen, undo or redo lost")
        widget.repaint()
        app.processEvents()
        xdo("key", "Ctrl+Print")
        until(overlay, "Ctrl+Print selection")
        xdo("mousemove", "150", "100", "mousedown", "1", "mousemove", "51", "51", "mouseup", "1")
        check_png("shot-3.png", (100, 50), "#e56629")
        until(lambda: (root / "actions").exists(), "automatic editor on release")
        assert (root / "actions").read_text().splitlines() == ["edit", str(root / "shot-3.png")]
        xdo("key", "Ctrl+Print")
        until(overlay, "cancel test")
        xdo("key", "Escape")
        until(lambda: not overlay(), "cancelled overlay")
        if (root / "shot-4.png").exists() or service.poll() is not None:
            raise RuntimeError("cancel saved a file or stopped the daemon")
        xdo("keydown", "Print")
        until(overlay, "copy-only region")
        xdo("keyup", "Print")
        xdo("mousemove", 10, 10, "mousedown", 1, "mousemove", 209, 109, "mouseup", 1, "sleep", .1)
        xdo("key", "p", "mousemove", 40, 72, "mousedown", 1, "mousemove", 151, 72, "mouseup", 1)
        xdo("key", "e", "mousemove", 97, 60, "mousedown", 1, "mousemove", 97, 90, "mouseup", 1)
        xdo("key", "Ctrl+z", "Ctrl+y", "Ctrl+c")
        until(lambda: not overlay(), "copy from inline editor")
        until(lambda: app.clipboard().image().width() == 200, "copy-only region on clipboard")
        result = app.clipboard().image()
        assert result.pixelColor(87, 62).name() == "#e56629"
        assert all(result.pixelColor(i, 62).name() == "#61c2ff" for i in (40, 129))
        assert not (root / "shot-4.png").exists()
        print("Select, draw, partial erase, undo, redo, copy without saving passed")
        picker = sp.Popen([*command, "--color"], stdout=sp.PIPE)
        try:
            until(overlay, "color picker")
            xdo("mousemove", "45", "42", "click", "1")
            picked = picker.communicate(timeout=5)[0].strip()
            if picker.returncode or picked != b"#E56629":
                raise RuntimeError(f"unexpected color: {picked}")
            until(lambda: app.clipboard().text() == "#E56629", "color clipboard")
        finally:
            stop(picker)
        path = root / "direct.png"
        region = sp.Popen([*command, "--region", "--open-editor", "--no-copy", "--output", path])
        try:
            until(overlay, "command-only Ctrl+Print")
            xdo("mousemove", 20, 30, "mousedown", 1, "mousemove", 119, 89, "mouseup", 1)
            assert region.wait(timeout=5) == 0
            until(lambda: (root / "actions").read_text().splitlines() == ["edit", str(path)],
                  "command-only editor on release")
            assert QImage(str(path)).size().toTuple() == (100, 60)
        finally:
            stop(region)
        print("editor, command-only Ctrl+Print, cancellation, color and text clipboard passed")
    finally:
        stop(service)
        widget.close()


@contextmanager
def private_display(size="960x640"):
    previous = os.environ.copy()
    with tempfile.TemporaryDirectory(prefix="solar-x11-") as tmp:
        root = Path(tmp)
        auth = root / "Xauthority"
        auth.write_bytes(struct.pack(">HHHH", 65535, 0, 0, 18) + b"MIT-MAGIC-COOKIE-1"
                         + struct.pack(">H", 16) + secrets.token_bytes(16))
        env = {key: os.environ[key] for key in ("PATH", "LD_LIBRARY_PATH") if key in os.environ}
        env.update(HOME=tmp, LANG="C.UTF-8", XDG_RUNTIME_DIR=tmp, XAUTHORITY=str(auth),
                   DBUS_SESSION_BUS_ADDRESS=f"unix:path={tmp}/no-session-bus",
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={tmp}/no-system-bus",
                   QT_QPA_PLATFORM="xcb", QT_XCB_GL_INTEGRATION="none",
                   QT_FORCE_STDERR_LOGGING="1", QT_IM_MODULE="compose")
        os.environ.clear()
        os.environ.update(env)
        help_text = sp.run(["Xvfb", "-help"], stdout=sp.PIPE, stderr=sp.STDOUT, timeout=3).stdout
        crtcs = ["-crtcs", f"1@{size}"] if b"-crtcs" in help_text else []
        server = sp.Popen(["Xvfb", "-displayfd", "1", "-screen", "0", f"{size}x24", *crtcs, "-nolisten", "tcp",
                           "-extension", "GLX", "-noreset", "-auth", auth], stdout=sp.PIPE)
        try:
            if not select.select([server.stdout], [], [], 10)[0]:
                raise RuntimeError("Xvfb failed to start")
            os.environ["DISPLAY"] = f":{int(server.stdout.readline())}"
            yield root
        finally:
            stop(server)
            os.environ.clear()
            os.environ.update(previous)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", type=Path, default=Path("build/bin"))
    args = parser.parse_args()
    binary = (args.bin / "solar-capture").resolve(strict=True)
    with private_display() as root:
        run_test(binary, root)


if __name__ == "__main__":
    main()
