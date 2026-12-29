#!/usr/bin/env python3
"""Check the player's fades, manual hide and automatic idle behavior on a disposable Xvfb."""
import argparse
import os
from pathlib import Path
import subprocess as sp
import tempfile
import time

from desktops.run import running, screen

SIZE = 160, 90
RATE = 20


def x(*args):
    return sp.check_output(["xdotool", *map(str, args)], text=True, timeout=5).strip()


def key(*keys):
    x("key", "--clearmodifiers", *keys)


def movie(path, seconds=70, sound=False):
    # One plain color per frame. No pixel in it is near white, so near white pixels belong to the controls.
    colors = ((40 + 3 * n % 120, 90, 150) if n else (128, 128, 128) for n in range(seconds * RATE))
    data = b"".join(bytes(rgb) * (SIZE[0] * SIZE[1]) for rgb in colors)
    audio = ["-f", "lavfi", "-i", f"sine=frequency=330:duration={seconds}"] if sound else []
    sp.run(["ffmpeg", "-v", "error", "-nostdin", "-f", "rawvideo", "-pixel_format", "rgb24", "-s",
            "%dx%d" % SIZE, "-framerate", str(RATE), "-i", "-", *audio, "-threads", "1", "-c:v", "ffv1", path],
           input=data, check=True, timeout=30)


