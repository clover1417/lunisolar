#!/usr/bin/env python3
"""Ctrl+Print draws in place when Solar is alone and opens Lunar when it is installed."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess as sp
import time

from x11 import control_ready, private_display, stop


def run_tests(binary, root):
    from PySide6.QtWidgets import QApplication, QWidget

    app = QApplication([])
    window = QWidget()
    window.resize(640, 400)
    window.setStyleSheet("background: #3871fc")
    window.show()
    app.processEvents()
    programs = root / "programs"
    programs.mkdir()
    shutil.copy2(binary, programs / "solar-capture")
    opened = root / "opened"

    def xdo(*args):
        sp.run(["xdotool", *map(str, args)], timeout=3, check=True)

    def until(test, label):
        deadline = time.monotonic() + 5
        while not test():
            app.processEvents()
            if time.monotonic() > deadline:
                raise TimeoutError(label)
            time.sleep(0.02)

    def overlay():
        return sp.run(["xdotool", "search", "--onlyvisible", "--name", "^Solar Selection$"],
                      stdout=sp.DEVNULL, timeout=2).returncode == 0

    def ctrl_print(name):
        folder = root / name
        tool = [programs / "solar-capture"]
        service = sp.Popen([*tool, "--serve", "--shortcuts", "manual", "--no-copy", "--no-notify",
                            "--directory", folder, "--filename", "shot.png"],
                           env=dict(os.environ, HL_INITIAL_WORKSPACE_TOKEN="startup"))
        try:
            until(lambda: control_ready(Path(os.environ["XDG_RUNTIME_DIR"])), "service")
            sp.run([*tool, "--press", "--edit"], check=True, timeout=3)
            until(overlay, "selection")
            time.sleep(0.4)
            xdo("mousemove", 120, 90, "mousedown", 1, "mousemove", 300, 220, "mousemove", 420, 300)
            time.sleep(0.2)
            xdo("mouseup", 1)
            time.sleep(0.8)
            released = (folder / "shot.png").exists()
            if not released:
                assert overlay(), "the drawing tools closed without saving"
                xdo("key", "Return")
            until((folder / "shot.png").exists, "saved file")
            return released
        finally:
            stop(service)

    assert not ctrl_print("alone"), "Solar alone must keep the region open for drawing"
    assert not opened.exists()

    for part in ("lunar", "lunar-gui"):
        stub = programs / part
        stub.write_text(f'#!/bin/sh\necho "$HL_INITIAL_WORKSPACE_TOKEN" "$@" > "{opened}"\n')
        stub.chmod(0o755)
    assert ctrl_print("both"), "with Lunar, letting go must save at once"
    until(opened.exists, "Lunar")
    assert opened.read_text().split() == ["edit", str(root / "both/shot.png")]


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--bin", type=Path, required=True)
    args = parser.parse_args()
    with private_display() as root:
        run_tests(args.bin.absolute() / "solar-capture", Path(root))
    print("Ctrl+Print with and without Lunar passed")
