"""Compare model files with Glim's existing hover tests in isolated copies."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def compare(tmp, build, model):
    pages = build.parent / "tests/pages"
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen", OMP_THREAD_LIMIT="1",
               DBUS_SESSION_BUS_ADDRESS="disabled:")
    for key in ("DISPLAY", "WAYLAND_DISPLAY"):
        env.pop(key, None)
    for key in ("HOME", "XDG_CACHE_HOME", "XDG_CONFIG_HOME", "XDG_RUNTIME_DIR"):
        folder = tmp / key
        folder.mkdir(mode=0o700)
        env[key] = str(folder)
    models = {"original": build / "eng.traineddata", "candidate": model}
    passed = {key: 0 for key in models}
    for key, data in models.items():
        root = tmp / key
        root.mkdir()
        for name in ["glim-page-tests", "english-vi.sqlite"]:
            shutil.copy(build / name, root)
        tagger = "averaged_perceptron_tagger_eng"
        (root / tagger).symlink_to(build / tagger)
        (root / "eng.traineddata").symlink_to(data.resolve(strict=True))

    for page in ("1", "2", "3", "4"):
        for key in models:
            print(f"{key}, page {page}: ", end="", flush=True)
            root = tmp / key
            result = subprocess.run([root / "glim-page-tests", pages / page, "--all"],
                                    env=env, cwd=root, timeout=120)
            if result.returncode == 0:
                passed[key] += 1
            elif result.returncode != 1:
                result.check_returncode()
    for key in models:
        print(f"{key}: {passed[key]}/4 pages passed Glim's thresholds")
    return all(value == 4 for value in passed.values())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="Glim build directory with glim-page-tests")
    parser.add_argument("--model", type=Path,
                        default=Path(__file__).resolve().parents[1] / "models/lunar.traineddata")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="lunar-glim-") as directory:
        ok = compare(Path(directory), args.build.resolve(strict=True), args.model)
    raise SystemExit(0 if ok else 1)
