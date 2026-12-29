"""Check the Solar to Lunar handoff inside the disposable desktop session."""
import os
from pathlib import Path
import subprocess as sp
import time

from run import fixtures, running, visible

if os.environ.get("SOLAR_TEST_DISPLAY") != os.environ.get("DISPLAY") or not os.environ.get("DISPLAY"):
    raise SystemExit("Run through tests/desktops/vm.sh in a disposable session")

out = Path("build/vm").resolve()
out.mkdir(parents=True, exist_ok=True)
binary = Path("build/bin").resolve()


def capture(name, process):
    target = out / name
    for _ in range(20):
        running(process)
        time.sleep(.3)
        target.unlink(missing_ok=True)
        sp.run([binary / "solar", "shot", "--no-copy", "--no-notify", "--output", target],
               check=True, timeout=12)
        if visible(target):
            return target
    raise RuntimeError(f"Missing fixture colors in {name}")


image, _ = fixtures()
with sp.Popen(["mpv", "--no-config", "--no-audio", "--vo=x11", "--geometry=960x540",
               "--image-display-duration=inf", image]) as player:
    try:
        shot = capture("desktop.png", player)
    finally:
        player.terminate()

# Remove the original window before looking for the colors in Lunar.
with sp.Popen([binary / "lunar", "open", shot]) as viewer:
    try:
        sp.run(["xdotool", "search", "--sync", "--onlyvisible", "--name", "desktop.png.*Lunar"],
               timeout=20, check=True)
        capture("lunar.png", viewer)
    finally:
        viewer.terminate()
