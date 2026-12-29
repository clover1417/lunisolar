#!/usr/bin/env python3
"""Stand-in for solar-record. Speaks the whole contract and records nothing.

Behaviour comes from ENGINE_* variables so one program covers every test:
ENGINE_MODE    normal, refuse, die, slow, silent, lowdisk, fail
ENGINE_AFTER   seconds until die, silent, lowdisk or fail happen (default 1)
ENGINE_REASON  sentence for refuse and fail
ENGINE_SAMPLE  video copied to the finished file
ENGINE_LIST    JSON file printed by list
ENGINE_LOG     every option list and command, one JSON line each
ENGINE_SCREEN  name and area of the recorded screen, such as "DP-1 0,0 1920x1080"
"""

import json
import math
import os
from pathlib import Path
import re
import shutil
import signal
import socket
import subprocess as sp
import sys
import threading
import time

SHAPE = re.compile(r"(-?\d+),(-?\d+) (\d+)x(\d+)")
SAMPLE_LIST = {
    "screens": [{"name": "SAMPLE-1", "x": 0, "y": 0, "width": 1536, "height": 864, "scale": 1.25,
                 "refresh": 60, "hdr": False}],
    "windows": [],
    "apps": [{"name": "Firefox", "playing": True}, {"name": "Spotify", "playing": False}],
    "microphones": [{"id": "sample.mic", "name": "Desk microphone", "default": True, "muted": False}],
    "cameras": [{"id": "/dev/video0", "name": "Sample camera"}],
    "encoders": [
        {"codec": "h264", "name": "h264_vaapi", "hardware": True, "color444": False, "hdr": False},
        {"codec": "hevc", "name": "hevc_vaapi", "hardware": True, "color444": True, "hdr": True}],
}


def env(name, default=""):
    return os.environ.get("ENGINE_" + name, default)


def note(kind, value):
    if path := env("LOG"):
        with open(path, "a") as file:
            file.write(json.dumps({"kind": kind, "value": value, "at": time.monotonic()}) + "\n")


