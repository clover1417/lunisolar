"""Exercise the real installer under a temporary prefix."""
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile


def make(target, apps, *, conflict=False):
    env = {k: v for k, v in os.environ.items() if k not in ("MAKEFLAGS", "MAKEOVERRIDES")}
    result = sp.run(["make", "-s", target, f"BUILD={sys.argv[1]}", f"DESTDIR={tmp}", "PREFIX=/usr",
                     f"APPS={apps}"], env=env, check=not conflict, capture_output=conflict)
    if conflict:
        assert result.returncode != 0 and b"Another program owns" in result.stderr


with tempfile.TemporaryDirectory() as tmp:
    prefix = Path(tmp) / "usr"
    make("stage", "lunar solar")
    model = prefix / "share/lunar-text/models/lunar.traineddata"
    keep = {model: model.read_bytes()}
    for name in ("share/lunar/brushes/set", "lib/lunar/models/mine", "share/solar/settings",
                 "share/licenses/solar-record/mine", "share/lunar/lunar.toml", "bin/lunar-record",
                 "share/icons/hicolor/48x48/apps/org.lunarsolar.Solar.svg"):
        path = prefix / name
        path.parent.mkdir(parents=True, exist_ok=True)
        keep[path] = b"mine"
        path.write_bytes(keep[path])
    make("uninstall", "lunar")
    assert not (prefix / "bin/lunar").is_symlink()
    assert (prefix / "bin/solar").is_file()
    assert not (prefix / "lib/lunar/liblunar-video.so").exists()
    (prefix / "bin/lunar").write_text("calendar")
    make("uninstall", "solar")
    assert not (prefix / "bin/lunar-solar").exists()
    assert not (prefix / "bin/solar").is_symlink()
    make("stage", "lunar solar", conflict=True)
    assert not (prefix / "bin/lunar-solar").exists()
    make("stage", "solar")
    assert (prefix / "bin/solar").is_file()
    make("uninstall", "lunar solar")
    assert (prefix / "bin/lunar").read_text() == "calendar"
    for path, content in keep.items():
        assert path.read_bytes() == content, path
    for path in prefix.rglob("*"):
        if path.is_file() and path not in keep:
            assert (str(path.relative_to(prefix)) in ("bin/lunar", "bin/lunar-text")
                    or path.parent == model.parent), path
print("Uninstall preserved custom files, a changed template, an unrelated command and shared OCR")