class Window:
    def __init__(self, binary, out, *args):
        self.out = out
        self.log = (out / "events.log").open("ab")
        self.proc = sp.Popen([binary / "lunar", "play", *args, "--mpv", "ao=null"], stdout=self.log, stderr=self.log)
        for _ in range(160):
            running(self.proc)
            found = sp.run(["xdotool", "search", "--onlyvisible", "--pid", str(self.proc.pid)],
                           capture_output=True, text=True, timeout=3)
            if found.returncode == 0:
                break
            time.sleep(0.05)
        else:
            raise TimeoutError("no visible player")
        self.id = found.stdout.splitlines()[-1]
        x("windowactivate", "--sync", self.id)
        time.sleep(1)

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.proc.kill()
        self.proc.wait()
        self.log.close()

    def size(self, width, height):
        x("windowsize", "--sync", self.id, width, height)
        x("windowmove", self.id, 0, 0)
        time.sleep(0.4)
        self.width, self.height = width, height

    def move(self, u, v):
        """Glide to a position given as a share of the window, with offsets in pixels when above one."""
        px = round(u * self.width) if 0 <= u <= 1 else round(u % self.width)
        py = round(v * self.height) if 0 <= v <= 1 else round(v % self.height)
        for step in range(6, -1, -1):
            x("mousemove", "--window", self.id, max(0, px - 4 * step), max(0, py - 2 * step))
            time.sleep(0.015)

    def grab(self, mouse):
        return sp.check_output(["ffmpeg", "-v", "error", "-nostdin", "-f", "x11grab", "-draw_mouse", str(int(mouse)),
                                "-video_size", f"{self.width}x{self.height}", "-i", os.environ["DISPLAY"],
                                "-frames:v", "1", "-pix_fmt", "rgb24", "-f", "rawvideo", "-"], timeout=8)

    def frame(self, name, mouse=False):
        pixels = self.grab(mouse)
        sp.run(["ffmpeg", "-v", "error", "-nostdin", "-y", "-f", "rawvideo", "-pixel_format", "rgb24", "-s",
                f"{self.width}x{self.height}", "-i", "-", self.out / f"{name}.png"], input=pixels, check=True, timeout=8)
        return pixels

    def look(self, name):
        plain, pointed = self.grab(False), self.frame(name, True)
        white = sum(min(plain[i:i + 3]) > 150 for i in range(0, len(plain), 3))
        # A playing movie changes between the two pictures, a pointer adds black or white.
        pointer = sum(min(pointed[i:i + 3]) > 240 or max(pointed[i:i + 3]) < 12 for i in range(0, len(pointed), 3)) \
            - sum(min(plain[i:i + 3]) > 240 or max(plain[i:i + 3]) < 12 for i in range(0, len(plain), 3))
        return white > 20, pointer > 8, white, pointer

    def playing(self):
        center = 3 * (self.width * (self.height // 2) + self.width // 3)
        first = self.grab(False)[center:center + 3]
        time.sleep(0.35)
        return self.grab(False)[center:center + 3] != first


class Checks:
    def __init__(self, window, prefix):
        self.window, self.prefix, self.failed = window, prefix, []

    def expect(self, name, wanted, found):
        text = f"{self.prefix}-{name}"
        print(f"{'ok  ' if wanted == found else 'FAIL'} {text}: expected {wanted}, found {found}", flush=True)
        if wanted != found:
            self.failed.append(text)

    def rest(self, name, leaves=True):
        """The controls are there half a second after the last input and gone after three."""
        began = time.monotonic()
        time.sleep(0.5)
        controls, *_ = self.window.look(f"{self.prefix}-{name}-early")
        self.expect(f"{name} at 0.5 s", "controls", "controls" if controls else "nothing")
        time.sleep(max(0, began + 3 - time.monotonic()))
        controls, pointer, white, change = self.window.look(f"{self.prefix}-{name}-late")
        found = " and ".join([*["controls"] * controls, *["pointer"] * pointer]) or "nothing"
        self.expect(f"{name} at 3 s", "nothing" if leaves else "controls and pointer", found)


def manual_hide(window):
    """A neutral first frame exposes tinted fades and any chrome left on the picture."""
    check = Checks(window, "manual")

    def bare(pixels):
        low, high = min(pixels), max(pixels)
        return 120 <= low <= high <= 136 and high - low <= 4

    window.size(1120, 630)
    window.move(0.5, 0.5)
    time.sleep(0.3)
    shown = window.frame("manual-visible")
    for name, y in (("top", 5), ("bottom", window.height - 6)):
        i = 3 * (window.width * y + window.width // 2)
        rgb = tuple(shown[i:i + 3])
        check.expect(f"{name} fade {rgb}", "neutral dark",
                     "neutral dark" if max(rgb) <= 64 and max(rgb) - min(rgb) <= 3 else "light or tinted")
    key("h")
    time.sleep(0.2)
    check.expect("H immediately clears the picture", True, bare(window.frame("manual-immediate")))
    window.move(0.72, 0.75)
    time.sleep(0.3)
    check.expect("motion leaves controls and pointer hidden", (False, False), window.look("manual-motion")[:2])
    key("h")
    time.sleep(0.3)
    check.expect("H restores controls", True, window.look("manual-restored")[0])
    window.size(720, 405)
    window.move(212, 30)
    time.sleep(0.25)
    window.frame("manual-button")
    x("click", 1)
    time.sleep(0.2)
    check.expect("hide button", True, bare(window.frame("manual-button-hidden")))
    window.move(0.5, 0.5)
    x("click", 1)
    time.sleep(0.3)
    check.expect("click restores controls", True, window.look("manual-click")[0])
    check.expect("click keeps paused frame", False, window.playing())
    key("F11")
    time.sleep(0.6)
    window.width, window.height = 1280, 800
    window.move(0.5, 0.45)
    key("h")
    time.sleep(0.3)
    check.expect("fullscreen hide", False, window.look("manual-full")[0])
    key("Escape")
    time.sleep(0.4)
    geometry = dict(line.split("=", 1) for line in x("getwindowgeometry", "--shell", window.id).splitlines())
    window.width, window.height = int(geometry["WIDTH"]), int(geometry["HEIGHT"])
    check.expect("Escape preserves fullscreen", (1280, 800), (window.width, window.height))
    check.expect("Escape restores controls", True, window.look("manual-escape")[0])
    window.move(0.5, 0.5)
    key("space")
    time.sleep(0.3)
    check.expect("video starts", True, window.playing())
    key("h")
    time.sleep(0.25)
    x("click", 1)
    time.sleep(0.3)
    check.expect("click keeps video playing", True, window.playing())
    return check.failed


def hover(window, check):
    """The seek bar names the time under the pointer, also during and after a drag."""
    def label(name, share):
        time.sleep(0.4)
        left, top, data = round(share * window.width) - 30, window.height - 120, window.grab(False)
        window.look(f"{check.prefix}-{name}")
        lit = sum(min(data[i:i + 3]) > 200 for y in range(top, top + 22)
                  for i in range(3 * (y * window.width + left), 3 * (y * window.width + left + 60), 3))
        return "time" if lit > 40 else "nothing"

    window.move(0.6, -84)
    check.expect("time over the seek bar", "time", label("hover", 0.6))
    x("mousedown", 1)
    window.move(0.7, -84)
    check.expect("time while dragging", "time", label("drag", 0.7))
    x("mouseup", 1)
    window.move(0.3, -84)
    check.expect("time after dragging", "time", label("hover-again", 0.3))
    window.move(0.3, 0.5)
    check.expect("time away from the seek bar", "nothing", label("hover-away", 0.3))


def desk(window, prefix):
    check = Checks(window, prefix)
    window.move(0.5, 0.5)
    check.rest("playing")
    x("click", 1)
    check.expect("first click after hiding", "paused", "playing" if window.playing() else "paused")
    window.move(0.45, 0.5)
    check.rest("paused")
    window.move(0.5, -84)
    check.rest("paused-seek-bar")
    window.move(-60, 30)
    check.rest("paused-top-button")
    x("click", 1)
    check.expect("click where a button was", "playing", "playing" if window.playing() else "paused")
    window.move(0.5, -84)
    check.rest("playing-seek-bar")
    window.move(0.5, 0.4)
    time.sleep(0.2)
    x("click", 3)
    check.rest("menu", leaves=False)
    key("Escape")
    check.rest("menu-closed")
    window.move(0.4, -84)
    x("mousedown", 1)
    window.move(0.45, -84)
    check.rest("held-slider", leaves=False)
    time.sleep(2)
    controls, *_ = window.look(f"{prefix}-held-slider-long")
    check.expect("held slider at 5 s", "controls", "controls" if controls else "nothing")
    x("mouseup", 1)
    check.rest("released-slider")
    key("Tab")
    time.sleep(0.4)
    key("Tab")
    check.rest("focused-button", leaves=False)
    key("shift+Tab")
    check.rest("backtab-button", leaves=False)
    window.move(0.45, 0.47)
    check.rest("pointer-after-tab")
    before = window.playing()
    key("space")
    check.expect("space after hiding", "changed", "changed" if window.playing() != before else "same")
    check.rest("after-space")
    for _ in range(8):
        # Nothing may wake up by itself.
        time.sleep(0.4)
        controls, *_ = window.look(f"{prefix}-still")
        if controls:
            check.expect("still mouse", "nothing", "controls")
            break
    return check.failed


def report(failed, out):
    if "qrc:/" in (out / "events.log").read_text(errors="replace"):
        failed.append("interface errors in events.log")
    if failed:
        raise SystemExit(f"{len(failed)} checks failed: " + ", ".join(failed))
    print("Player controls checks passed", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", type=Path, default=Path(__file__).resolve().parents[1] / "build/bin")
    parser.add_argument("--out", type=Path, default=Path("player-controls"))
    parser.add_argument("--hide-only", action="store_true", help="only test the fades and manual hide controls")
    args = parser.parse_args()
    if os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY"):
        parser.error("run without an existing display inside a disposable session")
    binary, out = args.bin.resolve(strict=True), args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="lunar-controls-") as tmp:
        env = {name: os.environ[name] for name in ("PATH", "LD_LIBRARY_PATH", "XDG_DATA_DIRS", "USER")
               if name in os.environ}
        env.update(HOME=tmp, TMPDIR=tmp, XDG_CACHE_HOME=tmp, XDG_CONFIG_HOME=tmp, XDG_DATA_HOME=tmp,
                   XDG_RUNTIME_DIR=tmp, LANG="C.UTF-8", QT_FORCE_STDERR_LOGGING="1", QT_IM_MODULE="compose",
                   NO_AT_BRIDGE="1", LIBGL_ALWAYS_SOFTWARE="1", LP_NUM_THREADS="2",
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
            film, song = Path(tmp) / "plain.mkv", Path(tmp) / "song.m4a"
            movie(film, seconds=12 if args.hide_only else 70)
            with Window(binary, out, film, "--pause", "--fit", "1120x630") as window:
                failed = manual_hide(window)
            if args.hide_only:
                return report(failed, out)
            sp.run(["ffmpeg", "-v", "error", "-nostdin", "-f", "lavfi", "-i", "sine=frequency=330:duration=30",
                    "-c:a", "aac", song], check=True, timeout=20)
            # The drag ends at 70%. Reusing that playhead lets EOF wake the controls
            # in the middle of the menu dismissal check on slower desktops.
            with Window(binary, out, film) as window:
                window.size(1100, 720)
                seek = Checks(window, "window")
                hover(window, seek)
                failed += seek.failed
            with Window(binary, out, film) as window:
                window.size(1100, 720)
                failed += desk(window, "window")
                window.move(0.5, 0.5)
                key("F11")
                time.sleep(0.6)
                window.width, window.height = 1280, 800
                window.move(0.52, 0.5)
                full = Checks(window, "fullscreen")
                full.rest("resting")
                x("click", 1)
                full.rest("clicked")
                before = window.playing()
                x("click", "--repeat", 2, "--delay", 90, 1)
                time.sleep(0.6)
                full.expect("double click keeps playing or paused", before, window.playing())
                size = x("getwindowgeometry", "--shell", window.id)
                full.expect("double click", "window", "window" if "WIDTH=1280" not in size else "fullscreen")
                failed += full.failed
            with Window(binary, out, film) as window:
                window.size(520, 760)
                small = Checks(window, "small")
                window.move(0.5, 0.6)
                small.rest("playing")
                x("click", 5)
                time.sleep(0.3)
                notice, *_ = window.look("small-volume")
                small.expect("volume after hiding", "shown", "shown" if notice else "nothing")
                time.sleep(3.2)
                key("space")
                small.rest("paused")
                key("ctrl+e")
                small.rest("trimming", leaves=False)
                key("ctrl+e")
                small.rest("trimmed")
                failed += small.failed
            with Window(binary, out, song) as window:
                window.size(1100, 720)
                sound = Checks(window, "sound")
                window.move(0.5, 0.3)
                sound.rest("playing", leaves=False)
                failed += sound.failed
        finally:
            for session in sessions:
                session.terminate()
                try:
                    session.wait(timeout=3)
                except sp.TimeoutExpired:
                    session.kill()
                    session.wait()
    report(failed, out)


if __name__ == "__main__":
    main()
