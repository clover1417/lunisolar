#!/usr/bin/env python3
"""Run the built application on disposable X11 and Wayland displays."""

import argparse
import concurrent.futures
import json
import os
from pathlib import Path
import re
import secrets
import select
import shutil
import signal
import struct
import subprocess as sp
import sys
import tempfile
import time

HERE = Path(__file__).resolve().parent
X11 = {
    "xvfb": [],
    "xfwm4": ["xfwm4", "--compositor=off"],
    "marco": ["marco"],
    "cinnamon": ["cinnamon"],
    "kwin-x11": ["kwin_x11"],
    "openbox": ["openbox"],
    "i3": ["i3", "-c", "/dev/null"],
    "awesome": ["awesome", "-c", HERE / "awesome.lua"],
    "bspwm": ["bspwm", "-c", "/bin/true"],
    "icewm": ["icewm"],
    "fluxbox": ["fluxbox"],
    "herbstluftwm": ["herbstluftwm", "-c", "/bin/true"],
    "fvwm3": ["fvwm3"],
    "jwm": ["jwm"],
    "blackbox": ["blackbox"],
}
WESTON_OPTIONS = ["--shell=kiosk-shell.so", "--use-pixman", "--no-config", "--width=1280", "--height=800"]
WAYLAND = {
    # Older Sway checks the loaded kernel modules before selecting the headless pixman backend.
    "sway": ["sway", "--unsupported-gpu", "-c", HERE / "sway.conf"],
    "kwin": ["kwin_wayland", "--no-lockscreen", "--no-kactivities", "--virtual",
             "--width", "1280", "--height", "800", "--socket", "wayland-lunar"],
    "gnome": ["gnome-shell", "--headless", "--wayland", "--no-x11", "--wayland-display",
              "wayland-lunar", "--virtual-monitor", "1280x800"],
    "labwc": ["labwc"],
    "cage": ["cage", "--", "sleep", "infinity"],
    "river-classic": [shutil.which("river-classic") or "river", "-no-xwayland", "-c", "true"],
    "weston": ["weston", "--backend=headless-backend.so", *WESTON_OPTIONS],
    "weston-x11": ["weston", "--backend=x11-backend.so", *WESTON_OPTIONS],
    "niri": ["niri", "-c", HERE / "niri.kdl"],
    "hyprland": ["Hyprland", "--config", HERE / "hyprland.lua"],
    "cosmic": ["cosmic-comp"],
}
NESTED = {"hyprland", "niri", "cosmic"}


def running(proc):
    if proc.poll() is not None:
        raise RuntimeError(f"{proc.args[0]} exited with status {proc.returncode}")


def x11(name):
    auth = Path.home() / "Xauthority"
    # FamilyWild and a blank display number let Xvfb atomically select a free display.
    auth.write_bytes(struct.pack(">HHHH", 65535, 0, 0, 18) + b"MIT-MAGIC-COOKIE-1"
                     + struct.pack(">H", 16) + secrets.token_bytes(16))
    os.environ["XAUTHORITY"] = str(auth)
    geometry = ["-screen", "0", "1280x800x24"]
    # Some Xvfb versions keep a separate 1280x1024 output even with a smaller screen.
    if b"-crtcs" in sp.run(["Xvfb", "-help"], stdout=sp.PIPE, stderr=sp.STDOUT, timeout=4).stdout:
        geometry += ["-crtcs", "1@1280x800"]
    read_fd, write_fd = os.pipe()
    with os.fdopen(read_fd, "rb") as reader:
        with os.fdopen(write_fd, "wb"):
            server = sp.Popen(["Xvfb", "-displayfd", str(write_fd), *geometry,
                               "-nolisten", "tcp", "-noreset", "-auth", auth], pass_fds=(write_fd,))
        if not select.select([reader], [], [], 10)[0]:
            raise TimeoutError("Xvfb startup")
        os.environ["DISPLAY"] = f":{int(reader.readline())}"
    size = sp.check_output(["xdotool", "getdisplaygeometry"], text=True, timeout=4).strip()
    if size != "1280 800":
        raise ValueError(f"X11 geometry {size}, expected 1280 800")
    if name == "cinnamon":
        # The wallpaper daemon starts via D-Bus and releases Cinnamon's login cover.
        os.environ["XDG_CURRENT_DESKTOP"] = "X-Cinnamon"
        sp.run(["dbus-update-activation-environment", "DISPLAY", "XAUTHORITY",
                "XDG_CURRENT_DESKTOP", "XDG_SESSION_TYPE"], check=True, timeout=4)
    if X11[name]:
        wm = sp.Popen(X11[name])
        properties = ["_NET_SUPPORTING_WM_CHECK"]
        if name == "openbox":
            # Openbox advertises its check window before it can manage new clients.
            properties += ["_NET_WORKAREA", "_NET_CLIENT_LIST"]
        for _ in range(150):
            running(wm)
            prop = sp.check_output(["xprop", "-root", *properties], timeout=3)
            if b"window id #" in prop.partition(b"\n")[0] and (
                    name != "openbox" or
                    (b"_NET_WORKAREA(CARDINAL)" in prop and b"_NET_CLIENT_LIST(WINDOW)" in prop)):
                break
            time.sleep(0.05)
        else:
            raise TimeoutError(f"{name} did not publish {properties}: {prop!r}")
        yield wm
    yield server


