#!/usr/bin/env python3
"""Check the native command provider contract with only the Rust launcher installed."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def check(bin_dir, root):
    target = root / "bin"
    target.mkdir()
    launcher = shutil.copy2(bin_dir / "lunar", target)
    source = root / "Tài liệu $(echo name) ; 'test'.png"
    source.write_bytes(b"opaque input for custom actions")
    path = str(source)
    future = str(root / "edited name.png")
    stream = "https://fixture.invalid/video?id=2&lang=fr"
    resolved = "https://fixture.invalid/resolved"
    events = root / "calls.jsonl"
    config = root / "lunar.toml"
    env = dict(HOME=str(root), LUNAR_SOLAR_CONFIG=str(config), LUNAR_SESSION="old-session",
               PATH=os.environ["PATH"], LANG="C.UTF-8")
    recorder = root / "record calls.py"
    recorder.write_text("""
import json, os, sys
provider = sys.argv[1]
session = json.loads(os.environ.get("LUNAR_SESSION", "null"))
with open("calls.jsonl", "a") as f:
    print(json.dumps([provider, sys.argv[2:], session, os.getenv("LUNAR_EVENT")]), file=f)
if provider == "streaming":
    print("https://fixture.invalid/resolved")
else:
    print(provider)
""")
    cases = {
        "open": ("gui", ["open", path], [path]),
        "edit": ("annotation", ["edit", path], [path]),
        "comparison": ("comparison", ["compare", path, path], [path, path]),
        "playback": ("playback", ["play", path, "--speed", "1.25", "--reverse",
                                  "--start", "0:02", "--length", "4", "--volume", "65"], [path]),
        "terminal": ("terminal", ["tui", path], [path]),
        "ocr": ("text", ["ocr", path, "--at", "1:04.25", "--json", "--region", "0,1,2,3",
                         "--model", "a custom model"], ["--json", "--at", "64.25", "--region",
                                                      "0,1,2,3", "--model", "a custom model", path]),
        "transcribe": ("transcribe", ["transcribe", path], [path]),
        "export": ("export", ["export", path, future, "--mirror"], [path, future, "--mirror"]),
        "metadata": ("metadata", ["info", path], [path]),
        "capture": ("capture", ["capture", "--region", "--edit"], ["--region", "--edit"]),
        "color": ("color", ["color"], []),
        "streaming": ("streaming", ["play", stream], [stream]),
    }
    hooks = ["on_image_open", "on_media_open", "after_export", "after_capture"]
    data = ["[providers]", *(f'{name} = "{name}"' for name in cases), "[hooks]",
            *(f'{hook} = ["first", "skipped", "last"]' for hook in hooks)]
    for name in [*cases, "first", "skipped", "last"]:
        data.extend([f"[extensions.{name}]", "command = " + json.dumps(sys.executable),
                     "args = " + json.dumps([str(recorder), name])])
        if name == "skipped":
            data.append("enabled = false")
    config.write_text("\n".join(data) + "\n")

    def run(*args, disabled=None):
        events.write_text("")
        result = subprocess.run([launcher, *args], cwd=root, env=env, text=True,
                                capture_output=True, timeout=5)
        calls = [json.loads(line) for line in events.read_text().splitlines()]
        if disabled:
            assert result.returncode == 1 and disabled in result.stderr and not calls, (args, result, calls)
        else:
            assert result.returncode == 0, (args, result)
            if calls:
                assert result.stdout.strip() == "\n".join(c[0] for c in calls if c[0] != "streaming")
        return calls

    run("config", "check")
    for name, (module, args, expected) in cases.items():
        calls = run(*args)
        if name == "streaming":
            assert len(calls) == 2 and calls[1][:2] == ["playback", [resolved]], calls
            assert calls[1][2]["play"] is True
        else:
            assert len(calls) == 1
        provider, actual, session, event = calls[0]
        assert provider == name and expected == actual and event is None, calls
        if name in {"open", "edit", "playback", "comparison"}:
            assert session["edit"] == (name == "edit") and session["play"] == (name == "playback")
            assert session["compare"] == (name == "comparison")
            if name == "playback":
                assert {"start": "6", "end": "2", "speed": "1.25", "volume": "65",
                        "play-direction": "backward"}.items() <= session["options"].items()
        else:
            assert session is None
        run("modules", "disable", module)
        run(*args, disabled=f"module {module} disabled")
        run("modules", "enable", module)
    for hook in hooks:
        assert run("hook", hook, path) == [[name, [path], None, hook] for name in ("first", "last")]
    run("run", "skipped", disabled="extension skipped disabled")
    run("modules", "disable", "extensions")
    for _, args, _ in cases.values():
        run(*args, disabled="module extensions disabled")
    for hook in hooks:
        assert not run("hook", hook, path)
    assert source.read_bytes() == b"opaque input for custom actions" and not Path(future).exists()
    print(f"{len(cases)} command providers and {len(hooks)} ordered hooks passed with the launcher alone")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="lunar-providers-") as temp:
        check(Path(sys.argv[1] if len(sys.argv) > 1 else "build/bin").resolve(), Path(temp))
