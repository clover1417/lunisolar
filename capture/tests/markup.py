#!/usr/bin/env python3
"""Drive the held Print editor on a private display and inspect its exported pixels."""

import argparse
import base64
from contextlib import closing
import http.client
import os
from pathlib import Path
import re
import subprocess as sp
import time
from urllib.parse import urlsplit

from x11 import control_ready, private_display, stop


def exercise(binary, root, check_text):
    from PySide6.QtGui import QColor, QFont, QFontMetrics, QImage, QPainter, QPixmap
    from PySide6.QtWidgets import QApplication, QLabel

    app = QApplication([])
    window = QLabel()
    window.setGeometry(300, 88, 820, 580)
    window.setWindowTitle("Solar annotation test")
    picture = QPixmap(window.size())
    picture.fill(QColor("#344869"))
    painter = QPainter(picture)
    painter.fillRect(45, 185, 600, 172, QColor("white"))
    font = QFont("Adwaita Sans", 28)
    painter.setFont(font)
    painter.setPen(QColor("black"))
    painter.drawText(86, 255, "A screenshot for testing")
    painter.end()
    window.setPixmap(picture)
    window.show()
    app.processEvents()

    def xdo(*args):
        sp.run(["xdotool", *map(str, args)], check=True, timeout=3)
        app.processEvents()

    def wait_for(test, reason, timeout=5):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            app.processEvents()
            if test():
                return
            time.sleep(.02)
        raise AssertionError(reason)

    def overlay():
        return not sp.run(["xdotool", "search", "--onlyvisible", "--name", "^Solar Selection$"],
                          timeout=3, stdout=sp.DEVNULL).returncode

    def click(x, y):
        xdo("mousemove", x, y, "click", 1)

    def drag(x, y, xx, yy):
        xdo("mousemove", x, y, "mousedown", 1, "sleep", .03, "mousemove", xx, yy, "mouseup", 1,
            "sleep", .08)

    def begin():
        app.sync()
        xdo("keydown", "Print")
        try:
            wait_for(overlay, "held Print")
        finally:
            xdo("keyup", "Print")
        time.sleep(.12)

    def copy(w, h):
        click(930, 28)
        wait_for(lambda: not overlay(), "Copy screenshot")
        wait_for(lambda: app.clipboard().image().size().toTuple() == (w, h), f"{w} by {h} on clipboard")
        return app.clipboard().image()

    xdo("windowfocus", int(window.winId()))
    command = [binary, "--serve", "--directory", root, "--filename", "shot.png",
               "--backend", "native", "--no-notify", "--hold-ms", "120"]
    opener = root / "xdg-open"
    opener.write_text('#!/bin/sh\nprintf "%s\\n" "$1" >> "$HOME/navigation"\n')
    opener.chmod(0o700)
    env = os.environ | {"SOLAR_OVERLAY_MOTION": "0", "PATH": f"{root}:{os.environ['PATH']}"}
    service = sp.Popen(command, env=env)
    try:
        wait_for(lambda: control_ready(root), "Print service")
        begin()
        click(123, 27)  # Window
        click(500, 490)
        image = copy(820, 580)
        assert image.pixelColor(4, 4).name() == "#344869"
        print("Window under the pointer")

        begin()
        click(40, 27)  # Screen
        click(28, 134)  # Pen
        drag(486, 480, 875, 480)
        image = copy(1280, 800)
        assert any(image.pixelColor(image.width() // 2, y).name() == "#61c2ff"
                   for y in range(image.height())), "pen missed the middle of the screen"
        print("Full-screen preview and native size export")

        begin()
        drag(330, 100, 1080, 630)
        click(28, 134)
        click(143, 489)  # Pen opens its properties on the first click
        xdo("key", "ctrl+a", "type", "c00d25")
        xdo("key", "Return")
        assert overlay() and not (root / "shot.png").exists(), "Return in a color field saved the image"
        drag(420, 560, 740, 560)
        click(28, 182)  # Erase only part of the stroke
        drag(550, 539, 550, 580)
        xdo("key", "o")
        click(174, 324)  # Fill
        drag(620, 445, 870, 526)
        click(28, 422)  # Covers, black out
        click(237, 252)

        def corners():
            return tuple(app.primaryScreen().grabWindow(0, x, 56, 56, 40).toImage() for x in (0, 1224))

        idle = corners()
        click(171, 252)
        assert corners() == idle, "changing the cover triggered an unrelated keyboard tooltip"
        click(237, 252)
        assert corners() == idle, "restoring black out triggered an unrelated keyboard tooltip"

        def viewport():
            xdo("mousemove", 700, 660, "sleep", .1)
            return app.primaryScreen().grabWindow(0, 334, 105, 720, 80).toImage()

        clear = viewport()
        drag(430, 180, 680, 180)
        covered = viewport()
        xdo("key", "ctrl+z", "sleep", .12)
        assert viewport() == clear != covered, "undo did not remove the cover"
        xdo("key", "ctrl+y", "sleep", .12)
        assert viewport() == covered, "redo did not restore the cover"
        image = copy(751, 531)

        def sample(x, y):
            return image.pixelColor(x - 330, y - 100).name()

        assert sample(450, 560) == sample(630, 560) == "#c00d25"
        assert sample(550, 560) == "#344869"
        assert sample(750, 489) == "#61c2ff" and sample(624, 449) == "#344869"
        assert sample(550, 180) == "#000000" and sample(550, 230) == "#344869"
        print("Hex color, pen, eraser, filled ellipse, black out, undo and redo")

        # Read the one-use form in place of a browser. No request leaves the private display.
        begin()
        drag(330, 100, 1080, 630)
        click(992, 28)
        log = root / "navigation"
        wait_for(lambda: log.exists() and log.stat().st_size, "one click should launch image search")
        first = urlsplit(log.read_text().strip())
        assert first.hostname == "127.0.0.1" and first.port
        xdo("key", "Escape")
        assert overlay(), "canceling Lens should preserve the selection"
        time.sleep(app.styleHints().mouseDoubleClickInterval() / 1000)
        click(992, 28)
        wait_for(lambda: len(log.read_text().splitlines()) == 2, "retry navigation")
        link = urlsplit(log.read_text().splitlines()[1])
        assert link.hostname == "127.0.0.1" and link.port and link.path != first.path
        with closing(http.client.HTTPConnection(link.hostname, link.port, timeout=2)) as connection:
            connection.request("GET", link.path)
            response = connection.getresponse()
            assert response.status == 200 and response.getheader("Cache-Control") == "no-store"
            html = response.read()
        assert b'method="post"' in html and b'https://lens.google.com/v3/upload' in html
        assert b'name="encoded_image"' in html and b'form.submit()' in html
        data = re.search(rb'atob\("([a-zA-Z0-9+/=]+)"\)', html)
        assert data and QImage.fromData(base64.b64decode(data[1])).size().toTuple() == (751, 531)
        wait_for(lambda: not overlay(), "the browser received the crop")
        print("Single-click Lens, cancel, retry and cropped browser upload")

        if check_text:
            begin()
            drag(346, 275, 942, 443)
            click(1091, 28)

            def select():
                xdo("key", "ctrl+a", "ctrl+c")
                return "screenshot for testing" in app.clipboard().text()

            wait_for(select, "OCR and text copy", timeout=12)
            advance = QFontMetrics(font).horizontalAdvance
            drag(386 + advance("A sc"), 330, 386 + advance("A screenshot fo"), 330)
            xdo("key", "Return")
            wait_for(lambda: app.clipboard().text() == "reenshot fo",
                     "drag between caret positions inside two words")
            xdo("key", "Escape")
            assert overlay(), "leaving text mode discarded the screenshot"
            copy(597, 169)
            print("Extract, select and copy text from a region, then copy the image")
        assert not (root / "shot.png").exists()
    finally:
        stop(service)
        window.close()


if __name__ == "__main__":
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument("--bin", type=Path, default=Path("build/bin"))
    args.add_argument("--ocr", action="store_true", help="exercise installed solar and text data too")
    opts = args.parse_args()
    with private_display("1280x800") as directory:
        exercise((opts.bin / "solar-capture").resolve(strict=True), directory, opts.ocr)
