#!/usr/bin/env python3
"""Check exported frame identity, presentation time, cancellation and optional PCM."""
import argparse
import array
from fractions import Fraction
from hashlib import sha256
import json
import os
from pathlib import Path
import signal
import subprocess as sp
import tempfile
import time


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--bin", type=Path, default=Path("build/bin"))
parser.add_argument("--report", type=Path)
parser.add_argument("--audio-source", type=Path, help="existing local recording, at least 1.725s")
args = parser.parse_args()
lunar = (args.bin / "lunar").resolve(strict=True)
if args.audio_source:
    args.audio_source = args.audio_source.resolve(strict=True)
if args.report:
    args.report = args.report.resolve()
results = {}


def run(*argv, data=b"", reject=False):
    p = sp.run(argv, input=data, capture_output=True, timeout=90)
    if p.returncode < 0 or (p.returncode != 0) != reject:
        raise RuntimeError(f"{argv}: exit {p.returncode}: {p.stderr.decode(errors='replace')[:500]}")
    return p.stdout


def ff(*opts, data=b""):
    return run("ffmpeg", "-v", "error", "-filter_threads", "1", *opts, data=data)


def test(label, fn, *params, **kwargs):
    try:
        result = fn(*params, **kwargs)
        scratch = list(Path(".").glob(".lunar-*"))
        if scratch:
            raise AssertionError(f"leaked temporary paths: {scratch}")
        results[label] = result or {}
        print("PASS", label, results[label], flush=True)
    except (AssertionError, RuntimeError, OSError, sp.TimeoutExpired) as e:
        results[label] = {"error": str(e)}
        print("FAIL", label, str(e), flush=True)


def check_order(kind, want, got):
    if got != want:
        at = next((i for i, (a, b) in enumerate(zip(want, got)) if a != b), min(len(want), len(got)))
        raise AssertionError(f"{kind}: expected {len(want)}, got {len(got)}. At {at}: "
                             f"expected {want[at:at+4]}, got {got[at:at+4]}")


def ids(path):
    raw = ff("-i", path, "-map", "0:v:0", "-vf", "scale=16:2:flags=neighbor", "-pix_fmt", "gray",
             "-fps_mode", "passthrough", "-f", "rawvideo", "-")
    return [sum((raw[i+j] < 120) << j for j in range(16)) - 32768 for i in range(0, len(raw), 32)]


def timeline(path):
    probe = json.loads(run("ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
                           "packet=pts_time:format=duration", "-of", "json", path))
    if "duration" not in probe["format"]:
        raise AssertionError(f"{path}: no duration reported")
    return [float(p["pts_time"]) for p in probe["packets"]], float(probe["format"]["duration"])


def bars(path, count, rate, size="960:540"):
    # Encode each frame index in sixteen high-contrast bars, with a sentinel in bit 15.
    pixels = b"".join(b"".join(b"\xea\x18\x42" if i & (1 << j) else b"\x16\xcf\xa8"
                               for j in range(16)) * 2 for i in range(32768, 32768 + count))
    ff("-f", "rawvideo", "-pix_fmt", "rgb24", "-video_size", "16x2", "-framerate", str(rate),
       "-i", "-", "-vf", f"scale={size}:flags=neighbor,format=yuv420p", "-an", "-c:v", "ffv1",
       "-threads", "3", path, data=pixels)
    check_order("fixture IDs", list(range(count)), ids(path))
    pts, _ = timeline(path)
    if len(pts) != count:
        raise RuntimeError("fixture packet count mismatch")
    return path, pts, float(Fraction(rate))


def video(source, start=0, end=None, reverse=False, speed=1, by_length=False, double_fps=False):
    path, timestamps, rate = source
    opts = ["--start", str(start), "--speed", str(speed), "--video-codec", "ffv1"]
    if end is not None:
        opts += ["--length", f"{end-start:.6f}"] if by_length else ["--end", str(end)]
    want = [i for i, t in enumerate(timestamps) if t >= start and (end is None or t < end)]
    if reverse:
        opts.append("--reverse")
        want.reverse()
    rate *= speed
    if double_fps:
        rate *= 2
        opts += ["--fps", str(rate)]
        want = [i for i in want for _ in range(2)]
    out = Path(f"output {len(results)}.mkv")
    run(lunar, "export", path, out, *opts)
    check_order("frame IDs", want, ids(out))
    pts, duration = timeline(out)
    if len(pts) != len(want) or any(b <= a for a, b in zip(pts, pts[1:])):
        raise AssertionError("missing packets or non-increasing presentation times")
    # The fixture container quantizes timestamps to 1 ms.
    worst = max(abs(t - i/rate) for i, t in enumerate(pts))
    if worst > 0.001001 or abs(duration - len(want)/rate) > 0.001001:
        raise AssertionError(f"max timestamp error {worst:.6f}s, duration {duration}s vs {len(want)/rate:.6f}s")
    return {"frames": len(pts), "duration_s": duration, "max_pts_error_ms": round(worst*1000, 3)}


