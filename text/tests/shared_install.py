"""Verify a single model inode across Lunar and the existing Linux Glim reader."""
import argparse
import ctypes
import hashlib
import os
from pathlib import Path
import select
import shutil
import struct
import subprocess
import tempfile

from smoke import fixture


def expect_open(model, env, *command):
    # Watch the data file itself, including opens through Glim's relative symlink.
    libc = ctypes.CDLL(None, use_errno=True)
    fd = libc.inotify_init1(os.O_CLOEXEC | os.O_NONBLOCK)
    if fd < 0:
        raise OSError(ctypes.get_errno(), "inotify_init1 failed")
    try:
        opened = 0x20
        wd = libc.inotify_add_watch(fd, os.fsencode(model), opened)
        if wd < 0:
            raise OSError(ctypes.get_errno(), "inotify_add_watch failed")
        out = subprocess.check_output(command, env=env, cwd=model.parents[3],
                                      timeout=180, encoding="utf-8")
        if not select.select([fd], [], [], 1)[0]:
            raise RuntimeError(f"{command[0]} did not open the shared model")
        watch, mask = struct.unpack_from("iI", os.read(fd, 4096))
        if watch != wd or not mask & opened:
            raise RuntimeError("Unexpected model event")
        return out.strip()
    finally:
        os.close(fd)


def run(root, lunar, glim, source):
    env = dict(PATH="/usr/bin:/bin", LANG="C.UTF-8", HOME=str(root),
               XDG_CONFIG_HOME=str(root / "config"), XDG_RUNTIME_DIR=str(root),
               XDG_DATA_HOME=str(root / "data"), XDG_DATA_DIRS=str(root / "system"),
               XDG_CACHE_HOME=str(root / "cache"), QT_QPA_PLATFORM="offscreen",
               OMP_THREAD_LIMIT="1", DBUS_SESSION_BUS_ADDRESS="disabled:")
    prefix = root / "usr"
    binary = prefix / "bin"
    data = prefix / "share/glim"
    model = prefix / "share/lunar-text/models/lunar.traineddata"
    for directory in (binary, data, model.parent):
        directory.mkdir(parents=True)
    for name in ("lunar", "lunar-text"):
        shutil.copy(lunar / name, binary)
    shutil.copy(glim / "glim-page-tests", binary)
    shutil.copy(glim / "english-vi.sqlite", data)
    tagger = "averaged_perceptron_tagger_eng"
    (data / tagger).symlink_to(glim / tagger)
    shutil.copyfile(source, model)
    digest = hashlib.sha256(model.read_bytes()).hexdigest()
    link = data / "eng.traineddata"
    link.symlink_to("../lunar-text/models/lunar.traineddata")
    if not model.samefile(link) or [p for p in prefix.rglob("*.traineddata") if not p.is_symlink()] != [model]:
        raise RuntimeError("Expected one physical OCR model")
    print("Single model:", digest, model.stat().st_size, "bytes", flush=True)
    image = root / "bilingual.png"
    lines = ["Lunar photo album", "Đà Nẵng, Việt Nam"]
    fixture(image, lines)
    text = expect_open(model, env, binary / "lunar", "ocr", image)
    if text != "\n".join(lines):
        raise RuntimeError(f"Unexpected Lunar extraction: {text}")
    print("Lunar: exact mixed text, shared inode opened", flush=True)
    for name in ("lunar", "lunar-text"):
        (binary / name).unlink()
    for page in range(1, 5):
        sample = glim.parent / "tests/pages" / str(page)
        result = expect_open(model, env, binary / "glim-page-tests", sample, "--all")
        print(f"Glim {page}: {result}", flush=True)
    if hashlib.sha256(link.read_bytes()).hexdigest() != digest:
        raise RuntimeError("Model changed")
    print("Both readers opened the same installed file. All four Glim pages passed without the Lunar executables.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    default = Path(__file__).resolve().parents[2] / "build"
    parser.add_argument("glim", type=Path, help="Sibling Glim build directory")
    parser.add_argument("--bin", type=Path, default=default / "bin")
    parser.add_argument("--model", type=Path, default=default / "share/lunar-text/models/lunar.traineddata")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="lunar-shared-") as td:
        run(Path(td), args.bin.resolve(strict=True), args.glim.resolve(strict=True),
            args.model.resolve(strict=True))
