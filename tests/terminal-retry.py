#!/usr/bin/env python3
"""Check the mpv retry boundaries and driver crash order on an isolated PTY."""

import argparse
import json
import os
from pathlib import Path
import pty
import subprocess
import sys
import tempfile
import termios

from terminal import session


def check(binary, root, args, outcomes, retries=()):
    log = root / "calls"
    log.write_text("")
    env = dict(PATH=str(root), HOME=str(root), LUNAR_SOLAR_CONFIG=str(root / "config.toml"),
               LUNAR_TERM_DRIVER="kitty", PLAN=json.dumps(outcomes))
    master, slave = pty.openpty()
    try:
        state = termios.tcgetattr(slave)
        result = subprocess.run([binary, "tui", *args], env=env, cwd=root, timeout=5,
                                stdin=slave, stdout=slave, stderr=slave, preexec_fn=session)
        assert termios.tcgetattr(slave) == state, (args, outcomes)
    finally:
        os.close(master)
        os.close(slave)
    calls = [json.loads(line) for line in log.read_text().splitlines()]
    assert calls and calls[0] == ["--no-config", "--list-options"], (args, calls)
    calls = calls[1:]
    assert len(calls) == len(outcomes), (args, outcomes, calls)
    assert all("--" in call for call in calls), (args, calls)
    assert (result.returncode == 0) == (outcomes[-1] == 0), (args, outcomes, result)
    for i, call in enumerate(calls[1:], 1):
        first = calls[0]
        pos = first.index("--")
        assert call == [*first[:pos], *retries[:i], *first[pos:]], calls


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", type=Path, default=Path("build/bin"))
    binary = (parser.parse_args().bin / "lunar").resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="lunar-retry-") as tmp:
        root = Path(tmp)
        player = root / "mpv"
        player.write_text(f"#!{sys.executable}\n" + """import json, os, sys
from pathlib import Path
log = Path("calls")
index = sum("--" in json.loads(line) for line in log.read_text().splitlines())
with log.open("a") as output:
    print(json.dumps(sys.argv[1:]), file=output)
if "--list-options" in sys.argv:
    sys.exit(0)
code = json.loads(os.environ["PLAN"])[index]
if code < 0:
    os.kill(os.getpid(), -code)
sys.exit(code)
""")
        player.chmod(0o700)
        movie = "clip.MKV"
        for name in (movie, "clip.mp4", "list.m3u"):
            (root / name).touch()
        lavf, tct = "--demuxer=lavf", "--vo=tct"
        check(binary, root, [movie], [2, 0], [lavf])
        check(binary, root, [movie], [2, 2], [lavf])
        check(binary, root, [movie], [2, -6, 0], [lavf, tct])
        check(binary, root, [movie], [-11, 2, 0], [tct, lavf])
        check(binary, root, [movie], [2, -6, -6], [lavf, tct])
        for code in (0, 1, 3, 4):
            check(binary, root, [movie], [code])
        for args in (["-"], ["https://example.invalid/clip.mkv"], ["clip.mp4"],
                     ["list.m3u"], [movie, movie], ["--mpv=playlist=list.m3u", movie],
                     ["--mpv=demuxer=mkv", movie], ["--mpv=demuxer=lavf", movie]):
            check(binary, root, args, [2])
        print("OK: mpv capability probe, local MKV retry, exclusions, both crash orders, terminal restoration")


if __name__ == "__main__":
    main()
