#!/usr/bin/env python3
"""Process startup and decode timing. Never touch a real screen or clipboard."""
from pathlib import Path
from statistics import median
import argparse
import json
import math
import os
import re
import subprocess as sp
import tempfile
from time import perf_counter

parser = argparse.ArgumentParser()
parser.add_argument("--bin", type=Path, default=Path("build/bin"))
parser.add_argument("--n", type=int, default=20)
parser.add_argument("--report", type=Path)
args = parser.parse_args()
if args.n < 1:
    parser.error("--n must be positive")
args.bin = args.bin.resolve()
if args.report:
    args.report = args.report.resolve()


def timed(argv):
    t0 = perf_counter()
    p = sp.run(argv, capture_output=True, timeout=20, text=True, check=True)
    elapsed = (perf_counter() - t0)*1000
    if "qrc:/" in p.stderr:
        raise RuntimeError(p.stderr[:500])
    fields = {name: int(value) for name, value in re.findall(r"(\w+_ms)=(\d+)", p.stdout)}
    return dict(fields, process_ms=round(elapsed, 2))


def summarize(values):
    return {"median": round(median(values), 2), "p95": sorted(values)[math.ceil(len(values)*0.95)-1]}


with tempfile.TemporaryDirectory(prefix="lunar-perf-") as td:
    os.chdir(td)
    os.environ.update(HOME=td, XDG_CONFIG_HOME=td, XDG_RUNTIME_DIR=td, XDG_CACHE_HOME=td,
                      QT_QPA_PLATFORM="offscreen", QT_IM_MODULE="compose", QT_FORCE_STDERR_LOGGING="1",
                      QT_QPA_PLATFORMTHEME="basic", DBUS_SESSION_BUS_ADDRESS="unix:path=/dev/null",
                      LUNAR_SOLAR_CONFIG=str(Path(td)/"test.toml"), LUNAR_SESSION='{"options":{"hwdec":"no"}}')
    for name, size in [("thumb.jpg", "480x270"), ("full.png", "1920x1080"), ("large.jpg", "3840x2160")]:
        sp.run(["ffmpeg", "-v", "error", "-nostdin", "-filter_threads", "1", "-f", "lavfi", "-i",
                "testsrc2=size="+size, "-frames:v", "1", "-threads", "1", name], check=True, timeout=15)
    cases = {"cli": [args.bin/"lunar", "modules", "list", "--json"]}
    for image in ("thumb.jpg", "full.png", "large.jpg"):
        cases[image] = [args.bin/"lunar-gui", "--smoke", image]
    cases["save_png"] = [args.bin/"lunar", "capture", "--no-copy", "--no-notify", "--input", "full.png",
                         "--output", "saved.png"]
    report = {}
    for i in range(args.n+1):
        for label, args_list in cases.items():
            sample = timed(args_list)
            if label == "save_png":
                Path("saved.png").unlink()
            report.setdefault(label, []).append(sample)
    summary = {}
    for label, rows in report.items():
        summary[label] = {k:summarize([r[k] for r in rows[1:]]) for k in rows[0]}
    print(json.dumps(summary, indent=2))
    if args.report:
        args.report.write_text(json.dumps(dict(samples=report, summary=summary), indent=2)+"\n")
