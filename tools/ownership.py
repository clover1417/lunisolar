"""Keep per-app receipts for source installs, including optional modules."""
import argparse
import hashlib
import json
from pathlib import Path


def files(app):
    title = app.title()
    yield f"share/{app}/{app}.toml"
    yield f"share/bash-completion/completions/{app}"
    yield f"share/zsh/site-functions/_{app}"
    yield f"share/fish/vendor_completions.d/{app}.fish"
    if app == "solar" and not args.capture:
        return
    for size in ("16x16", "24x24", "scalable", "symbolic"):
        suffix = "-symbolic" if size == "symbolic" else ""
        yield f"share/icons/hicolor/{size}/apps/org.lunarsolar.{title}{suffix}.svg"
    desktop = f"share/applications/org.lunarsolar.{title}"
    if app == "lunar":
        if args.gui:
            yield "bin/lunar-gui"
            yield desktop + ".desktop"
            if args.playback:
                yield "lib/lunar/liblunar-video.so"
    else:
        yield "bin/solar-capture"
        yield desktop + ".desktop"
        yield desktop + ".Capture.desktop"
        if args.record:
            yield "bin/solar-record"
            yield "share/licenses/solar-record/recorder"
            yield desktop + ".Voice.desktop"
            yield desktop + ".Camera.desktop"


def digest(path):
    if path.is_symlink() or not path.is_file():
        return None
    return hashlib.sha256(path.read_bytes()).hexdigest()


def launcher(app):
    path = root / "bin" / app
    return path.parent.resolve() == path.parent and path.is_symlink() and path.readlink() == Path("lunar-solar")


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("action", choices=["check", "remember", "remove"])
parser.add_argument("prefix", type=Path)
parser.add_argument("apps", nargs="+", choices=["lunar", "solar"])
for feature in ("gui", "playback", "capture", "record"):
    parser.add_argument("--" + feature, type=int, default=1)
args = parser.parse_args()
root = args.prefix.resolve()
shared = root / "bin/lunar-solar"
for app in args.apps:
    link = root / "bin" / app
    receipt = root / "share" / app / ".lunar-solar-files"
    if receipt.is_symlink() or receipt.parent.resolve() != receipt.parent:
        raise SystemExit(f"Refusing to follow a symlink to {receipt}")
    if args.action == "check":
        if (link.exists() or link.is_symlink()) and not launcher(app):
            raise SystemExit(f"Another program owns {link}")
        continue
    saved = json.loads(receipt.read_text()) if receipt.is_file() else {}
    if args.action == "remember":
        saved.update({name: digest(root / name) for name in files(app)})
        saved["bin/lunar-solar"] = digest(shared)
        receipt.write_text(json.dumps(saved, sort_keys=True) + "\n")
        # Installing just one app can also upgrade the other app's dispatcher.
        other = "solar" if app == "lunar" else "lunar"
        sibling = root / "share" / other / receipt.name
        if other not in args.apps and sibling.is_file() and sibling.resolve() == sibling:
            data = json.loads(sibling.read_text())
            data["bin/lunar-solar"] = saved["bin/lunar-solar"]
            sibling.write_text(json.dumps(data, sort_keys=True) + "\n")
    elif saved:
        for name in files(app):
            path = root / name
            if path.parent.resolve() == path.parent and saved.get(name) and digest(path) == saved[name]:
                path.unlink()
        if launcher(app):
            link.unlink()
        receipt.unlink()
        if (shared.parent.resolve() == shared.parent and not any(map(launcher, ("lunar", "solar")))
                and saved.get("bin/lunar-solar") and digest(shared) == saved["bin/lunar-solar"]):
            shared.unlink()
