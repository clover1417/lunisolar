#!/usr/bin/env python3
"""Exercise Lunar's editor, file dialog, modules and local providers on a disposable Xvfb."""

import argparse
import contextlib
import json
import os
from pathlib import Path
import struct
import subprocess as sp
import sys
import tempfile
import time
import zlib

try:
    from PySide6.QtGui import QColor, QImage, QPainter, qBlue, qGray, qGreen
except ModuleNotFoundError:
    # Debian 12 and Ubuntu 24.04 ship Qt 6 bindings through PyQt.
    from PyQt6.QtGui import QColor, QImage, QPainter, qBlue, qGray, qGreen

from desktops.run import capture, ffmpeg, fixtures, running, screen, visible


RECORD_PROVIDER = """
import json, sys
from pathlib import Path
directory = Path(__file__).parent
source = Path(sys.argv[-1]).resolve(strict=True)
source.relative_to(directory.parent)
data = source.read_bytes()
assert data.startswith(b'\\x89PNG\\r\\n\\x1a\\n')
number = len(list(directory.glob("*.json")))
(directory / f"{number}.png").write_bytes(data)
(directory / f"{number}.tmp").write_text(json.dumps([sys.argv[1], str(source)]))
(directory / f"{number}.tmp").rename(directory / f"{number}.json")
print("Lunar local test provider")
"""


def x(*args):
    return sp.check_output(["xdotool", *map(str, args)], text=True, timeout=4).strip()


def key(*keys):
    x("key", "--clearmodifiers", *keys)
    time.sleep(0.15)


def wait(predicate, message, timeout=6):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = predicate()
        if result:
            return result
        time.sleep(0.04)
    raise RuntimeError(f"timeout: {message}")


def dimensions(wid):
    geometry = dict(line.split("=", 1) for line in x("getwindowgeometry", "--shell", wid).splitlines())
    return int(geometry["WIDTH"]), int(geometry["HEIGHT"])


def label_fixture(path):
    # The source contains a private note outside the raster. Rendered copies must omit it.
    raw = path.read_bytes()
    assert raw[12:16] == b"IHDR"
    body = b"tEXtPrivateTestKey\0Lunar-test-hidden-note"
    chunk = struct.pack(">I", len(body) - 4) + body + struct.pack(">I", zlib.crc32(body))
    path.write_bytes(raw[:33] + chunk + raw[33:])


def pixels(path):
    if b"PrivateTestKey" in path.read_bytes():
        raise RuntimeError(f"{path.name}: private source text retained in rendered copy")
    with path.open("rb") as source:
        header = source.read(24)
    if header[:8] != b"\x89PNG\r\n\x1a\n" or struct.unpack(">II", header[16:]) != (512, 288):
        raise RuntimeError(f"{path.name}: expected a 512x288 PNG")
    return ffmpeg("-i", path, "-frames:v", "1", "-pix_fmt", "rgb24", "-f", "rawvideo")


def check_stroke(data):
    for cx, cy in [(96, 68), (256, 144), (416, 220)]:
        patch = [3 * (y * 512 + x) for y in range(cy - 5, cy + 6) for x in range(cx - 5, cx + 6)]
        if not any(data[p:p+3] == bytes((97, 194, 255)) for p in patch):
            raise RuntimeError(f"missing annotation near image pixel {cx},{cy}")