def hdr_roundtrip():
    source = "hlg.mkv"
    ff("-f", "lavfi", "-i", "testsrc2=s=160x90:r=25", "-frames:v", "70",
       "-vf", "scale=1920:1080:flags=neighbor,format=yuv420p10le,"
              "setparams=range=tv:colorspace=bt2020nc:color_trc=arib-std-b67:color_primaries=bt2020",
       "-c:v", "ffv1", "-threads", "3", source)
    expected = {"pix_fmt": "yuv420p10le", "color_range": "tv", "color_space": "bt2020nc",
                "color_transfer": "arib-std-b67", "color_primaries": "bt2020"}
    sequences = []
    for name, extra in [("forward", []), ("reverse", ["--reverse"])]:
        path = f"hlg-{name}.mkv"
        run(lunar, "export", source, path, "--resize", "256x144", "--video-codec", "ffv1", *extra)
        track = json.loads(run("ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
                               "stream="+",".join(expected), "-of", "json", path))["streams"][0]
        if any(track.get(k) != v for k, v in expected.items()):
            raise AssertionError(f"{name} HLG metadata {track}")
        hashes = ff("-i", path, "-fps_mode", "passthrough", "-f", "framehash", "-").splitlines()
        sequence = [line.split(b",")[-1] for line in hashes if not line.startswith(b"#")]
        if len(sequence) != 70 or len(set(sequence)) < 10:
            raise AssertionError("incorrect HLG frame count or insufficient variation")
        sequences.append(sequence)
    if sequences[0] != sequences[1][::-1]:
        raise AssertionError("HLG frame samples changed after chunked reverse and resize")
    return {"matched_hdr_frames": 70, "tags": expected}


def invalid(path, *opts):
    out = Path(f"rejected {len(results)}.mkv")
    run(lunar, "export", path, out, *opts, reject=True)
    if out.exists():
        raise AssertionError("failed export published a file")


def disk_reversal(argv, parts, on_parts=None):
    with sp.Popen(argv, stdin=sp.DEVNULL, stdout=sp.PIPE, stderr=sp.PIPE) as p:
        try:
            deadline = time.monotonic() + 30
            while len(list(Path(".").glob(".lunar-reverse-*/part*.nut"))) < parts:
                if p.poll() is not None or time.monotonic() > deadline:
                    raise AssertionError(f"reverse did not create {parts} temporary pieces")
                time.sleep(0.005)
            if on_parts:
                on_parts(p)
            _, err = p.communicate(timeout=90)
            return p.returncode, err
        finally:
            if p.poll() is None:
                p.kill()


def during_reverse(path, cancel):
    out = Path("cancel.mkv" if cancel else "destination.mkv")
    before = sha256(Path(path).read_bytes()).digest()
    argv = [lunar, "export", path, out, "--reverse", "--video-codec", "ffv1"]

    def interrupt(p):
        if cancel:
            p.send_signal(signal.SIGINT)
        else:
            with out.open("xb") as f:
                f.write(b"other writer")

    status, err = disk_reversal(argv, 1, interrupt)
    if status <= 0 or (cancel and b"cancel" not in err.lower()):
        raise AssertionError(f"expected clean failure, exit {status}: {err[:200]}")
    if cancel and out.exists():
        raise AssertionError("cancelled export published a file")
    if not cancel and out.read_bytes() != b"other writer":
        raise AssertionError("export overwrote a competing writer")
    if before != sha256(Path(path).read_bytes()).digest():
        raise AssertionError("source file changed")


def pcm(path):
    return array.array("h", ff("-i", path, "-map", "0:a:0", "-f", "s16le", "-"))