def wayland(name):
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    if name in NESTED:
        outer, _ = wayland("kwin")
        os.environ["WLR_BACKENDS"] = "wayland"
    elif name == "weston-x11":
        outer = list(x11("xvfb"))
    else:
        outer = []
    before = set(runtime.glob("wayland-*"))
    wm = sp.Popen(WAYLAND[name])
    if name == "weston-x11":
        # Weston owns the private X connection. Lunar can only use the Wayland socket.
        os.environ.pop("DISPLAY")
        os.environ.pop("XAUTHORITY")
    for _ in range(250):
        running(wm)
        for path in set(runtime.glob("wayland-*")) - before:
            if path.is_socket():
                os.environ["WAYLAND_DISPLAY"] = path.name
                info = sp.run(["wayland-info"], stdout=sp.PIPE, timeout=6)
                if info.returncode == 0 and b"wl_output" in info.stdout:
                    return [*outer, wm], info.stdout
        time.sleep(0.05)
    raise TimeoutError("no responsive Wayland output")


def screen(name):
    if name in X11:
        os.environ.update(QT_QPA_PLATFORM="xcb", XDG_SESSION_TYPE="x11")
        procs, native = list(x11(name)), True
    else:
        os.environ["XDG_SESSION_TYPE"] = "wayland"
        procs, info = wayland(name)
        native = b"zwlr_screencopy_manager_v1" in info or (
            b"ext_image_copy_capture_manager_v1" in info and b"ext_output_image_capture_source_manager_v1" in info)
        os.environ["QT_QPA_PLATFORM"] = "wayland"
        if name == "kwin":
            os.environ["XDG_CURRENT_DESKTOP"] = "KDE"
            native = True
    return procs, native


def capture(bindir, path):
    sp.run([bindir / "solar-capture", "--no-copy", "--no-notify", "--backend", "native",
            "--output", path], check=True, timeout=12)
    with path.open("rb") as image:
        header = image.read(24)
    if header[:8] != b"\x89PNG\r\n\x1a\n" or min(struct.unpack(">II", header[16:])) < 100:
        raise ValueError("invalid desktop capture")


def ffmpeg(*args):
    return sp.check_output(["ffmpeg", "-nostdin", "-v", "error", "-filter_threads", "1",
                            *args, "-threads", "1", "pipe:1"], timeout=10)


def fixtures():
    image, movie = Path.home() / "two colors.png", Path.home() / "two colors.mkv"
    pattern = "color=c=0xe82b4f:s=512x288:r=8,drawbox=x=256:w=256:h=288:color=0x18d9af:t=fill"
    image.write_bytes(ffmpeg("-f", "lavfi", "-i", pattern, "-frames:v", "1",
                             "-c:v", "png", "-f", "image2pipe"))
    movie.write_bytes(ffmpeg("-f", "lavfi", "-i", pattern, "-t", "3",
                             "-c:v", "ffv1", "-f", "matroska"))
    return image, movie


def visible(path):
    pixels = ffmpeg("-i", path, "-vf", "scale=64:36", "-frames:v", "1",
                    "-pix_fmt", "rgb24", "-f", "rawvideo")
    red = teal = 0
    for r, g, b in struct.iter_unpack("BBB", pixels):
        red += r > 185 and g < 78 and 42 < b < 120
        teal += r < 60 and g > 172 and b > 135
    return min(red, teal) >= 32


