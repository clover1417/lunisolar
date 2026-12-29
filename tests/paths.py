"""Scan the actual installed ELF files, including loadable modules."""
import os
from pathlib import Path
import sys

prefix = Path(sys.argv[1]).resolve()
paths = {prefix, Path.home(), *(Path(p).resolve() for p in sys.argv[2:] if p)}
checked = 0
failed = False
for folder, pattern in (("bin", "lunar*"), ("bin", "solar*"), ("lib/lunar", "*.so*"),
                        ("lib/lunar-solar", "*/*.so*")):
    for file in sorted((prefix / folder).glob(pattern)):
        if file.is_symlink() or not file.is_file():
            continue
        data = file.read_bytes()
        if not data.startswith(b"\x7fELF"):
            continue
        checked += 1
        for path in paths:
            raw = os.fsencode(path)
            if raw + b"/" in data or raw + b"\0" in data:
                print(f"{file.name} contains {path}", file=sys.stderr)
                failed = True
if not checked:
    sys.exit(f"No binaries found under {prefix}")
print(f"Scanned {checked} ELF files")
sys.exit(int(failed))
