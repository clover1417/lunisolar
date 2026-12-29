#!/usr/bin/env python3
"""Changed settings must reach the running Print service without losing it."""

import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile
import time


def until(test):
    deadline = time.monotonic() + 8
    while not test():
        assert time.monotonic() < deadline
        time.sleep(0.05)


launcher = Path(sys.argv[1]).absolute()
with tempfile.TemporaryDirectory() as root:
    home = Path(root)
    run = home / "run"
    run.mkdir(mode=0o700)
    config = home / ".config/solar/solar.toml"
    env = {"HOME": root, "PATH": os.environ["PATH"], "XDG_RUNTIME_DIR": str(run),
           "QT_QPA_PLATFORM": "offscreen", "LANG": "C.UTF-8",
           "DBUS_SESSION_BUS_ADDRESS": "unix:path=/dev/null",
           "QT_FORCE_STDERR_LOGGING": "1"}
    solar = lambda *args: sp.run([launcher, *args], env=env, capture_output=True, text=True)
    service = sp.Popen([launcher, "--serve", "--shortcuts", "manual"], env=env, stderr=sp.PIPE, text=True)
    os.set_blocking(service.stderr.fileno(), False)
    line = lambda: Path(f"/proc/{service.pid}/cmdline").read_text().split("\0")
    holds = lambda ms: lambda: service.poll() is None and f"{ms}" in line()
    try:
        until(holds(220))
        until(lambda: solar("--release").returncode == 0)
        assert solar("config", "set", "capture.hold_ms", "350").returncode == 0
        until(holds(350))
        until(lambda: solar("--release").returncode == 0)

        config.write_text("[capture]\nhold_ms = 'soon'\n")
        time.sleep(1)
        assert holds(350)(), "a broken file must leave the service running"
        assert "Settings not applied" in service.stderr.read()

        replacement = config.with_suffix(".new")
        replacement.write_text("[capture]\nhold_ms = 400\n")
        replacement.replace(config)
        until(holds(400))
        until(lambda: solar("--release").returncode == 0)
    finally:
        service.terminate()
        service.wait(5)
print("the service follows its settings")
