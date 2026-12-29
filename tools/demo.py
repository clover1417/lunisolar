#!/usr/bin/env python3
"""Record Lunar in a disposable X11 session. Run with make demo."""

from importlib import import_module
import math
import os
from pathlib import Path
import signal
import subprocess as sp
import sys
import tempfile
import time

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))
from desktops.run import running, screen

controls = import_module("player-controls")
x = controls.x
SIZE = 960, 490
GEOMETRY = "%dx%d" % SIZE
FRAME_BYTES = 4 * SIZE[0] * SIZE[1]
FPS = 25
START = 346, 348
FFMPEG = ["ffmpeg", "-nostdin", "-v", "error"]


def film():
    # Enlarge each pixel to 7x7 before panning in single screen pixels.
    Path("media").mkdir()
    path = Path("media/Bay.mkv").resolve()
    filters = ("scale=iw*7:ih*7:flags=neighbor,"
               "crop=960:490:'1050+259*(1-cos(PI*clip((n-5)/45,0,1)))/2':0")
    sp.run([*FFMPEG, "-filter_threads", "1", "-loop", "1", "-framerate", str(FPS),
            "-threads", "1", "-i", ROOT / "assets/bay.png", "-vf", filters,
            "-t", "5", "-pix_fmt", "bgr0", "-c:v", "ffv1", "-threads", "1", path],
           check=True, timeout=25)
    return path


def geometry(window):
    fields = dict(line.split("=") for line in x("getwindowgeometry", "--shell", window).splitlines())
    if (int(fields["WIDTH"]), int(fields["HEIGHT"])) != SIZE:
        raise RuntimeError(f"Unexpected Lunar window: {fields}")
    return int(fields["X"]), int(fields["Y"])


def move(px, py, seconds, bend=0):
    pos = dict(line.split("=") for line in x("getmouselocation", "--shell").splitlines())
    ax, ay = int(pos["X"]), int(pos["Y"])
    start = time.monotonic()
    while True:
        t = min(1, (time.monotonic() - start) / seconds)
        eased = t * t * (3 - 2 * t)
        x("mousemove", round(ax + (px - ax) * eased),
          round(ay + (py - ay) * eased + bend * math.sin(math.pi * eased)))
        if t == 1:
            return
        time.sleep(0.012)


def click():
    time.sleep(0.035)
    x("mousedown", 1)
    time.sleep(0.055)
    x("mouseup", 1)


def drag(*path):
    time.sleep(0.05)
    x("mousedown", 1)
    move(*path)
    x("mouseup", 1)


def story(player, origin):
    x("key", "space")
    time.sleep(1.72)
    move(480, 440, 0.38, -16)
    click()
    move(553, 38, 0.56)
    click()  # Open this video frame in Lunar's editor.
    move(379, 107, 0.26, 18)
    time.sleep(0.46)
    editor = x("getactivewindow")
    if editor == player or geometry(editor) != origin:
        raise RuntimeError("The editor did not open over the player")

    x("key", "a")
    move(151, 326, 0.38, 14)
    click()  # Yellow ink
    move(146, 211, 0.23)
    click()  # 8 px
    move(746, 210, 0.48, -26)
    drag(620, 158, 0.46)
    time.sleep(0.13)

    x("key", "t")
    move(568, 290, 0.28)
    click()
    move(781, 375, 0.26, 12)
    x("type", "--delay", 85, "Moonrise")
    x("key", "ctrl+Return")
    time.sleep(0.11)

    # Grab the shaft, clear of the handles at the ends and the midpoint.
    x("key", "v")
    move(707, 194, 0.35)
    click()
    time.sleep(0.22)
    drag(604, 248, 0.72, 10)
    move(716, 241, 0.28, -9)
    time.sleep(0.26)

    x("key", "p")
    move(175, 211, 0.43, -12)
    click()
    move(535, 333, 0.40, 26)
    drag(766, 329, 0.59, -3)
    time.sleep(0.17)
    x("key", "e")
    move(686, 327, 0.30, 20)
    drag(611, 329, 0.58)
    move(825, 372, 0.36, 26)
    time.sleep(1.60)

    # The editor opens over the player. Switch back, rewind, and play again.
    x("key", "alt+Tab")
    time.sleep(0.12)
    if x("getactivewindow") != player:
        raise RuntimeError("Could not return to the original player")
    x("key", "Left")
    move(*START, 0.46, -21)
    time.sleep(0.14)
    x("key", "space")
    time.sleep(0.50)


def record(bindir):
    if Path.cwd() != Path.home() or "DISPLAY" in os.environ or "WAYLAND_DISPLAY" in os.environ:
        raise RuntimeError("Recording requires a private session")
    movie = film()
    Path("openbox").mkdir()
    Path("openbox/rc.xml").write_text(f"""<openbox_config xmlns="http://openbox.org/3.4/rc">
<theme><name>Clearlooks</name></theme>
<keyboard><keybind key="A-Tab"><action name="NextWindow">
<interactive>no</interactive></action></keybind></keyboard>
<applications><application type="normal" class="*">
<decor>no</decor><focus>yes</focus>
<position force="yes"><x>0</x><y>0</y></position>
<size><width>{SIZE[0]}</width><height>{SIZE[1]}</height></size>
</application></applications></openbox_config>""")
    desktop, _ = screen("openbox")
    x("mousemove", *START)
    with controls.Window(bindir, Path.cwd(), movie, "--pause", "--start", "2",
                         "--fit", GEOMETRY, "--mpv", "dither-depth=no") as player:
        capture(player.id)
    for proc in desktop:
        proc.terminate()
        proc.wait(timeout=3)


