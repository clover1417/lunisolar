#!/usr/bin/env python3
"""Check numeric directory and filename order in the real browser, without opening media."""

import argparse
import os
from pathlib import Path
import pty
import subprocess as sp
import tempfile
import termios

from terminal import read_until, session


def check(binary, home):
    folders = ["Section 2", "Section 10"]
    pictures = ["Page 1.png", "Page 002.png", "Page 02.png", "Page 2.png", "Page 10.png",
                "Ảnh 2.3.png", "Ảnh 02.11.png", "Ảnh 10.1.png"]
    for name in reversed(pictures):
        (home / name).touch()
    for name in reversed(folders):
        (home / name).mkdir()
    env = dict(HOME=str(home), LANG="C.UTF-8", TERM="xterm-256color", XDG_RUNTIME_DIR=str(home),
               LUNAR_SOLAR_CONFIG=str(home / "lunar.toml"), PATH=str(home))
    master, slave = pty.openpty()
    try:
        termios.tcsetwinsize(slave, (24, 80))
        before = termios.tcgetattr(slave)
        with sp.Popen([binary, "tui", home], cwd=home, env=env, stdin=slave, stdout=slave,
                      stderr=slave, preexec_fn=session) as proc:
            try:
                frame = read_until(master, proc, b"Filter").decode()
                os.write(master, b"q")
                proc.wait(timeout=5)
            finally:
                if proc.poll() is None:
                    proc.kill()
            if proc.returncode or termios.tcgetattr(slave) != before:
                raise RuntimeError("browser did not exit cleanly and restore the terminal")
    finally:
        os.close(master)
        os.close(slave)
    names = folders + pictures
    visible = sorted(names, key=frame.index)
    if visible != names:
        raise AssertionError(f"expected {names}, got {visible}")
    print("Browser: folders first, numeric order, leading zeros and Unicode passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", type=Path, default=Path("build/bin"))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="lunar-browser-") as tmp:
        check((args.bin / "lunar").resolve(strict=True), Path(tmp))
