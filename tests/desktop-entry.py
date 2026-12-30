#!/usr/bin/env python3
"""Use GIO to launch an installed Lunar on a throwaway X server."""
import argparse
import hashlib
import os
from pathlib import Path
import select
import shutil
import subprocess as sp
import tempfile
import time

from desktops.run import capture, fixtures, screen, visible


def gio(*args):
    sp.run(["gio", *args], check=True, timeout=6)


def command(*args):
    return sp.check_output(args, text=True, timeout=5).strip()


def x(*args):
    return command("xdotool", *args)


def window():
    match = sp.run(["xdotool", "search", "--onlyvisible", "--class", "^Lunar$"],
                   capture_output=True, text=True, timeout=3)
    return match.stdout.splitlines()


def await_title(name):
    deadline = time.monotonic() + 8
    last = None
    while time.monotonic() < deadline:
        candidates = window()
        if len(candidates) == 1:
            wid = candidates[0]
            last = x("getwindowname", wid)
            if last == (name + "  ·  Lunar" if name else "Lunar"):
                if x("getactivewindow") == wid:
                    return wid
        time.sleep(0.06)
    raise RuntimeError(f"Expected one active Lunar window for {name!r}: {candidates} {last!r}")


def close():
    # GIO detaches the child. The window disappears before Qt finishes using the X server.
    pid = int(x("getactivewindow", "getwindowpid"))
    fd = os.pidfd_open(pid)
    try:
        x("key", "ctrl+q")
        if not select.select([fd], [], [], 6)[0] or window():
            raise TimeoutError("Lunar did not exit cleanly")
    finally:
        os.close(fd)


def run(prefix, workspace, out):
    binary = prefix / "bin"
    entries = prefix / "share/applications"
    desktop = entries / "org.lunarsolar.Lunar.desktop"
    applications = workspace / "data/applications"
    applications.mkdir(parents=True)
    for entry in entries.glob("*.desktop"):
        shutil.copyfile(entry, applications / entry.name)
    icon = prefix / "share/icons/hicolor/scalable/apps/org.lunarsolar.Lunar.svg"
    if not icon.is_file() or not desktop.is_file():
        raise RuntimeError("Missing launcher or icon")
    if shutil.which("update-desktop-database"):
        command("update-desktop-database", applications)
    config = workspace / "config"
    config.mkdir()
    (config / "mimeapps.list").write_text(
        "[Default Applications]\nimage/png=org.lunarsolar.Lunar.desktop;\nvideo/x-matroska=org.lunarsolar.Lunar.desktop;\n")
    os.environ.update(PATH=str(binary) + ":" + os.environ["PATH"], HOME=str(workspace),
                      XDG_DATA_HOME=str(workspace / "data"), XDG_CONFIG_HOME=str(config),
                      XDG_RUNTIME_DIR=str(workspace), XDG_CACHE_HOME=str(workspace / "cache"),
                      XDG_DATA_DIRS=str(prefix / "share") + ":/usr/local/share:/usr/share",
                      LUNAR_SOLAR_CONFIG=str(config / "lunar.toml"), LIBGL_ALWAYS_SOFTWARE="1", LP_NUM_THREADS="2",
                      GIO_USE_VFS="local", QT_IM_MODULE="compose", QT_FORCE_STDERR_LOGGING="1", NO_AT_BRIDGE="1")
    mesa = Path("/usr/share/glvnd/egl_vendor.d/50_mesa.json")
    if mesa.exists():
        os.environ.update(__EGL_VENDOR_LIBRARY_FILENAMES=str(mesa), __GLX_VENDOR_LIBRARY_NAME="mesa")
    if not Path("/usr/share/mime/mime.cache").exists():
        # Some minimal package roots have the source definitions without the post-install cache.
        mime = workspace / "data/mime"
        shutil.copytree("/usr/share/mime/packages", mime / "packages")
        command("update-mime-database", mime)
    image, movie = fixtures()
    album = workspace / "Album #1 (Đà Nẵng)"
    album.mkdir()
    first = image.rename(album / "--mute 20% + a 'quote' $1.png")
    second = album / "ảnh & hình [12].png"
    second.write_bytes(first.read_bytes())
    digests = {p: hashlib.sha256(p.read_bytes()).hexdigest() for p in (first, second, movie)}
    procs, _ = screen("openbox")
    try:
        def read_pixels(name, label):
            wid = await_title(name)
            pid = x("getwindowpid", wid)
            if not (Path("/proc") / pid / "exe").samefile(binary / "lunar-gui"):
                raise RuntimeError("Unexpected viewer executable")
            info = command("xprop", "-id", wid, "WM_CLASS", "_NET_WM_ICON")
            if '", "Lunar"' not in info or "_NET_WM_ICON(CARDINAL)" not in info:
                raise RuntimeError(f"Missing window class or icon: {info[:125]}")
            path = out / (label + ".png")
            opened = time.monotonic()
            if not name:
                time.sleep(0.6)
            while True:
                path.unlink(missing_ok=True)
                shown = time.monotonic() - opened
                capture(binary, path)
                if not name or visible(path):
                    break
                if shown > 3:
                    raise RuntimeError("Missing fixture colors in " + label)
                time.sleep(0.05)
            print(f"{label} {x('getwindowname', wid)}, {shown:.2f} s after its window", flush=True)

        gio("launch", desktop)
        read_pixels("", "launcher")
        close()
        gio("launch", desktop, first, second)
        read_pixels(first.name, "multiple")
        x("key", "Next")
        read_pixels(second.name, "next")
        close()
        for media, kind in ((second, "image"), (movie, "movie")):
            gio("open", media)
            read_pixels(media.name, "default-" + kind)
            close()
        for path, digest in digests.items():
            if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
                raise RuntimeError(f"File changed: {path}")
        print("Desktop entry, two-file selection, image and movie MIME handlers passed")
    finally:
        for proc in procs:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except sp.TimeoutExpired:
                proc.kill()
                proc.wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--prefix", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    if os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY"):
        parser.error("Needs a disposable home and display, refusing existing session")
    args.out.mkdir(parents=True, exist_ok=False)
    with tempfile.TemporaryDirectory() as td:
        run(args.prefix.resolve(), Path(td), args.out.resolve())
