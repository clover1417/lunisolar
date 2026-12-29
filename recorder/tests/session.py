"""Live worker tests for a private desktop with a virtual sink and a generated signal."""
import json
import os
from pathlib import Path
import socket
import subprocess as sp
import tempfile
import time


def run(*cmd):
    return sp.check_output(cmd, text=True, timeout=15)


def ask(cmd):
    with socket.socket(socket.AF_UNIX) as client:
        client.settimeout(10)
        client.connect(str(Path(os.environ["XDG_RUNTIME_DIR"]) / "solar-record.sock"))
        client.sendall((cmd + "\n").encode())
        result = client.makefile().readline().strip()
        return json.loads(result) if result.startswith("{") else result


def wait_for(proc, state):
    start = time.monotonic()
    while time.monotonic() - start < 15:
        if proc.poll() is not None:
            raise RuntimeError(f"recorder exited {proc.returncode}")
        try:
            status = ask("status")
            if status["state"] == state:
                return status
        except (FileNotFoundError, ConnectionRefusedError):
            pass
        time.sleep(.04)
    raise TimeoutError(state)


def record(path, *args, env=None, discard=False):
    view = Path(os.environ["XDG_RUNTIME_DIR"]) / "solar-view.ppm"
    standby = "--mic-standby" in args

    def listening():
        return "Solar microphone" in run("pactl", "list", "source-outputs")

    proc = sp.Popen(["solar-record", "--arm", "--no-inhibit", "--no-indicator", "--no-notify",
                     "--output", str(path), *args], env=env, stdout=sp.PIPE, text=True)
    try:
        ready = wait_for(proc, "ready")
        print("ready", ready["source"], ready["width"], ready["height"], ready["encoder"])
        assert ready["ms"] == 0
        if discard:
            assert ask("discard") == "discarding"
            assert proc.wait(timeout=10) == 0
            assert not path.exists()
            return
        assert ask("go")["state"] == "recording"
        time.sleep(.35)
        if "--viewfinder" in args:
            assert view.stat().st_mode & 0o777 == 0o600
            initial = view.read_bytes()
            assert initial.startswith(b"P6\n640 360\n255\n")
        time.sleep(.60)
        if "--viewfinder" in args:
            assert view.read_bytes() != initial
        if standby:
            assert ready["mic"] and ready["muted"] and not listening()
        assert ask("pause")["paused"]
        ms = ask("status")["ms"]
        time.sleep(.38)
        assert ask("status")["ms"] == ms
        ask("toggle-pause")
        wait_for(proc, "recording")
        if standby:
            assert not ask("toggle-mute")["muted"]
            time.sleep(.45)
            assert listening()
            time.sleep(.8)
            assert ask("mute")["muted"]
            time.sleep(.12)
            assert not listening()
        else:
            if ready["mic"]:
                assert ask("mute")["muted"]
                assert not ask("unmute")["muted"]
            time.sleep(1.25)
        assert ask("stop") == "stopping"
        out = proc.communicate(timeout=15)[0]
        assert not view.exists()
        assert proc.returncode == 0 and out.strip() == str(path), (proc.returncode, out)
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
    media = json.loads(run("ffprobe", "-v", "error", "-show_format", "-show_streams", "-of", "json", path))
    print(path.name, media["format"]["duration"], [s["codec_name"] for s in media["streams"]])
    assert 2.0 < float(media["format"]["duration"]) < 2.7
    assert path.stat().st_mode & 0o777 == 0o600
    run("ffmpeg", "-v", "error", "-xerror", "-i", path, "-map", "0", "-f", "null", "-")
    return media["streams"]


def signal(path, stream):
    pcm = sp.check_output(["ffmpeg", "-v", "error", "-i", path, "-map", f"0:a:{stream}",
                           "-ac", "1", "-ar", "48000", "-f", "s16le", "-"])
    peak = max(abs(x) for x in memoryview(pcm).cast("h"))
    print(f"audio {stream} peak: {peak}")
    assert peak > 1000