def capture(player):
    raw = Path("take.raw")
    left, top = geometry(player)
    # Start both passes with the same rewind, including the time readout.
    x("key", "Left")
    time.sleep(0.55)
    display = f"{os.environ['DISPLAY']}+{left},{top}"
    grab = sp.Popen([*FFMPEG, "-f", "x11grab", "-video_size", GEOMETRY,
                     "-framerate", str(FPS), "-draw_mouse", "1", "-probesize", "32",
                     "-i", display, "-t", "18", "-c:v", "copy", "-f", "rawvideo", raw])
    while not raw.exists() or raw.stat().st_size < 3 * FRAME_BYTES:
        running(grab)
        time.sleep(0.01)
    story(player, (left, top))
    running(grab)
    grab.send_signal(signal.SIGINT)
    if grab.wait(timeout=4) not in (0, 255):
        raise RuntimeError("X11 recording failed")


def loop(raw):
    frames = []
    with raw.open("rb") as stream:
        while data := stream.read(FRAME_BYTES):
            frames.append(Image.frombytes("RGB", SIZE, data, "raw", "BGRX"))
    if len(frames) < 12 * FPS:
        raise RuntimeError("Incomplete X11 recording")
    # Trim only the lead-in and tail. Find the same real playback frame at
    # both ends, including the cursor, control animations and playhead.
    for start in reversed(range(FPS // 2)):
        for end in range(len(frames) - FPS, len(frames)):
            if 12 * FPS <= end - start + 1 <= 16 * FPS and frames[start] == frames[end]:
                return frames[start:end + 1]
    raise RuntimeError("No seamless loop between 12 and 16 seconds")


def encode(work, output):
    frames = loop(work / "take.raw")
    result = work / "lunar.webp"
    frames[0].save(result, save_all=True, append_images=frames[1:], duration=1000 // FPS,
                   loop=0, lossless=True, method=4, quality=90, minimize_size=True)
    size = result.stat().st_size
    if size > 2_500_000:
        raise RuntimeError(f"Demo exceeds 2.5 MB: {size:,} bytes")
    with Image.open(result) as animation:
        first = animation.tobytes()
        animation.seek(animation.n_frames - 1)
        if animation.tobytes() != first:
            raise RuntimeError("Encoded loop ends on a different frame")
    result.replace(output)
    print(f"{output}: {size:,} bytes, {GEOMETRY}, {len(frames) / FPS:.2f} s at {FPS} fps")


def main(build):
    deps = ROOT.parent / "glim/build-review/deps/usr"
    with tempfile.TemporaryDirectory(dir=build) as tmp:
        env = dict(PATH=f"{deps}/bin:/usr/bin:/bin", LD_LIBRARY_PATH=f"{deps}/lib",
                   XDG_DATA_DIRS=f"{deps}/share:/usr/share", HOME=tmp, TMPDIR=tmp,
                   XDG_RUNTIME_DIR=tmp, XDG_CONFIG_HOME=tmp, USER="demo", LANG="C.UTF-8",
                   QSG_DISTANCEFIELD_ANTIALIASING="gray",
                   NO_AT_BRIDGE="1", QT_IM_MODULE="compose", PULSE_SERVER=f"unix:{tmp}/silent",
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={tmp}/no-system-bus",
                   LIBGL_ALWAYS_SOFTWARE="1", LP_NUM_THREADS="1", __GLX_VENDOR_LIBRARY_NAME="mesa")
        mesa = Path("/usr/share/glvnd/egl_vendor.d/50_mesa.json")
        if mesa.exists():
            env["__EGL_VENDOR_LIBRARY_FILENAMES"] = str(mesa)
        cmd = ["dbus-run-session", "--", sys.executable, "-B", Path(__file__).resolve(),
               "--inside", build / "app/bin"]
        log = build / "session.log"
        with log.open("wb") as out:
            proc = sp.Popen(cmd, cwd=tmp, env=env, start_new_session=True, stdout=out, stderr=sp.STDOUT)
            try:
                if proc.wait(timeout=55):
                    events = Path(tmp) / "events.log"
                    if events.is_file():
                        out.write(events.read_bytes())
                    raise RuntimeError(f"Demo session failed, see {log}")
            finally:
                try:
                    os.killpg(proc.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
                proc.wait(timeout=3)
        encode(Path(tmp), build / "lunar.webp")


if __name__ == "__main__":
    if sys.argv[1] == "--inside":
        record(Path(sys.argv[2]))
    else:
        main(Path(sys.argv[1]).resolve())
