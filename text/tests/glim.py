"""Score a full frame against Glim's CSS boxes without writing to the fixture tree."""
import argparse
import json
from pathlib import Path
import subprocess
import time


def letters(word):
    return "".join(c for c in word.lower() if c.isalnum())


def score(binary, path, verbose):
    start = time.perf_counter()
    data = subprocess.check_output([binary, "--json", path.with_suffix(".png")], timeout=30)
    elapsed_ms = (time.perf_counter() - start) * 1000
    page, = json.loads(data)["pages"]
    scale_x, scale_y = page["width"] / 1536, page["height"] / 864
    words = [w for w in page["words"] if letters(w["text"])]
    exact = hits = count = 0
    for row in path.read_text(encoding="utf-8").splitlines():
        expected, x, y, w, h, _ = row.split("\t")
        if not letters(expected):
            continue
        count += 1
        x, y, w, h = map(float, (x, y, w, h))
        candidates = [
            word for word in words
            if x <= (word["x"] + word["width"] / 2) / scale_x <= x + w
            and y <= (word["y"] + word["height"] / 2) / scale_y <= y + h
        ]
        match = next((word for word in candidates if letters(word["text"]) == letters(expected)), None)
        if match:
            words.remove(match)
            hits += 1
            exact += int(match["text"] == expected)
        elif verbose:
            print(f"{expected!r} -> {[w['text'] for w in candidates]}")
    print(f"{path.stem}: {hits}/{count} normalized, {exact}/{count} literal,"
          f" {len(words)} unmatched predictions, {elapsed_ms:.1f} ms")
    return hits, exact, count


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("pages", type=Path, help="Glim tests/pages directory")
    parser.add_argument("--verbose", action="store_true")
    args = parser.parse_args()
    files = sorted(args.pages.glob("*.tsv"))
    if not files:
        parser.error("expected paired .tsv and .png files")
    rows = [score(args.binary, path, args.verbose) for path in files]
    normalized, literal, count = map(sum, zip(*rows))
    print(f"Total: {normalized}/{count} normalized, {literal}/{count} literal")