def smoke(bindir, media):
    snapshot = media.with_name(media.name + ".frame.png")
    output = sp.check_output([bindir / "lunar-gui", "--snapshot", snapshot, "--smoke", media],
                             text=True, timeout=20)
    print(output, end="", flush=True)
    frame = re.search(r"ready_ms=(\d+) platform=(\S+)", output)
    if not frame or frame[2] != os.environ["QT_QPA_PLATFORM"] or not visible(snapshot):
        raise ValueError(f"fixture not rendered on requested platform: {media.name}")
    return int(frame[1])


def open_and_capture(bindir, image):
    with sp.Popen([bindir / "lunar", "open", image]) as viewer:
        try:
            for attempt in range(8):
                running(viewer)
                time.sleep(0.25)
                screenshot = Path.home() / f"display-{attempt}.png"
                capture(bindir, screenshot)
                if visible(screenshot):
                    running(viewer)
                    return
            raise RuntimeError("desktop capture missing fixture colors after lunar open")
        finally:
            viewer.terminate()
            try:
                viewer.wait(timeout=3)
            except sp.TimeoutExpired:
                viewer.kill()


def inside(args):
    if os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY"):
        raise RuntimeError("refusing to use an existing display")
    if os.environ.get("XDG_RUNTIME_DIR") != str(Path.home()) or Path.cwd() != Path.home():
        raise RuntimeError("expected a private session directory")
    name = args.inside
    if name in {"gnome", "cinnamon"}:
        # The shell requires a second bus. Never expose the host system bus.
        system = sp.Popen(["dbus-daemon", "--session", "--nofork", "--nopidfile",
                           "--print-address=1"], stdout=sp.PIPE, text=True)
        os.environ["DBUS_SYSTEM_BUS_ADDRESS"] = system.stdout.readline().strip()
        running(system)
    sessions, native = screen(name)
    result = {"desktop": name, "protocol": os.environ["XDG_SESSION_TYPE"],
              "direct_capture": native, "checks": ["display"]}
    if args.capture_only and native:
        capture(args.bin, Path.home() / "screen.png")
        result["checks"].append("capture")
    elif not (args.probe or args.capture_only):
        image, movie = fixtures()
        result["image_ready_ms"] = smoke(args.bin, image)
        result["checks"].append("image")
        result["video_ready_ms"] = smoke(args.bin, movie)
        result["checks"].append("video")
        if native and not args.gui_only:
            open_and_capture(args.bin, image)
            result["checks"].extend(["open", "capture"])
    for proc in sessions:
        running(proc)
    (Path.home() / "result.json").write_text(json.dumps(result))


