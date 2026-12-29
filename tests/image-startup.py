#!/usr/bin/env python3
"""Check loaded image codecs, then compare GUI startup with empty and reused Qt caches."""
import argparse
import json
import os
from pathlib import Path
import re
import statistics
import subprocess as sp
import tempfile
import time


def sample(gui, source, cold):
    with tempfile.TemporaryDirectory() as cache:
        env = dict(os.environ)
        if cold:
            env["XDG_CACHE_HOME"] = cache
        start = time.perf_counter()
        result = sp.run([gui, "--smoke", source], capture_output=True, timeout=12, text=True, env=env)
        elapsed = (time.perf_counter() - start) * 1000
        if result.returncode or "qrc:/" in result.stderr:
            raise RuntimeError(result.stderr)
        stats = {k: int(v) for k, v in re.findall(r"(\w+_ms)=(\d+)", result.stdout)}
        if "ready_ms" not in stats:
            raise RuntimeError(result.stdout)
        return dict(stats, elapsed_ms=round(elapsed, 2))


def loaded(gui, *sources):
    # Observe through startup and the post-render hold even on a cold, busy desktop.
    with sp.Popen([gui, "--probe-ms", "900", *sources], stdout=sp.PIPE, stderr=sp.PIPE,
                  text=True) as proc:
        try:
            paths = set()
            deadline = time.monotonic() + 10
            while proc.poll() is None and time.monotonic() < deadline:
                try:
                    mappings = Path(f"/proc/{proc.pid}/maps").read_text()
                except ProcessLookupError:
                    break
                paths.update(line.split(maxsplit=5)[-1] for line in mappings.splitlines() if "/" in line)
                time.sleep(0.08)
            stdout, stderr = proc.communicate(timeout=2)
            if proc.returncode or "ready_ms=" not in stdout or "qrc:/" in stderr:
                raise RuntimeError(stderr or stdout)
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
    if not any("libQt6Quick.so" in name for name in paths):
        raise RuntimeError("Did not observe Qt Quick in the test process")
    return sorted({Path(p).name for p in paths if "/imageformats/" in p
                   or Path(p).name.startswith(("liblunar-video", "libmpv.", "libtesseract."))})


def run(args):
    versions = {"current": args.bin.resolve() / "lunar-gui"}
    if args.baseline:
        versions["baseline"] = args.baseline.resolve() / "lunar-gui"
    output = args.report.resolve() if args.report else None
    with tempfile.TemporaryDirectory(prefix="lunar-startup-") as td:
        os.chdir(td)
        os.environ.update(HOME=td, XDG_CONFIG_HOME=td, XDG_RUNTIME_DIR=td, XDG_CACHE_HOME=td,
                          QT_QPA_PLATFORM="offscreen", QT_IM_MODULE="compose", QT_FORCE_STDERR_LOGGING="1",
                          QT_QPA_PLATFORMTHEME="basic", DBUS_SESSION_BUS_ADDRESS="unix:path=/dev/null")
        os.environ.pop("LUNAR_SESSION", None)
        fixtures = {"small.jpg": "480x270", "full.png": "1920x1080", "large.jpg": "3840x2160"}
        for name, size in fixtures.items():
            sp.run(["ffmpeg", "-v", "error", "-nostdin", "-filter_threads", "1", "-f", "lavfi",
                    "-i", "testsrc2=size=" + size, "-frames:v", "1", "-threads", "1", name],
                   check=True, timeout=15)
        # A PNG filename may still carry a JPEG (including stdin buffered by the viewer).
        disguised = Path("other/misnamed.png")
        disguised.parent.mkdir()
        disguised.write_bytes(Path("small.jpg").read_bytes())
        result = sp.run([versions["current"], "--smoke", disguised], capture_output=True, timeout=12,
                        text=True, env=dict(os.environ, PATH="/nonexistent"))
        if result.returncode or "ready_ms=" not in result.stdout or "qrc:/" in result.stderr:
            raise RuntimeError("Content detection failed for JPEG with PNG suffix: " + result.stderr)
        # Only the empty viewer needs the SVG artwork. Probe it separately from opening a PNG.
        if "libqsvg.so" not in loaded(versions["current"]):
            raise RuntimeError("The empty viewer did not load the SVG image plugin")
        plugins = {label: loaded(binary, "full.png") for label, binary in versions.items()}
        for label, value in plugins.items():
            print(f"{label}: {len(value)} tracked modules: {', '.join(value)}", flush=True)
        extra = [name for name in plugins["current"] if name.startswith(
            ("liblunar-video", "libmpv.", "libtesseract.", "kimg_", "libqpdf", "libqwebp", "libqtiff"))]
        rows = {}
        for cold in (False, True):
            for fixture in fixtures:
                group = {key: [] for key in versions}
                for i in range(args.n + 2):
                    for key in list(versions)[::(-1 if i % 2 else 1)]:
                        record = sample(versions[key], fixture, cold)
                        if i >= 2:
                            group[key].append(record)
                label = ("empty" if cold else "reused") + "-" + fixture
                rows[label] = group
                for key, data in group.items():
                    print(label, key, "ready_ms median", statistics.median(r["ready_ms"] for r in data),
                          "whole process", round(statistics.median(r["elapsed_ms"] for r in data), 2),
                          flush=True)
        if output:
            output.write_text(json.dumps(dict(plugins=plugins, samples=rows), indent=2) + "\n")
        if extra:
            raise RuntimeError(f"PNG viewer loaded unrelated modules: {extra}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", type=Path, default=Path("build/bin"))
    parser.add_argument("--baseline", type=Path)
    parser.add_argument("--n", type=int, default=20)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    if args.n < 1:
        parser.error("n must be positive")
    run(args)