class Workflow:
    def __init__(self, binary, output):
        self.binary = binary
        self.output = output
        self.log = output / "events.log"
        self.events = Path.home() / "records"
        self.events.mkdir()
        self.calls = 0
        script = self.events / "record.py"
        script.write_text(RECORD_PROVIDER)
        config = ["[providers]", 'ocr = "reader"', 'visual_search = "localsearch"']
        for provider in ("reader", "localsearch"):
            config.extend([f"[extensions.{provider}]", f"command = {json.dumps(sys.executable)}",
                           f"args = {json.dumps([str(script), provider])}"])
        Path(os.environ["LUNAR_SOLAR_CONFIG"]).write_text("\n".join(config) + "\n")
        sp.run([binary / "lunar", "config", "check"], check=True, timeout=4)

    def picture(self, name):
        target = self.output / f"{name}.png"
        capture(self.binary, target)
        return target

    def drag(self, wid, source, width, height, reverse):
        x("windowsize", "--sync", wid, width, height)
        wait(lambda: dimensions(wid) == (width, height), f"resize to {width}x{height}")
        desktop = tuple(map(int, x("getdisplaygeometry").split()))
        x("windowmove", wid, (desktop[0] - width) // 2, (desktop[1] - height) // 2)
        time.sleep(.25)
        frame = QImage(str(self.picture(f"canvas-{width}x{height}")))
        # Work in desktop pixels. The compact editor may collapse the brush inspector.
        red, teal = source.pixel(0, 0), source.pixel(source.width() - 1, 0)
        row = [frame.pixel(px, frame.height() // 2) for px in range(frame.width())]
        assert red in row and teal in row, f"missing two-color fixture at {width}x{height}"
        left, right = row.index(red), len(row) - row[::-1].index(teal)
        sample = left + (right - left) // 4
        rows = [py for py in range(frame.height()) if frame.pixel(sample, py) == red]
        assert rows, "missing left half of displayed image"
        top, bottom = rows[0], rows[-1] + 1
        cx, cy = (left + right) // 2, (top + bottom) // 2
        dx = round(160 * (right - left) / source.width())
        dy = round(76 * (bottom - top) / source.height())
        direction = -1 if reverse else 1
        x("mousemove", cx - direction * dx, cy - direction * dy, "mousedown", 1,
          "sleep", .04, "mousemove", cx, cy, "sleep", .04, "mousemove",
          cx + direction * dx, cy + direction * dy, "mouseup", 1)
        time.sleep(.12)
        return cx, cy

    @contextlib.contextmanager
    def viewer(self, *arguments):
        with self.log.open("ab") as log:
            proc = sp.Popen([self.binary / "lunar", *arguments], stdout=log, stderr=log)
            try:
                def viewer_window():
                    running(proc)
                    found = sp.run(["xdotool", "search", "--onlyvisible", "--pid", str(proc.pid)],
                                   capture_output=True, text=True, timeout=3)
                    return found.stdout.strip().splitlines()[-1] if found.returncode == 0 else None

                wid = wait(viewer_window, "visible viewer", 10)
                x("windowactivate", "--sync", wid)
                time.sleep(0.6)
                yield wid
                running(proc)
                key("ctrl+q")
                if proc.wait(timeout=5):
                    raise RuntimeError("viewer did not close cleanly")
            finally:
                if proc.poll() is None:
                    proc.terminate()
                    try:
                        proc.wait(timeout=2)
                    except sp.TimeoutExpired:
                        proc.kill()
                        proc.wait()

    def provider(self, name):
        event = self.events / f"{self.calls}.json"
        wait(event.exists, f"local provider {name}")
        actual, source = json.loads(event.read_text())
        if actual != name:
            raise RuntimeError(f"expected {name}, received {actual}")
        data = pixels(event.with_suffix(".png"))
        self.calls += 1
        time.sleep(0.2)
        scratch = Path(source)
        wait(lambda: not scratch.exists(), f"provider scratch file removed: {scratch}", timeout=2)
        return data, scratch

    def copy_file(self):
        target = self.output / "clipboard.png"
        sp.run([sys.executable, "-c",
                f"from {QImage.__module__} import QGuiApplication; import sys; "
                "app = QGuiApplication([]); assert app.clipboard().image().save(sys.argv[1])", target],
               check=True, timeout=5)
        return target

    def copied(self):
        return pixels(self.copy_file())

    def check_crop(self, image):
        source = QImage(str(image)).convertToFormat(QImage.Format.Format_RGB32)
        with self.viewer("edit", image, "--fullscreen") as wid:
            def press(px, py):
                x("mousemove", "--window", wid, px, py, "click", 1, "sleep", .15)

            def copy():
                key("ctrl+c")
                return QImage(str(self.copy_file())).convertToFormat(QImage.Format.Format_RGB32)

            # A 512x288 picture in this viewport starts at (310,159), scaled by 954/512.
            press(32, 90)
            for start, end in [((310, 159), (429, 233)), ((1264, 695), (1093, 557))]:
                x("mousemove", "--window", wid, *start, "mousedown", 1, "sleep", .04,
                  "mousemove", "--window", wid, *end, "mouseup", 1, "sleep", .12)
            self.picture("crop-selection")
            key("Return")
            cropped = copy()
            assert cropped == source.copy(64, 40, 356, 174), f"crop: {cropped.size()}"
            key("ctrl+z")
            assert copy() == source, "crop undo did not restore source"
            press(140, 388)
            x("type", "--clearmodifiers", "--delay", 16, "256")
            key("Return")
            resized = copy()
            assert (resized.width(), resized.height()) == (256, 144), f"resize: {resized.size()}"
            key("ctrl+z")
            assert copy() == source, "resize undo did not restore source"
        print("Mouse crop, copied pixels, resize ratio and both undos checked", flush=True)

    def folder_picker(self, wid, sheet):
        # Qt 6.4 can embed the picker in the viewer. A new X11 window is optional.
        def thumbnail(image):
            return ffmpeg("-i", image, "-vf", "scale=80:50", "-frames:v", "1",
                          "-pix_fmt", "gray", "-f", "rawvideo")

        before = thumbnail(sheet)

        def change(label):
            frame = self.picture(f"{label}-{time.monotonic_ns()}")
            current = thumbnail(frame)
            frame.replace(self.output / f"{label}.png")
            return sum(abs(a-b) > 18 for a, b in zip(before, current, strict=True)) / len(before)

        # Ignore caret and toast changes, then require the export sheet to return.
        key("alt+d")
        wait(lambda: change("export-folder") > 0.10, "folder picker")
        key("Escape")
        wait(lambda: x("getactivewindow") == wid and change("export-after-escape") < 0.02,
             "restored export sheet")

    def export(self, wid, source, name=None):
        target = source.with_name(name or f"{source.stem}-edit.png")
        key("ctrl+s")
        time.sleep(0.3)
        dialog = x("getactivewindow")
        sheet = self.picture("export-named" if name else "export-default")
        if name:
            if dialog == wid:
                self.folder_picker(wid, sheet)
                key("ctrl+a")
                x("type", "--clearmodifiers", "--delay", 12, source.name)
                key("Return")
                self.picture("export-collision")
            elif dimensions(dialog) == (600, 510):
                # Standalone Qt Basic dialogs put filenames above the format selector.
                x("mousemove", "--window", dialog, 200, 438, "click", 1)
            key("ctrl+a")
            x("type", "--clearmodifiers", "--delay", 12, target.name)
        if name and dialog == wid:
            w, h = dimensions(wid)
            x("mousemove", "--window", wid, w // 2 + 145, h // 2 + 67, "click", 1)
        else:
            key("Return")
        wait(lambda: target.exists() and x("getactivewindow") == wid, f"saved {target.name}")
        return pixels(target)

    def toggle_text(self, wid, turn_on):
        key("ctrl+shift+comma")
        time.sleep(0.28)
        w, _ = dimensions(wid)
        x("mousemove", "--window", wid, w - 34, 376, "click", 1)
        expected = "enabled" if turn_on else "disabled"

        def module_state():
            table = json.loads(sp.check_output([self.binary / "lunar", "modules", "list", "--json"], timeout=4))
            return next(item["state"] for item in table if item["module"] == "text")

        wait(lambda: module_state() == expected, f"text module {expected}")
        time.sleep(0.2)
        self.picture(f"text-{expected}")
        key("Escape")

    def check_controls(self, image, video):
        def changed(a, b):
            # Ignore small changes from video dithering and subpixel glyph edges.
            return sum(abs(qGray(a.pixel(i, j)) - qGray(b.pixel(i, j))) > 12
                       for i in range(a.width()) for j in range(a.height()))

        def snap(name):
            shot = QImage(str(self.picture(name)))
            assert (shot.width(), shot.height()) == (1280, 800)
            return shot

        with self.viewer("edit", image, "--fullscreen") as wid:
            x("mousemove", "--window", wid, 32, 342, "sleep", 0.12)
            # Six enabled header actions, then the rail from Crop to Highlighter.
            hover = snap("highlighter-hover").copy(66, 321, 132, 42)
            x("mousemove", "--window", wid, 670, 440, "sleep", 0.19)
            idle = snap("highlighter-idle").copy(66, 321, 132, 42)
            key(*(["Tab"] * 12))
            focus = snap("highlighter-tab").copy(66, 321, 132, 42)
            assert changed(hover, idle) > 1000 and changed(hover, focus) < 60, "missing or different Tab hint"
        with self.viewer("play", video, "--fullscreen", "--mpv=ao=null", "--pause", "--start", "1") as wid:
            # The controls hide on their own. Bring them back before the first picture.
            x("mousemove", "--window", wid, 640, 320, "sleep", 0.27)
            before = snap("rate-before")
            x("mousemove", "--window", wid, 1082, 760, "click", 1, "sleep", 0.24)
            popup = snap("rate-open")
            assert changed(before.copy(1000, 350, 80, 80), popup.copy(1000, 350, 80, 80)) < 60, "panel covered video"
            assert changed(before.copy(961, 659, 242, 37), popup.copy(961, 659, 242, 37)) > 6000, "missing rate choices"
            key("Right", "Return")
            x("mousemove", "--window", wid, 640, 320, "sleep", 0.27)
            after = snap("rate-changed")
            assert changed(before.copy(1056, 740, 50, 40), after.copy(1056, 740, 50, 40)) > 50, "rate unchanged"
            assert changed(before.copy(961, 659, 242, 37), after.copy(961, 659, 242, 37)) < 60, "rate picker stayed open"
            x("mousemove", "--window", wid, 40, 760, "sleep", 0.27)
            expanded = snap("volume-expanded")
            assert changed(expanded.copy(77, 756, 68, 8), after.copy(77, 756, 68, 8)) > 60, "missing volume slider"
            # The viewer context exits with Ctrl+Q while the rate picker has keyboard focus.
            x("mousemove", "--window", wid, 1082, 760, "click", 1, "sleep", 0.24)
        print("Hover and Tab hint, inline rate change and volume reveal checked", flush=True)

    def check_text_position(self):
        path = Path.home() / "registration.png"
        image = QImage(512, 288, QImage.Format.Format_RGB32)
        image.fill(QColor("#16181b"))
        with QPainter(image) as painter:
            painter.fillRect(196, 120, 120, 48, QColor("#f5dd46"))
        assert image.save(str(path))
        # The image fits by height, so a new top bar changes both scale and origin.
        with self.viewer("open", path, "--fit", "1200x576") as wid:
            pos = dict(line.split("=", 1) for line in x("getwindowgeometry", "--shell", wid).splitlines())

            def bounds(name):
                frame = QImage(str(self.picture("registration-" + name))).copy(int(pos["X"]), int(pos["Y"]), 1200, 576)
                # Text mode dims the image. Locate yellow by chroma rather than brightness.
                def yellow(pixel):
                    return qGreen(pixel) - qBlue(pixel) > 64
                cols = [i for i in range(150, 1050) if yellow(frame.pixel(i, 288))]
                rows = [i for i in range(110, 440) if yellow(frame.pixel(600, i))]
                assert cols and rows, f"{name}: missing registration mark"
                return cols[0], rows[0], cols[-1], rows[-1]

            key("equal", "equal", "equal")
            time.sleep(.1)
            centered = bounds("centered")
            x("mousemove", "--window", wid, 600, 288, "mousedown", 1, "sleep", .04,
              "mousemove", "--window", wid, 660, 260, "sleep", .05, "mouseup", 1)
            before = bounds("before")
            left, top, right, bottom = before
            assert right - left >= 400 and bottom - top >= 150, f"zoom failed: {before}"
            assert abs(left - centered[0] - 60) <= 1 and abs(top - centered[1] + 28) <= 1, (centered, before)
            x("key", "--clearmodifiers", "ctrl+t", "sleep", .05)
            entering = bounds("entering")
            self.provider("reader")
            active = bounds("active")
            key("minus")
            assert bounds("rescaled") != active, "zoom in text mode did not change the image"
            key("Escape")
            time.sleep(.15)
            restored = bounds("restored")
            for state, edges in [("entering", entering), ("active", active), ("restored", restored)]:
                assert max(abs(a - b) for a, b in zip(before, edges)) <= 1, (state, before, edges)
            print(f"Zoomed Ctrl+T registration: {before}, {entering}, {active}, {restored}", flush=True)

    def check_brush_size(self, image):
        with self.viewer("edit", image, "--fullscreen") as wid:
            def click(px, py):
                x("mousemove", "--window", wid, px, py, "click", 1, "sleep", .14)

            def at(name, expected):
                frame = QImage(str(self.picture(name)))
                # Six pixels above centre only the thumb reaches this row.
                lit = [px for px in range(80, 278) if frame.pixelColor(px, 204).green() > 165]
                assert lit and abs((lit[0] + lit[-1]) / 2 - expected) <= 2, (name, lit, expected)

            click(32, 342)  # Highlighter
            click(168, 210)
            at("brush-click", 168)
            key("Home")
            at("brush-min", 87)
            key("End")
            at("brush-max", 271)
            click(32, 294)  # Pen has a narrower range
            click(32, 342)
            at("brush-restored", 271)
        print("Brush size, Home and End and per-tool range restoration checked", flush=True)

    def run(self):
        image, video = fixtures()
        self.check_text_position()
        self.check_controls(image, video)
        self.check_crop(image)
        label_fixture(image)
        original = image.read_bytes()
        source = QImage(str(image))
        with self.viewer("edit", image, "--fit", "960x680") as wid:
            for n, (w, h) in enumerate([(480, 360), (639, 450), (640, 480), (789, 520),
                                        (790, 540), (960, 680)]):
                if n:
                    key("ctrl+z")
                cx, cy = self.drag(wid, source, w, h, n % 2)
                self.picture(f"drag-{w}x{h}")
                key("ctrl+t")
                marked, _ = self.provider("reader")
                check_stroke(marked)
                key("Escape")
                print(f"{w}x{h} drag and OCR input checked", flush=True)
            key("e")
            x("mousemove", cx, cy - 40, "mousedown", 1, "sleep", .04,
              "mousemove", cx, cy + 40, "mouseup", 1)
            key("ctrl+c")
            erased = self.copied()
            base = ffmpeg("-i", image, "-frames:v", "1", "-pix_fmt", "rgb24", "-f", "rawvideo")
            for col, row, data in [(256, 144, base), (96, 68, marked), (416, 220, marked)]:
                start = 3 * (row * 512 + col)
                assert erased[start:start+3] == data[start:start+3]
            assert erased != marked and erased != base
            key("ctrl+z")
            key("ctrl+c")
            assert self.copied() == marked
            print("Editor eraser, copy, and undo preserved the source and unaffected marks", flush=True)
            for name in [None, "marked copy.png"]:
                exported = self.export(wid, image, name)
                if exported != marked or image.read_bytes() != original:
                    raise RuntimeError("export pixels differ from displayed edits or original was modified")
            print("Enter exported a default copy and Ctrl+A renamed a second copy", flush=True)
            key("ctrl+t")
            after, path = self.provider("reader")
            if after != exported:
                raise RuntimeError(f"post-export OCR received different pixels from {path.name}")
            self.picture("post-export-ocr")
            key("Escape")
            print("Export a copy preserved the source and supplied edited pixels to Ctrl+T", flush=True)
            self.toggle_text(wid, False)
        with self.viewer("open", image, "--fit", "960x680") as wid:
            key("ctrl+t")
            time.sleep(0.5)
            if len(list(self.events.glob("*.json"))) != self.calls:
                raise RuntimeError("Ctrl+T invoked a provider while text was disabled")
            self.toggle_text(wid, True)
            print("Text disabled, respected after relaunch and enabled again", flush=True)
        with self.viewer("play", video, "--fit", "960x680", "--no-audio", "--mpv", "ao=null",
                         "--pause", "--start", "0.5") as wid:
            wait(lambda: visible(self.preview()), "rendered video")
            key("ctrl+t")
            frame, path = self.provider("reader")
            if path == video or not visible(self.events / f"{self.calls - 1}.png"):
                raise RuntimeError("OCR did not receive a rendered frame")
            key("Escape")
            self.picture("frame-actions")
            x("mousemove", "--window", wid, 668, 31, "click", 1)
            wait(lambda: self.copied() == frame, "copy button delivered the paused frame")
            x("mousemove", "--window", wid, 762, 31, "click", 1)
            local, path = self.provider("localsearch")
            if path == video or local != frame:
                raise RuntimeError("local visual search did not receive the paused frame")
            self.picture("local-frame-provider")
            print("Ctrl+T and local visual search received the same paused frame", flush=True)
        self.check_brush_size(image)
        diagnostics = self.log.read_text(errors="replace")
        if "qrc:/" in diagnostics or "Binding loop" in diagnostics:
            raise RuntimeError(diagnostics[-1500:])

    def preview(self):
        return self.picture(f"video-{time.monotonic_ns()}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", type=Path, default=Path(__file__).resolve().parents[1] / "build/bin")
    parser.add_argument("--out", type=Path, help="keep test screenshots in a new subdirectory")
    args = parser.parse_args()
    binary = args.bin.resolve(strict=True)
    if os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY"):
        parser.error("run without an existing display inside a disposable session")
    with tempfile.TemporaryDirectory(prefix="lunar-actions-") as tmp:
        root = Path(tmp)
        if args.out:
            args.out.mkdir(exist_ok=True, parents=True)
            output = Path(tempfile.mkdtemp(prefix="gui-actions-", dir=args.out.resolve()))
            print(f"Results: {output}", flush=True)
        else:
            output = root / "results"
            output.mkdir()
        env = {key: os.environ[key] for key in ("PATH", "LD_LIBRARY_PATH", "XDG_DATA_DIRS", "USER")
               if key in os.environ}
        env.update(HOME=tmp, TMPDIR=tmp, XDG_CACHE_HOME=tmp, XDG_CONFIG_HOME=tmp, XDG_DATA_HOME=tmp,
                   XDG_RUNTIME_DIR=tmp, LUNAR_SOLAR_CONFIG=str(root / "lunar.toml"), LANG="C.UTF-8",
                   QT_FORCE_STDERR_LOGGING="1", QT_IM_MODULE="compose", NO_AT_BRIDGE="1",
                   LIBGL_ALWAYS_SOFTWARE="1", LP_NUM_THREADS="2",
                   DBUS_SESSION_BUS_ADDRESS=f"unix:path={tmp}/no-session-bus",
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={tmp}/no-system-bus")
        mesa = Path("/usr/share/glvnd/egl_vendor.d/50_mesa.json")
        if mesa.exists():
            env.update(__EGL_VENDOR_LIBRARY_FILENAMES=str(mesa), __GLX_VENDOR_LIBRARY_NAME="mesa")
        os.environ.clear()
        os.environ.update(env)
        os.chdir(tmp)
        sessions, _ = screen("openbox")
        try:
            workflow = Workflow(binary, output)
            workflow.run()
        finally:
            for session in sessions:
                session.terminate()
                try:
                    session.wait(timeout=3)
                except sp.TimeoutExpired:
                    session.kill()
                    session.wait()


if __name__ == "__main__":
    main()