def run(args, name, trial):
    start = time.monotonic()
    label = name if args.repeat == 1 else f"{name}-{trial}"
    log = args.report / f"{label}.log"
    result = {"desktop": name, "trial": trial, "status": "failed"}
    with tempfile.TemporaryDirectory(prefix="lunar-") as tmp, log.open("wb") as out:
        env = {key: os.environ[key] for key in ("PATH", "USER", "LD_LIBRARY_PATH", "XDG_DATA_DIRS")
               if key in os.environ}
        env.update(HOME=tmp, XDG_RUNTIME_DIR=tmp, LANG="C.UTF-8", NO_AT_BRIDGE="1",
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={tmp}/no-system-bus",
                   QT_FORCE_STDERR_LOGGING="1", LP_NUM_THREADS="2", WLR_BACKENDS="headless",
                   WLR_LIBINPUT_NO_DEVICES="1", WLR_RENDERER="pixman", HYPRLAND_NO_SD_NOTIFY="1")
        if not args.gpu:
            env["LIBGL_ALWAYS_SOFTWARE"] = "1"
        mesa = "/usr/share/glvnd/egl_vendor.d/50_mesa.json"
        if not args.gpu and Path(mesa).exists():
            env.update(__EGL_VENDOR_LIBRARY_FILENAMES=mesa, __GLX_VENDOR_LIBRARY_NAME="mesa")
        if name == "kwin":
            data = env.get("XDG_DATA_DIRS", "/usr/local/share:/usr/share")
            env["XDG_DATA_DIRS"] = f"{args.bin.parent}/share:{data}"
        cmd = ["dbus-run-session", "--", sys.executable, Path(__file__).resolve(),
               "--inside", name, "--bin", args.bin]
        if args.probe:
            cmd.append("--probe")
        if args.gui_only:
            cmd.append("--gui-only")
        if args.capture_only:
            cmd.append("--capture-only")
        proc = sp.Popen(cmd, env=env, cwd=tmp, stdout=out, stderr=sp.STDOUT, start_new_session=True)
        try:
            if proc.wait(timeout=95) == 0:
                result.update(json.loads((Path(tmp) / "result.json").read_text()), status="passed")
        except sp.TimeoutExpired:
            result["status"] = "timeout"
        finally:
            try:
                os.killpg(proc.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            proc.wait()
            for snapshot in Path(tmp).glob("*.png"):
                shutil.copyfile(snapshot, args.report / f"{label}-{snapshot.name}")
    result["seconds"] = round(time.monotonic() - start, 3)
    print(f"{label:16s} {result['status']:8s} {result.get('checks', log)}", flush=True)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("desktops", nargs="*", help="targets; default: all available")
    parser.add_argument("--bin", type=Path, default=Path("build/bin"))
    parser.add_argument("--report", type=Path, default=Path("build/desktop-results"))
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--repeat", type=int, default=1, help="fresh display and home per trial")
    parser.add_argument("--gpu", action="store_true", help="allow hardware rendering, needed by Hyprland")
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--probe", action="store_true", help="check displays only")
    modes.add_argument("--gui-only", action="store_true", help="test the viewer without CLI or capture")
    modes.add_argument("--capture-only", action="store_true", help="check direct screenshot support")
    parser.add_argument("--inside", help=argparse.SUPPRESS)
    args = parser.parse_args()
    args.bin = args.bin.resolve()
    if args.inside:
        return inside(args)
    if args.jobs < 1 or args.repeat < 1:
        parser.error("--jobs and --repeat must be positive")
    targets = X11 | WAYLAND
    unknown = set(args.desktops) - targets.keys()
    if unknown:
        parser.error(f"unknown targets: {sorted(unknown)}, supported: {list(targets)}")
    selected = []
    skipped = {}
    for name in dict.fromkeys(args.desktops or targets):
        deps = ["dbus-run-session"] + targets[name][:1]
        deps += ["Xvfb", "xdotool", "xprop"] if name in X11 else ["wayland-info"]
        if name == "weston-x11":
            deps += ["Xvfb", "xdotool"]
        if name in {"gnome", "cinnamon"}:
            deps.append("dbus-daemon")
        if name == "cinnamon":
            deps.append("dbus-update-activation-environment")
        if name in NESTED:
            deps.append("kwin_wayland")
        missing = [dep for dep in deps if not shutil.which(dep)]
        if name == "river-classic" and not missing:
            version = sp.check_output([targets[name][0], "-version"], stderr=sp.STDOUT, timeout=3)
            if not version.startswith(b"0.3."):
                missing.append("river-classic 0.3 (standalone window manager)")
        if missing:
            if args.desktops:
                parser.error(f"{name} requires {missing}")
            skipped[name] = missing
            print(f"{name:16s} skipped  missing {missing}")
        else:
            selected.append(name)
    if not selected:
        parser.error("no displays available")
    if not args.probe:
        required = set()
        if not args.capture_only:
            required.add("lunar-gui")
            if not shutil.which("ffmpeg"):
                parser.error("GUI snapshots require ffmpeg")
        if not args.gui_only:
            required.add("solar-capture")
            if not args.capture_only:
                required.add("lunar")
        for program in sorted(required):
            if not os.access(args.bin / program, os.X_OK):
                parser.error(f"missing executable: {args.bin / program}")
    args.report.mkdir(parents=True, exist_ok=True)
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        cases = ((name, n) for n in range(1, args.repeat + 1) for name in selected)
        results = list(pool.map(lambda case: run(args, *case), cases))
    report = {"probe": args.probe, "gui_only": args.gui_only, "capture_only": args.capture_only,
              "gpu_allowed": args.gpu, "missing_dependencies": skipped, "results": results}
    (args.report / "results.json").write_text(json.dumps(report, indent=2) + "\n")
    return int(any(row["status"] != "passed" for row in results))


if __name__ == "__main__":
    sys.exit(main())