class Engine:
    def __init__(self, args):
        self.args = args
        self.mode = env("MODE", "normal")
        self.lock = threading.RLock()
        self.done = threading.Event()
        self.ms = 0
        self.since = None
        self.last = None
        self.notice = None
        self.mic = self.value("--mic", "off") != "off"
        sounds = self.values("--sound") or ["system"]
        self.sound = sounds != ["off"]
        self.mic_muted = self.sound_muted = False
        self.camera = self.value("--camera", "off") != "off"
        self.camera_on = self.camera
        box = [float(x) for x in self.value("--camera-box", ".74,.7,.24").split(",")]
        self.box = [*box, box[2] * 9 / 16]
        self.replay = int(self.value("--replay", 0))
        self.nested = False
        self.state = "preparing"
        area = self.value("--region")
        name, _, whole = env("SCREEN", "SAMPLE-1 0,0 1536x864").partition(" ")
        self.display = self.value("--screen") or name
        self.source = ("region" if area else "window" if self.value("--window") else
                       "camera" if self.value("--camera-only") else
                       "mic" if self.value("--mic-only") else
                       "audio" if "--audio-only" in args else "screen")
        self.region = area or whole
        folder = Path(os.environ.get("SOLAR_DIR") or os.environ["XDG_RUNTIME_DIR"])
        self.ending = self.value("--format", "mp4")
        output = self.value("--output")
        self.file = Path(output) if output else folder / f"Recording {os.getpid()}.{self.ending}"

    def value(self, name, default=None):
        found = self.values(name)
        return found[-1] if found else default

    def values(self, name):
        result = []
        for i, word in enumerate(self.args):
            if word == name and i + 1 < len(self.args):
                result.append(self.args[i + 1])
            elif word.startswith(name + "="):
                result.append(word.partition("=")[2])
        return result

    def now(self):
        return self.ms + (int((time.monotonic() - self.since) * 1000) if self.since else 0)

    def enter(self, state):
        with self.lock:
            self.ms = self.now()
            self.since = time.monotonic() if state == "recording" else None
            self.state = state

    def status(self):
        with self.lock:
            ms = self.now()
            wave = abs(math.sin(time.monotonic() * 2.3))
            _, _, width, height = map(int, SHAPE.match(self.region).groups())
            left = 1.6 if self.notice and self.notice["code"] == "disk" else 126
            result = {
                "state": self.state, "paused": self.state == "paused", "ms": ms,
                "source": self.source, "display": self.display, "direct": True,
                "mic": self.mic, "muted": self.mic_muted,
                "micLevel": 0 if self.mode == "silent" or self.mic_muted else .05 + wave * .7,
                "sound": self.sound, "soundMuted": self.sound_muted,
                "soundLevel": 0 if self.sound_muted else .2 + wave * .6,
                "camera": self.camera, "cameraOn": self.camera_on,
                "replay": self.replay > 0, "recording": not self.replay or self.nested, "recovering": False,
                "recoveries": 0, "missingMs": 0, "dropped": 0,
                "file": str(self.file), "bytes": ms * 1400, "freeBytes": 92_000_000_000,
                "minutesLeft": left, "limitMs": int(self.value("--limit", 0)) * 1000,
                "limitBytes": int(self.value("--limit-size", 0)) * 1_000_000,
                "codec": "h264", "encoder": "h264_vaapi", "container": self.ending,
                "width": width, "height": height, "fps": 60, "notice": self.notice}
            if self.source in ("region", "window"):
                result["region"] = self.region
            if self.camera:
                result["cameraBox"] = self.box
            if self.last:
                result.update(self.last)
            return result

    def finish(self, state, cut=None):
        with self.lock:
            if self.state in ("saving", "saved", "discarded", "failed"):
                return
            self.enter("saving")
            if cut is not None:
                self.ms = min(self.ms, max(1000, cut))
        time.sleep(.25)
        if state == "discarded":
            self.file.unlink(missing_ok=True)
            self.last = {"state": state}
        elif state == "failed":
            self.last = {"state": state, "notice": self.notice}
        else:
            self.file.parent.mkdir(parents=True, exist_ok=True)
            if sample := env("SAMPLE"):
                shutil.copyfile(sample, self.file)
            else:
                self.file.write_bytes(b"sample" * 200)
            self.last = {"state": state, "bytes": self.file.stat().st_size}
        self.state = state
        time.sleep(.25)
        if state == "saved" and os.environ.get("SOLAR_NOTIFY") != "0" and "--no-notify" not in self.args:
            self.capture("--recorded", str(self.file))
        self.done.set()

    def capture(self, *args):
        screens = Path(env("CAPTURE") or Path(sys.argv[0]).resolve().parent / "solar-capture")
        if screens.is_file():
            sp.Popen([screens, *args], stdin=sp.DEVNULL, start_new_session=True)

    def later(self, state, cut=None):
        threading.Thread(target=self.finish, args=(state, cut), daemon=True).start()

    def answer(self, line):
        note("command", {"text": line, "ms": self.now()})
        live = self.state in ("recording", "paused")
        match line.split():
            case ["status"]:
                return json.dumps(self.status())
            case ["go"] if self.state == "ready":
                self.enter("recording")
                self.mishap()
            case ["stop"] if self.state != "saving":
                self.later("saved" if live else "discarded")
                return "stopping"
            case ["stop", "at", ms] if live and ms.lstrip("-").isdigit():
                self.later("saved", int(ms))
                return "stopping"
            case ["discard"] if self.state != "saving":
                self.later("discarded")
                return "stopping"
            case ["pause"] if self.state == "recording":
                self.enter("paused")
            case ["resume"] if self.state == "paused":
                self.enter("recording")
            case ["toggle-pause"] if live:
                self.enter("paused" if self.state == "recording" else "recording")
            case ["mute"] if self.mic:
                self.mic_muted = True
            case ["unmute"] if self.mic:
                self.mic_muted = False
            case ["toggle-mute"] if self.mic:
                self.mic_muted = not self.mic_muted
            case ["mute", "sound"] if self.sound:
                self.sound_muted = True
            case ["unmute", "sound"] if self.sound:
                self.sound_muted = False
            case ["volume", "mic" | "sound", amount] if 0 <= float(amount) <= 2:
                pass
            case ["camera", "on" | "off" as state] if self.camera:
                self.camera_on = state == "on"
            case ["camera", "move", x, y, width] if self.camera:
                self.box = [float(x), float(y), float(width), float(width) * 9 / 16]
            case ["save"] if self.replay:
                return self.keep(self.replay)
            case ["save", seconds] if self.replay and seconds.isdigit():
                return self.keep(int(seconds))
            case ["record", "start"] if self.replay and not self.nested:
                self.nested = True
            case ["record", "stop"] if self.nested:
                self.nested = False
            case _:
                return "error"
        return "ok"

    def keep(self, seconds):
        path = self.file.with_name(f"Replay {seconds}s.{self.ending}")
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"replay")
        if os.environ.get("SOLAR_NOTIFY") != "0":
            self.capture("--recorded", str(path), "--replay")
        return json.dumps({**self.status(), "file": str(path)})

    def mishap(self):
        def act():
            time.sleep(float(env("AFTER", "1")))
            if self.mode == "die":
                note("died", os.getpid())
                os.kill(os.getpid(), signal.SIGKILL)
            elif self.mode == "lowdisk":
                self.notice = {"code": "disk", "text": "Two minutes left on the disk"}
            elif self.mode == "silent":
                self.notice = {"code": "silent", "text": "The microphone is silent"}
            elif self.mode == "fail":
                self.notice = {"code": "encoder", "text": env("REASON", "The graphics card stopped")}
                self.finish("failed")
        if self.mode in ("die", "lowdisk", "silent", "fail"):
            threading.Thread(target=act, daemon=True).start()

    def serve(self, connection):
        with connection, connection.makefile("r") as lines:
            try:
                for line in lines:
                    line = line.strip()
                    if line != "watch":
                        connection.sendall((self.answer(line) + "\n").encode())
                        continue
                    note("command", {"text": line, "ms": self.now()})
                    while True:
                        status = self.status()
                        connection.sendall((json.dumps(status) + "\n").encode())
                        if status["state"] in ("saved", "discarded", "failed"):
                            return
                        time.sleep(.1)
            except (OSError, ValueError):
                return

    def run(self):
        path = Path(os.environ["XDG_RUNTIME_DIR"]) / "solar-record.sock"
        if self.mode == "refuse":
            print(env("REASON", "This screen cannot be recorded"), file=sys.stderr)
            return 1
        with socket.socket(socket.AF_UNIX) as probe:
            if probe.connect_ex(str(path)) == 0:
                print("A recording is already running", file=sys.stderr)
                return 1
        path.unlink(missing_ok=True)
        listener = socket.socket(socket.AF_UNIX)
        listener.bind(str(path))
        listener.listen()
        for name in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
            signal.signal(name, lambda *_: self.later("saved"))

        def accept():
            while True:
                connection, _ = listener.accept()
                threading.Thread(target=self.serve, args=(connection,), daemon=True).start()
        threading.Thread(target=accept, daemon=True).start()
        time.sleep(1.2 if self.mode == "slow" else .15)
        self.state = "ready"
        if "--arm" not in self.args:
            self.enter("recording")
            self.mishap()
            if "--no-indicator" not in self.args:
                self.capture("--indicator")
        limit = int(self.value("--limit", 0)) * 1000
        while not self.done.wait(.1):
            if limit and self.now() >= limit:
                self.finish("saved")
        path.unlink(missing_ok=True)
        time.sleep(.05)
        return 0


def main():
    args = sys.argv[1:]
    if args[:1] == ["record"]:
        args = args[1:]
    note("start", args)
    if args[:1] == ["list"]:
        path = env("LIST")
        print(json.dumps(json.loads(Path(path).read_text()) if path else SAMPLE_LIST))
        return 0
    return Engine(args).run()


if __name__ == "__main__":
    sys.exit(main())
