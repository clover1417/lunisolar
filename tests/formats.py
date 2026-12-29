#!/usr/bin/env python3
"""Check still-image and movie pixels and muted audio initialization across installed codecs."""
import argparse
from collections import Counter
import json
import os
import shutil
from pathlib import Path
import subprocess as sp
import tempfile
from desktops.run import ffmpeg, visible


def encode(file, input_options, opts):
    cmd = ["ffmpeg", "-nostdin", "-v", "error", "-filter_threads", "1",
           *input_options, *opts, "-threads", "2", file]
    p = sp.run(cmd, capture_output=True, timeout=35)
    if p.returncode:
        return "unavailable", p.stderr.decode(errors="replace")[:350]
    return "", ""


def visible_linear_exr(frame):
    # EXR stores linear RGB. Compare the two interior pixels after sRGB encoding.
    rgb = ffmpeg("-i", frame, "-vf", "crop=300:2:182:300,scale=2:1:flags=neighbor",
             "-frames:v", "1", "-pix_fmt", "rgb24", "-f", "rawvideo")
    expected = [round(255 * (1.055 * (c/255)**(1/2.4) - 0.055))
                for c in (232, 43, 79, 24, 217, 175)]
    return len(rgb) == 6 and all(abs(x-y) < 12 for x,y in zip(rgb, expected))


def render(file, audio):
    frame = file.with_suffix(".capture.png")
    p = sp.run([args.bin/"lunar-gui", "--probe-ms", "380", "--snapshot", frame, file],
               text=True, capture_output=True, timeout=25)
    if p.returncode or "qrc:/" in p.stderr:
        return "failed", f"{p.returncode}: {p.stderr[:350]}"
    rows = p.stdout.strip().splitlines()
    if audio:
        if len(rows) < 2 or json.loads(rows[1])["seconds"] <= 0:
            return "failed", "no playback progress"
    elif not (visible_linear_exr(frame) if file.suffix == ".exr" else visible(frame)):
        return "failed", "missing fixture colors"
    return "passed", rows[0]


def check():
    pattern = "color=c=0xe82b4f:s=480x270:r=15,drawbox=x=240:w=240:h=270:color=0x18d9af:t=fill"
    generated = ["-f", "lavfi", "-i", pattern]
    groups = {
        "image": dict(png="png", jpg="mjpeg", webp="libwebp", bmp="bmp", gif="gif",
                      tiff="tiff", avif="libaom-av1", jxl="libjxl", jp2="jpeg2000",
                      qoi="qoi", pcx="pcx", ppm="ppm", tga="targa", exr="exr"),
        "video": dict(mp4="libx264", webm="libvpx-vp9", mov="mjpeg", mkv="ffv1",
                      avi="mpeg4", ts="mpeg2video", ogv="libtheora", m4v="libx264"),
    }
    if args.audio_source or (args.read_fixtures and (args.read_fixtures / "sample.flac").is_file()):
        groups["audio"] = dict(flac="flac", mp3="libmp3lame", wav="pcm_s16le",
                               m4a="aac", opus="libopus", ogg="libvorbis", aiff="pcm_s16be")
    for group, codecs in groups.items():
        for ext, codec in codecs.items():
            file = Path.cwd()/("sample."+ext)
            before = generated
            if group == "audio":
                before = ["-i", args.audio_source]
                options = ["-t", "1.5", "-map", "0:a:0", "-c:a", codec, "-map_metadata", "-1"]
            elif group == "video":
                options = ["-t", "1.5", "-an", "-c:v", codec]
            else:
                options = ["-frames:v", "1", "-c:v", codec]
            if args.read_fixtures:
                shutil.copyfile(args.read_fixtures / file.name, file)
                state, detail = "", ""
            else:
                state, detail = encode(file, before, options)
            if not state:
                if args.write_fixtures:
                    shutil.copyfile(file, args.write_fixtures / file.name)
                state, detail = render(file, group == "audio")
            print(group, ext, state, detail, flush=True)
            yield dict(kind=group, extension=ext, codec=codec, status=state, detail=detail)


parser = argparse.ArgumentParser()
parser.add_argument("--bin", type=Path, default=Path("build/bin"))
parser.add_argument("--audio-source", type=Path, help="Use the first existing audio track of this local sample")
parser.add_argument("--report", type=Path)
mode = parser.add_mutually_exclusive_group()
mode.add_argument("--write-fixtures", type=Path, help="Keep the locally encoded inputs in a new directory")
mode.add_argument("--read-fixtures", type=Path, help="Decode a complete set of existing test inputs")
args = parser.parse_args()
if args.read_fixtures:
    if args.audio_source:
        parser.error("--read-fixtures already supplies the test inputs")
    args.read_fixtures = args.read_fixtures.resolve(strict=True)
if args.write_fixtures:
    args.write_fixtures = args.write_fixtures.resolve()
    args.write_fixtures.mkdir(mode=0o700)
args.bin = args.bin.resolve()
if args.audio_source:
    args.audio_source = args.audio_source.resolve(strict=True)
if args.report:
    args.report = args.report.resolve()
with tempfile.TemporaryDirectory(prefix="lunar-formats-") as td:
    os.chdir(td)
    os.environ.update(HOME=td, XDG_CONFIG_HOME=td, XDG_RUNTIME_DIR=td, XDG_CACHE_HOME=td,
                      QT_QPA_PLATFORM="offscreen", QT_IM_MODULE="compose", QT_FORCE_STDERR_LOGGING="1",
                      QT_QPA_PLATFORMTHEME="basic", DBUS_SESSION_BUS_ADDRESS="unix:path=/dev/null",
                      LUNAR_SESSION=json.dumps({"options":{"hwdec":"no"}}))
    samples = list(check())
    if args.report:
        args.report.write_text(json.dumps(samples, indent=2)+"\n")
    counts = Counter(s["status"] for s in samples)
    print(counts)
    raise SystemExit(int(counts["failed"] > 0))
