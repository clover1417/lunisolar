#!/usr/bin/env python3
"""Play back recordings made exclusively on an isolated Xvfb with sound off."""

import argparse
from contextlib import contextmanager
import json
import socket
from pathlib import Path
import subprocess as sp
import time

from x11 import private_display, stop


def run_tests(binary, root):
    from PySide6.QtTest import QTest
    from PySide6.QtWidgets import QApplication, QWidget

    presses = []

    class Target(QWidget):
        def mousePressEvent(self, event):
            point = event.globalPosition().toPoint()
            presses.append((point.x(), point.y()))

    app = QApplication([])
    window = Target()
    window.move(100, 80)
    window.resize(320, 180)
    window.setStyleSheet("background: #3871fc")
    window.show()
    app.processEvents()
    command = [binary, "record"]
    options = ["--software", "--sound", "off", "--fps", "24", "--no-notify", "--no-indicator"]

    def action(*args):
        return sp.check_output([*command, *args], timeout=8, text=True).strip()

    def rejected(*args):
        result = sp.run([*command, "--sound", "off", "--no-notify", "--no-indicator", *args], stdout=sp.PIPE, stderr=sp.PIPE, timeout=4)
        assert result.returncode == 1, (args, result)

    def until(test, proc):
        deadline = time.monotonic() + 8
        while not test():
            assert proc.poll() is None, proc.returncode
            if time.monotonic() > deadline:
                raise TimeoutError(test)
            time.sleep(.05)

    @contextmanager
    def record(file, *args):
        worker = sp.Popen([*command, *options, "--output", file, *args], cwd=root, stdin=sp.DEVNULL)
        try:
            def connected():
                with socket.socket(socket.AF_UNIX) as sock:
                    return sock.connect_ex(str(root / "solar-record.sock")) == 0
            until(connected, worker)
            until(lambda: json.loads(action("status"))["ms"] >= 1000, worker)
            yield worker
            if worker.poll() is None:
                if "--replay" in args:
                    action("replay", "off")
                else:
                    action("stop")
                assert worker.wait(10) == 0
        finally:
            stop(worker)

    def video(file, width, height, audio=0):
        probe = json.loads(sp.check_output(["ffprobe", "-v", "error", "-count_frames", "-show_streams",
                                            "-of", "json", file], timeout=12))
        stream, = (s for s in probe["streams"] if s["codec_type"] == "video")
        assert sum(s["codec_type"] == "audio" for s in probe["streams"]) == audio
        assert stream["codec_name"] == "h264" and int(stream["nb_read_frames"]) >= 10
        assert [stream["width"], stream["height"]] == [width, height]
        rgb = sp.check_output(["ffmpeg", "-loglevel", "error", "-i", file, "-frames:v", "1",
                               "-vf", "crop=2:2:144:106", "-pix_fmt", "rgb24", "-f", "rawvideo", "-"],
                              timeout=10)[:3]
        assert len(rgb) == 3 and max(abs(a-b) for a, b in zip(rgb, (56, 113, 252))) < 10, rgb
        assert file.stat().st_mode & 0o077 == 0

    rejected("--fps", "0")
    rejected("--replay", "9999")
    rejected("--region", "bad")
    rejected("--region", "0,0 320x180", "--window", "pick")
    rejected("--quality", "unknown")
    rejected("--output", root / "unknown.avi")
    rejected("--mic-only", "off")
    shot = root / "crop with ' apostrophe.mkv"
    with record(shot, "--region", "100,80 320x180") as worker:
        rejected("--output", root / "other.mkv")
        action("pause")
        until(lambda: json.loads(action("status"))["paused"], worker)
        time.sleep(.2)
        action("resume")
        until(lambda: not json.loads(action("status"))["paused"], worker)
        time.sleep(1.5)
    video(shot, 320, 180)
    before = shot.read_bytes()
    rejected("--output", shot)
    assert shot.read_bytes() == before
    assert not list(root.glob("*.part-*.mkv"))
    print("invalid options, single writer, region, pause, join and overwrite protection passed")

    file = root / "interrupted.mkv"
    with record(file) as worker:
        until(lambda: file.exists() and file.stat().st_size > 1024, worker)
        time.sleep(1.2)
        worker.kill()
        worker.wait(4)
    video(file, 960, 640)
    clip = root / "window.mkv"
    with record(clip, "--window", str(int(window.winId()))):
        time.sleep(.7)
    video(clip, 320, 180)
    print("unclean exit recovery, stale lock replacement and X11 window passed")

    replay = root / "replay.mkv"
    with record(replay, "--replay", "2"):
        time.sleep(3)
        assert not replay.exists()
        action("save")
        assert json.loads(action("status"))["replay"] is True
        time.sleep(1.4)
        action("save")
    video(replay, 960, 640)
    second, = root.glob("replay-*.mkv")
    video(second, 960, 640)
    print("two independent in-memory replay saves passed")

    done = root / "done"
    script = root / "done.sh"
    script.write_text(f'#!/bin/sh\necho "$1" > "{done}"\n')
    script.chmod(0o755)
    settings = root / ".config/solar/solar.toml"
    settings.parent.mkdir(parents=True)
    settings.write_text(f"""
[record]
directory = "{root}/kept"
filename = "take"
fps = 12
encoder = "software"
sound = "off"
indicator = false
[capture]
notification = false
[extensions.done]
command = "{script}"
[hooks]
after_record = ["done"]
""")
    for name in ("take.mp4", "take-1.mp4"):
        done.unlink(missing_ok=True)
        worker = sp.Popen([*command, "--no-indicator"], cwd=root, stdin=sp.DEVNULL)
        try:
            until(lambda: (root / "kept" / name).exists(), worker)
            time.sleep(1.5)
            action("stop")
            assert worker.wait(10) == 0
            until(done.exists, sp.Popen(["sleep", "9"]))
            assert done.read_text().strip() == str(root / "kept" / name)
        finally:
            stop(worker)
        rate = sp.check_output(["ffprobe", "-v", "error", "-show_entries", "stream=r_frame_rate",
                                "-of", "csv=p=0", root / "kept" / name], text=True, timeout=8).strip()
        assert rate == "12/1", rate
    print("settings file, file names and the after_record hook passed")

    sp.run([binary, "config", "set", "record.controls", "auto", "record.countdown", "0",
            "record.filename", "edge"], check=True)
    screen = sp.Popen([binary, "screen"], cwd=root)
    def input_event(*words):
        sp.run(["xdotool", *map(str, words)], timeout=3, check=True)

    def recording():
        with socket.socket(socket.AF_UNIX) as sock:
            sock.settimeout(.5)
            if sock.connect_ex(str(root / "solar-record.sock")):
                return {}
            try:
                sock.sendall(b"status\n")
                line = sock.makefile().readline()
            except (ConnectionResetError, BrokenPipeError):
                # Stop may close the server between connect and the status response.
                return {}
            return json.loads(line) if line else {}

    def cleanup_capture():
        if recording():
            sp.run([*command, "discard"], timeout=3, stdout=sp.DEVNULL)
        deadline = time.monotonic() + 3
        while (root / "solar-controls.lock").exists() and time.monotonic() < deadline:
            QTest.qWait(50)

    def red(pixel):
        return pixel.red() > max(pixel.green(), pixel.blue()) + 40

    def desktop():
        return app.primaryScreen().grabWindow(0).toImage()

    try:
        def panel_title():
            return app.primaryScreen().grabWindow(0, 680, 8, 175, 40).toImage()

        def panel_in_place():
            # Wait for the moving left edge, not just the first visible title pixels.
            edge = app.primaryScreen().grabWindow(0, 667, 28, 2, 1).toImage()
            return edge.pixelColor(0, 0) != edge.pixelColor(1, 0)

        until(panel_in_place, screen)
        main_title = panel_title()
        input_event("mousemove", 775, 456, "click", 1)
        until(lambda: panel_title() != main_title, screen)
        input_event("keydown", "Return", "sleep", 1.2, "keyup", "Return", "sleep", .25)
        assert screen.poll() is None and not recording(), "Holding Return started a recording"
        assert panel_title() == main_title, "Return did not close recording options"
        print("Holding Return closed settings without starting a recording")
        input_event("mousemove", 0, 0, "mousedown", 1, "sleep", .12,
                    "mousemove", 420, 639, "sleep", .12, "mouseup", 1)
        time.sleep(.15)
        input_event("mousemove", 810, 174, "click", 1)
        # Xvfb exposes the test window when the selector closes. Let Qt repaint it
        # before the recorder takes its first frame.
        deadline = time.monotonic() + 5
        while screen.poll() is None and time.monotonic() < deadline:
            QTest.qWait(10)
        assert screen.poll() == 0
        deadline = time.monotonic() + 8
        while time.monotonic() < deadline and recording().get("state") != "recording":
            time.sleep(.1)
        active = recording()
        assert active.get("region") == "0,0 420x640", active
        assert active["mic"] and active["muted"] and not active["camera"], active

        def timer():
            return app.primaryScreen().grabWindow(0, 420, 300, 120, 40).toImage()

        time.sleep(.45)
        initial = timer()
        time.sleep(1.15)
        elapsed = timer()
        assert initial != elapsed, "The compact timer beside the region did not advance"
        dot = [(420 + x, 300 + y) for x in range(elapsed.width()) for y in range(elapsed.height())
               if red(elapsed.pixelColor(x, y))]
        assert len(dot) > 16, "Missing recording dot outside the captured area"
        x, y = (sum(axis) // len(dot) for axis in zip(*dot))
        input_event("mousemove", x, y, "click", 1, "sleep", .6)
        assert red(desktop().pixelColor(x, y)), "A single click expanded the timer"
        moved = x + 80, y + 120
        input_event("mousedown", 1, "sleep", .1, "mousemove", x + 32, y + 48, "sleep", .1,
                    "mousemove", *moved, "sleep", .15, "mouseup", 1, "sleep", .5)
        image = desktop()
        assert not red(image.pixelColor(x, y)) and red(image.pixelColor(*moved)), "Timer did not move"
        assert recording()["file"] == active["file"], "Dragging interrupted the recording"
        input_event("click", "--repeat", 2, "--delay", 100, 1, "sleep", .3)
        input_event("mousemove", 504, 413, "click", 1)
        deadline = time.monotonic() + 7
        while time.monotonic() < deadline and recording():
            time.sleep(.1)
        assert not recording(), "The visible Stop button did not stop the recording"
        video(Path(active["file"]), 420, 640, audio=1)
        print("screen setup, muted standby, timer drag, double-click, Stop and decode passed")
    finally:
        stop(screen)
        cleanup_capture()

    sp.run([binary, "config", "set", "record.source", "screen", "record.frame", "true"], check=True)
    window.setGeometry(app.primaryScreen().geometry())
    QTest.qWait(150)
    stop_box = (608, 25, 40, 36)
    clear = desktop().copy(*stop_box)
    input_event("mousemove", 460, 360)
    action("start", "--sound", "off", "--mic", "off")
    try:
        deadline = time.monotonic() + 9
        while recording().get("ms", 0) < 1400 and time.monotonic() < deadline:
            time.sleep(.1)
        active = recording()
        assert active.get("state") == "recording"
        input_event("mousemove", 480, 0)
        for _ in range(10):
            QTest.qWait(100)
            assert desktop().copy(*stop_box) == clear, "Top-edge hover exposed Stop"
        edges = [(220, 0), (0, 240), (959, 240), (220, 639)]
        image = desktop()
        for point in edges:
            assert red(image.pixelColor(*point)), f"Missing full-screen outline at {point}"
        for point in [(628, 43), *edges]:
            presses.clear()
            input_event("mousemove", *point, "click", 1)
            QTest.qWait(100)
            assert presses == [point], f"Recording overlay intercepted click at {point}"
        assert desktop().copy(*stop_box) == clear, "Outline interaction exposed Stop"
        action("now")
        deadline = time.monotonic() + 3
        while desktop().copy(*stop_box) == clear and time.monotonic() < deadline:
            QTest.qWait(50)
        assert desktop().copy(*stop_box) != clear, "Record now did not show the active controls"
        before = recording()
        assert before.get("state") == "recording" and before["file"] == active["file"]
        assert before["ms"] > active["ms"]
        input_event("mousemove", 628, 43, "click", 1)
        deadline = time.monotonic() + 7
        while recording() and time.monotonic() < deadline:
            time.sleep(.1)
        assert not recording(), "The explicitly opened Stop button did not stop recording"
        QTest.qWait(250)
        assert not any(red(desktop().pixelColor(*point)) for point in edges), "Outline remained after Stop"
        saved = Path(before["file"])
        duration = float(sp.check_output(["ffprobe", "-v", "error", "-show_entries", "format=duration",
                                          "-of", "csv=p=0", saved], timeout=8))
        assert duration * 1000 >= before["ms"] - 150, (duration, before["ms"])
        print("No edge hover, click-through outline, explicit controls and Stop passed", before["ms"], duration)
    finally:
        cleanup_capture()

    card = sp.Popen([binary.with_name("solar-capture"), "--recorded", saved])
    try:
        input_event("search", "--sync", "--onlyvisible", "--pid", card.pid, "--name", "^Solar$")
        input_event("mousemove", 916, 580, "click", 1, "sleep", .2,
                    "mousemove", 884, 580, "click", "--repeat", 2, "--delay", 150, 1, "sleep", .35)
        assert saved.is_file() and card.poll() is None, "A double click on Trash confirmed deletion"
        input_event("mousemove", 916, 580, "click", 1, "sleep", .15, "click", 1)
        assert card.wait(timeout=3) == 0
        print("Saved recording survived a double click on Trash and dismissal")
    finally:
        stop(card)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", type=Path, default=Path("build/bin"))
    args = parser.parse_args()
    with private_display() as directory:
        run_tests(args.bin.absolute() / "solar", directory)
