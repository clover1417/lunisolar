"""Fine-tune the Latin base from train.py on deterministic desktop text."""
import argparse
import hashlib
import os
from pathlib import Path
import random
import subprocess
import tempfile

from screen_render import encode

LABELS = Path(__file__).resolve().with_name("screen-labels.tsv")
LABEL_HASH = "3f7c6016ebd2de9ba9b7e9a7fc60fcf374abd66a196d18222182f00a2d38fc60"
BASE_HASH = "f8676fa339754e3e9eeb075596c4612a872259f63f57f52f86ff35c6cebbd81d"


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def samples():
    if digest(LABELS) != LABEL_HASH:
        raise ValueError("unexpected screen label digest")
    items = {}
    for line in LABELS.read_text(encoding="utf-8").splitlines()[1:]:
        prose, ui, link, text = line.split("\t")
        for style, column in (("prose", prose), ("ui", ui), ("link", link)):
            if column == "-":
                continue
            for seed in map(int, column.split(",")):
                if seed in items:
                    raise ValueError(f"duplicate sample seed: {seed}")
                items[seed] = (seed, style, text)
    ordered = sorted(items.values())
    return [row for row in ordered if row[0] < 10000], [row for row in ordered if row[0] >= 10000]


def prepare(base):
    replay = [base / name for name in (base / "lines.txt").read_text().splitlines()]
    if len(replay) != 2792 or not all(p.is_file() for p in replay):
        raise ValueError("expected the 2,792 rendered Latin base samples")
    first, second = samples()
    encode(first, Path("lines"))
    encode(second, Path("add"))

    initial = [Path(f"lines/{seed:05d}.lstmf") for seed, _, _ in first] + replay
    random.Random(72668).shuffle(initial)
    rng = random.Random(6816)
    mixed = [Path(f"add/{seed:05d}.lstmf") for seed, _, _ in second]
    mixed.extend(Path(f"lines/{seed:05d}.lstmf") for seed, style, _ in first
                 if style == "ui" or rng.random() < .26)
    mixed.extend(replay)
    rng.shuffle(mixed)
    for name, rows in [("train.list", initial), ("extra.list", mixed)]:
        Path(name).write_text("".join(f"{p}\n" for p in rows), encoding="utf-8")
        print(f"{name}: {len(rows)} samples", flush=True)


def export(checkpoint, data, output):
    subprocess.run(["lstmtraining", "--stop_training", "--convert_to_int",
                    "--continue_from", checkpoint, "--traineddata", data,
                    "--model_output", output], check=True)
    print(f"{digest(output)}  {output}", flush=True)


def train(source, data, listfile, output, steps, rate):
    # A new basename starts the next stage with a fresh iteration counter.
    with tempfile.TemporaryDirectory(dir=".") as tmp:
        prefix = Path(tmp) / "fit"
        command = ["lstmtraining", "--model_output", prefix, "--max_iterations", str(steps),
                   "--traineddata", data, "--train_listfile", listfile, "--learning_rate", rate,
                   "--reset_learning_rate=true", "--continue_from", source, "--max_image_MB", "230"]
        with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              text=True) as process:
            for line in process.stdout:
                print(line, end="", flush=True)
                # Keep the full training state. Per-improvement snapshots can consume gigabytes.
                if "wrote best model:" in line:
                    for snapshot in Path(tmp).glob("fit_*.checkpoint"):
                        snapshot.unlink()
            if process.wait():
                raise subprocess.CalledProcessError(process.returncode, command)
        (Path(tmp) / "fit_checkpoint").replace(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", type=Path, required=True, help="train.py work directory")
    parser.add_argument("--work", type=Path, required=True, help="new output directory")
    parser.add_argument("--iterations", type=int, default=11000, help="second-stage steps")
    args = parser.parse_args()
    if args.iterations < 1:
        parser.error("iterations must be positive")
    base = args.base.resolve(strict=True)
    args.work.mkdir(parents=True, exist_ok=False)
    os.chdir(args.work)
    os.environ["OMP_THREAD_LIMIT"] = "1"
    data = base / "lunar/lunar.traineddata"
    source = next(base.glob("mixedlong_*_16600.checkpoint"), base / "mixedlong_checkpoint")
    reference = Path("base.traineddata")
    export(source, data, reference)
    if digest(reference) != BASE_HASH:
        parser.error("expected the 16,600-step Latin checkpoint from training/train.py")
    prepare(base)
    first, second = Path("screen_checkpoint"), Path("contrast_checkpoint")
    train(source, data, "train.list", first, 8500, "0.000075")
    export(first, data, Path("screen.traineddata"))
    train(first, data, "extra.list", second, args.iterations, "0.00005")
    export(second, data, Path("lunar.traineddata"))


if __name__ == "__main__":
    main()