def replay(root, storage):
    path = root / f"replay-{storage}.mp4"
    proc = sp.Popen(["solar-record", "--region", "0,0 640x360", "--fps", "30", "--no-inhibit",
                     "--no-indicator", "--no-notify", "--replay", "3", "--replay-storage", storage,
                     "--output", str(path)], stdout=sp.PIPE, text=True)
    try:
        wait_for(proc, "recording")
        time.sleep(1.1)
        assert ask("record start")["recording"]
        time.sleep(2.5)
        assert ask("save 2")["file"] == str(path.with_stem(path.stem + "-1"))
        assert not ask("record stop")["recording"]
        assert ask("record start")["recording"]
        time.sleep(1.2)
        assert ask("stop") == "stopping"
        out = proc.communicate(timeout=15)[0]
        names = out.strip().splitlines()
        assert proc.returncode == 0 and len(set(names)) == 3, (proc.returncode, out)
        for name in names:
            assert Path(name).exists()
            media = json.loads(run("ffprobe", "-v", "error", "-show_format", "-of", "json", name))
            print(Path(name).name, media["format"]["duration"])
            assert 0.7 < float(media["format"]["duration"]) < 4.5
            run("ffmpeg", "-v", "error", "-xerror", "-i", name, "-map", "0", "-f", "null", "-")
        assert not list(root.glob(".solar-replay*"))
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()


def test(root):
    devices = json.loads(run("solar-record", "list", "--devices-only", "--json"))
    print(devices)
    assert any(m["id"] == "testmic" for m in devices["microphones"])
    assert devices["screens"] and devices["apps"] and not devices["encoders"]
    assert not devices["cameras"], "Use a private test session without physical devices"
    if os.environ.get("CHECK_ENCODERS"):
        full = json.loads(run("solar-record", "list", "--json"))
        print(full["encoders"])
        assert any(e["codec"] == "h264" for e in full["encoders"])
    for side in ("FL", "FR"):
        run("pw-link", f"mpv:output_{side}", f"testmic:input_{side}")
    without_screen = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY")}
    record(root / "cancel.m4a", "--mic-only", "testmic", env=without_screen, discard=True)
    voice = root / "voice.m4a"
    streams = record(voice, "--mic-only", "default", env=without_screen)
    assert len(streams) == 1 and streams[0]["codec_type"] == "audio"
    signal(voice, 0)
    audio = root / "audio.mka"
    streams = record(audio, "--audio-only", "--sound", "system", "--mic", "testmic", env=without_screen)
    assert len(streams) == 3 and all(s["codec_type"] == "audio" for s in streams)
    signal(audio, 1)
    signal(audio, 2)
    screen = root / "region.mp4"
    display = devices["screens"][0]
    assert (display["width"], display["height"]) == (1920, 1080)
    streams = record(screen, "--screen", display["name"], "--region", "0,0 420x1080", "--sound", "system", "--mic", "testmic", "--fps", "30")
    assert (streams[0]["width"], streams[0]["height"], len(streams)) == (420, 1080, 4)
    for track in range(3):
        signal(screen, track)
    standby = root / "standby.mp4"
    streams = record(standby, "--region", "0,0 480x270", "--sound", "off", "--mic-standby", "default")
    assert len(streams) == 2
    samples = sp.check_output(["ffmpeg", "-v", "error", "-i", standby, "-map", "0:a:0",
                               "-ac", "1", "-ar", "48000", "-f", "s16le", "-"])
    assert not any(samples[:2 * 40000])
    assert max(abs(x) for x in memoryview(samples).cast("h")) > 1000
    if os.environ.get("SYNTHETIC_CAMERA"):
        camera = root / "camera.mp4"
        streams = record(camera, "--camera-only", "lavfi:testsrc2=s=640x360:r=30,realtime",
                         "--fps", "30", "--viewfinder", env=without_screen)
        assert len(streams) == 1 and (streams[0]["width"], streams[0]["height"]) == (640, 360)
    for storage in ("disk", "memory"):
        replay(root, storage)
    print("Passed: replay, devices, cancel before go, arm, go, pause, resume, mute, stop, stream count, audio and decode")


if __name__ == "__main__":
    if not os.environ.get("SOLAR_PRIVATE_TEST"):
        raise SystemExit("Use a private X11 or Wayland session with virtual audio and SOLAR_PRIVATE_TEST=1")
    with tempfile.TemporaryDirectory() as folder:
        test(Path(folder))