def audio(path, samples, start, end, check_split=False):
    out = Path(f"output {len(results)}{path.suffix}")
    opts = ["--reverse", "--audio-codec", "pcm_s16le"]
    if start:
        opts += ["--start", str(start), "--end", str(end)]
    if path.suffix == ".mkv":
        opts += ["--video-codec", "ffv1"]
    argv = [lunar, "export", path, out, *opts]
    if check_split:
        status, err = disk_reversal(argv, 2)
        if status:
            raise AssertionError(f"split reversal failed, exit {status}: {err[:200]}")
    else:
        run(*argv)
    want = samples[round(start*48000):round(end*48000)][::-1]
    check_order("PCM samples", want, pcm(out))
    result = {"samples": len(want)}
    if path.suffix == ".mkv":
        frames = [i for i in range(69) if start <= i/40 < end][::-1]
        check_order("A/V frame IDs", frames, ids(out))
        result["frames"] = len(frames)
    return result


def suite():
    short = bars("short.mkv", 100, 25, "64:32")
    test("exclusive-end", video, short, 1.199, 2.4)
    test("exclusive-end-reversed", video, short, 1.199, 2.4, reverse=True)
    test("fractional-length", video, short, 0.111, 2.036, by_length=True)
    test("beyond-end", video, short, 3.12, 5, reverse=True)
    test("single-frame", video, short, 0.001, 0.041)
    for speed in (0.25, 0.5, 1.5, 2, 4):
        test(f"speed-{speed}", video, short, speed=speed)
    test("resample-after-speed", video, short, reverse=True, speed=2, double_fps=True)
    test("no-frame", invalid, short[0], "--start", "0.001", "--end", "0.039")
    test("past-end", invalid, short[0], "--start", "4")
    test("zero-length", invalid, short[0], "--length", "0")
    test("conflicting-range", invalid, short[0], "--length", "1", "--end", "2")
    test("copy-with-speed", invalid, short[0], "--copy", "--speed", "2")
    long = bars("long.mkv", 3601, 1, "320:180")
    test("hlg-chunked-reversal", hdr_roundtrip)
    test("cancel", during_reverse, long[0], True)
    test("competing-writer", during_reverse, long[0], False)
    test("two-parts-3601s", video, long, reverse=True)
    test("two-parts-4x-trim", video, long, 1.12, 3599.68, reverse=True, speed=4)
    three = bars("three.mkv", 529, 25)
    test("three-parts", video, three, reverse=True)
    test("three-parts-trim", video, three, 0.123, 21.16, reverse=True)
    test("three-parts-speed", video, three, 0, 20.8, reverse=True, speed=2)
    fractional = bars("fractional.mkv", 275, "30000/1001")
    test("fractional-rate", video, fractional, reverse=True)
    test("fractional-rate-trim", video, fractional, 0.09, 8.94, reverse=True)
    if args.audio_source:
        wav, av = Path("sample.wav"), Path("muxed.mkv")
        ff("-i", args.audio_source, "-map", "0:a:0", "-af", "aresample=48000,atrim=end_sample=82800",
           "-ac", "1", "-c:a", "pcm_s16le", wav)
        samples = pcm(wav)
        if len(samples) != 82800 or len(set(samples)) < 2:
            raise RuntimeError("audio fixture requires 1.725s of nonconstant audio")
        # At 40 fps the 512 MiB budget splits [0.4, 1.7) at exactly 1.050 s.
        bars("picture.mkv", 69, 40, "2240:1260")
        ff("-i", "picture.mkv", "-i", wav, "-c", "copy", av)
        for path in (wav, av):
            test(f"{path.stem}-full", audio, path, samples, 0, 1.725)
            test(f"{path.stem}-trim", audio, path, samples, 0.033, 1.7)
            test(f"{path.stem}-mid", audio, path, samples, 0.126, 1.137)
            test(f"{path.stem}-late", audio, path, samples, 1.033, 1.7)
            test(f"{path.stem}-split", audio, path, samples, 0.4, 1.7, check_split=path == av)


with tempfile.TemporaryDirectory(prefix="lunar export ") as td:
    os.chdir(td)
    os.environ.pop("LUNAR_SESSION", None)
    os.environ.update(HOME=td, XDG_CONFIG_HOME=td, XDG_CACHE_HOME=td, XDG_RUNTIME_DIR=td,
                      LUNAR_SOLAR_CONFIG=str(Path(td)/"config.toml"))
    suite()
    summary = {"ffmpeg": run("ffmpeg", "-version").decode().splitlines()[0],
               "lunar_sha256": sha256(lunar.read_bytes()).hexdigest(), "results": results}
    if args.report:
        args.report.write_text(json.dumps(summary, indent=2) + "\n")

failures = sum("error" in v for v in results.values())
print(f"{len(results)-failures}/{len(results)} export checks passed")
raise SystemExit(bool(failures))
