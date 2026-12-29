#!/usr/bin/env python3
"""Install both apps, Lunar alone and Solar alone, then check what each command can do."""
import json
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tempfile

launcher = Path(sys.argv[1] if len(sys.argv) > 1 else "build/bin/lunar-solar").resolve(strict=True)
PARTS = {"lunar": ["lunar-gui"], "solar": ["solar-capture", "solar-record"]}


def install(root, apps):
    folder = root / "bin"
    folder.mkdir(parents=True)
    shutil.copy2(launcher, folder / "lunar-solar")
    for app in apps:
        (folder / app).symlink_to("lunar-solar")
        for part in PARTS[app]:
            stub = folder / part
            stub.write_text(f'#!/bin/sh\necho {part} "$@"\n')
            stub.chmod(0o755)
    (root / "picture.png").write_bytes(b"x")

    def call(app, *args, ok=True):
        env = dict(HOME=str(root), PATH="/usr/bin", LANG="C.UTF-8", XDG_RUNTIME_DIR=str(root))
        res = sp.run([folder / app, *args], cwd=root, env=env, text=True, capture_output=True, timeout=10)
        assert (res.returncode == 0) == ok, (app, args, res)
        return res.stdout + res.stderr
    return call


def both(root):
    call = install(root, ["lunar", "solar"])
    lunar, solar = root / ".config/lunar/lunar.toml", root / ".config/solar/solar.toml"
    for app in ("lunar", "solar"):
        call(app, "config", "set", "record.fps", "120" if app == "lunar" else "90")
        call(app, "config", "set", "playback.volume", "55" if app == "lunar" else "45")
        for reader in ("lunar", "solar"):
            assert call(reader, "config", "get", "record.fps").strip() == ("120" if app == "lunar" else "90")
            assert call(reader, "config", "get", "playback.volume").strip() == ("55.0" if app == "lunar" else "45.0")
    assert '\nfps = "90"' in solar.read_text() and "\nfps" not in lunar.read_text()
    assert "\nvolume = 45" in lunar.read_text() and "\nvolume" not in solar.read_text()
    items = json.loads(call("solar", "config", "list", "--json"))
    assert {i["app"] for i in items} == {"lunar", "solar"} and all(i["help"] for i in items)
    assert next(i for i in items if i["key"] == "record.fps")["file"] == str(solar)
    for app in ("lunar", "solar"):
        text = call(app, "--help")
        assert "\n  shot " in text and "\n  open " in text, text
        assert "solar-capture" in call(app, "shot", "--region")
        args = call(app, "record", "--mic", "default")
        assert args.startswith("solar-record ") and "--mic default" in args and "--fps 90" in args, args
        armed = call(app, "record", "--arm", "--mic", "default")
        assert armed.count("--mic ") == 1 and "--mic default" in armed and "--mic-standby" not in armed
        assert "--voice" in call(app, "voice") and "--camera" in call(app, "camera")
        assert "--record" in call(app, "screen")
        assert "lunar-gui" in call(app, "open", "picture.png")
        assert "lunar-gui" in call(app, "edit", "picture.png")
    assert "--region --edit" in call("solar") and "lunar-gui" in call("lunar", "picture.png")
    call("solar", "config", "set", "record.fps", "9000", ok=False)
    call("solar", "config", "set", "record.quality", "invalid", ok=False)
    call("solar", "config", "set", "record.nothing", "1", ok=False)
    assert 'fps = "90"' in solar.read_text()
    call("lunar", "config", "unset", "record.fps")
    assert call("solar", "config", "get", "record.fps").strip() == "60"
    call("solar", "modules", "disable", "text")
    assert call("lunar", "config", "get", "modules.text").strip() == "false"
    lunar.write_text("[viewer]\nbroken = 1\n")
    assert "skipped" in call("solar", "shot")
    call("lunar", "open", "picture.png", ok=False)
    call("lunar", "config", "check", ok=False)
    lunar.write_text("[capture]\nhold_ms = 300\n")
    call("solar", "config", "set", "capture.hold_ms", "400")
    assert "has no effect" in call("lunar", "config", "check")
    linked = root / "dotfiles.toml"
    linked.write_text("# mine\n[record]\nfps = 30 # smooth enough\n")
    solar.unlink()
    solar.symlink_to(linked)
    call("lunar", "config", "set", "record.microphone", "default")
    assert solar.is_symlink() and "# smooth enough" in linked.read_text()
    args = call("lunar", "record")
    assert "--fps 30" in args and "--mic default" in args, args
    linked.write_text('[record]\nquality = "hevc444" # old preset\ncamera_size = 33\nindicator = false\n')
    call("lunar", "config", "unset", "record.codec")
    assert call("solar", "config", "get", "record.codec").strip() == "auto"
    assert call("solar", "config", "get", "record.color").strip() == "444"
    assert "# old preset" in linked.read_text() and solar.is_symlink()
    old = linked.read_bytes(), lunar.read_bytes()
    call("solar", "config", "unset", "record.color", "record.controls", "--set",
         "playback.volume", "62", "record.fps", "9000", ok=False)
    assert old == (linked.read_bytes(), lunar.read_bytes())
    call("solar", "config", "unset", "record.color", "record.controls", "--set",
         "playback.volume", "62", "record.fps", "120")
    assert call("lunar", "config", "get", "record.camera_box").strip() == "br 33"
    assert call("lunar", "config", "get", "record.controls").strip() == "auto"
    assert call("lunar", "config", "get", "record.fps").strip() == "120"
    assert call("solar", "config", "get", "playback.volume").strip() == "62.0"


def alone(root, app):
    other = "solar" if app == "lunar" else "lunar"
    call = install(root, [app])
    foreign = root / "bin" / other
    foreign.write_text("#!/bin/sh\nexit 1\n")
    foreign.chmod(0o755)
    text = call(app, "--help")
    assert ("\n  open " in text) == (app == "lunar") and ("\n  shot " in text) == (app == "solar"), text
    keys = json.loads(call(app, "config", "list", "--json"))
    assert {k["app"] for k in keys} == {app}
    mine, theirs = [("playback.volume", "40"), ("record.fps", "30")][:: 1 if app == "lunar" else -1]
    call(app, "config", "set", *mine)
    assert "not installed" in call(app, "config", "set", *theirs, ok=False)
    call(app, "modules", "disable", "text")
    leftover = root / f".config/{other}/{other}.toml"
    leftover.parent.mkdir(parents=True)
    leftover.write_text("not even toml [")
    if app == "lunar":
        assert "lunar-gui" in call(app, "picture.png")
        assert "Solar does this and it is not installed" in call(app, "shot", ok=False)
        assert "Solar does this and it is not installed" in call(app, "record", ok=False)
    else:
        assert "solar-capture" in call(app, "shot") and "solar-record" in call(app, "record")
        assert "Lunar does this and it is not installed" in call(app, "edit", "picture.png", ok=False)
    for shell in ("bash", "zsh", "fish"):
        assert app in call(app, "completions", shell)


with tempfile.TemporaryDirectory(prefix="lunar-install-") as temp:
    both(Path(temp, "both"))
    alone(Path(temp, "lunar"), "lunar")
    alone(Path(temp, "solar"), "solar")
print("both apps, Lunar alone and Solar alone passed")
