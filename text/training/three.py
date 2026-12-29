"""Extend the float Latin model with Greek and Cyrillic in a single LSTM."""
import argparse
import gzip
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile

from screen_render import encode

HERE = Path(__file__).resolve().parent
LABELS = HERE / "three-lines.tsv.gz"
MANIFEST = HERE / "three.json"
ALPHABETS = {
    "Greek": "αβγδεζηθικλμνξοπρστυφχψωςάέήίόύώϊϋΑΒΓΔΕΖΗΘΙΚΛΜΝΞΟΠΡΣΤΥΦΧΨΩΣΆΈΉΊΌΎΏΪΫΐΰ",
    "Cyrillic": "абвгґдеёєжзиіїйклмнопрстуфхцчшщъыьэюяАБВГҐДЕЁЄЖЗИІЇЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯ",
}


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def verify(actual, expected, name):
    if actual != expected:
        raise ValueError(f"{name}: expected {expected}, got {actual}")


def run(*args):
    subprocess.run(args, check=True)


def export(checkpoint, data, output, integer=True):
    args = ["lstmtraining", "--stop_training", "--continue_from", checkpoint,
            "--traineddata", data, "--model_output", output]
    if integer:
        args.append("--convert_to_int")
    run(*args)
    print(f"{digest(output)}  {output}", flush=True)


def metadata(base, screen, manifest):
    data = base / "lunar/lunar.traineddata"
    checkpoint = screen / "contrast_checkpoint"
    export(checkpoint, data, "latin.traineddata", integer=False)
    verify(digest("latin.traineddata"), manifest["latin_float"], "Latin source model")
    run("combine_tessdata", "-e", "latin.traineddata", "latin.lstm", "latin.lstm-unicharset")
    for file in ("Latin.unicharset", "Latin.xheights", "radical-stroke.txt"):
        Path(file).symlink_to((base / file).resolve(strict=True))
    sets = []
    for name, alphabet in ALPHABETS.items():
        source, result = Path(name + ".txt"), Path(name + ".unicharset")
        source.write_text(alphabet + "\n", encoding="utf-8")
        run("unicharset_extractor", "--output_unicharset", result, source)
        sets.append(result)
    run("merge_unicharsets", "latin.lstm-unicharset", *sets, "merged")
    run("combine_lang_model", "--input_unicharset", "merged", "--script_dir", ".",
        "--output_dir", ".", "--lang", "joined", "--version_str", "lunar-three-local")
    data = Path("joined/joined.traineddata")
    verify(digest(data), manifest["metadata"], "expanded character set")
    return data


def prepare(base, screen, manifest):
    verify(digest(LABELS), manifest["labels"], LABELS.name)
    roots = {"base": base / "lines", "screen": screen / "lines", "contrast": screen / "add",
             "lines": Path("lines"), "natural": Path("natural")}
    generated = {"lines": [], "natural": []}
    lists = {"train.list": {}, "natural.list": {}}
    with gzip.open(LABELS, "rt", encoding="utf-8") as file:
        next(file)
        for line in file:
            group, seed, first, second, style, text = line.rstrip("\n").split("\t")
            if not seed.isdecimal():
                raise ValueError(f"invalid seed: {seed}")
            source = roots[group] / (seed + ".lstmf")
            if group in generated:
                generated[group].append((int(seed), style, text))
            for key, order in (("train.list", first), ("natural.list", second)):
                if order:
                    lists[key][int(order)] = source
    for group, samples in generated.items():
        encode(samples, roots[group])
    checksums = {}
    for filename, items in lists.items():
        count, expected = manifest[filename]
        verify(len(items), count, filename)
        paths = [items[i] for i in range(count)]
        combined = hashlib.sha256()
        for path in paths:
            if path not in checksums:
                checksums[path] = bytes.fromhex(digest(path))
            combined.update(checksums[path])
        verify(combined.hexdigest(), expected, filename)
        Path(filename).write_text("".join(f"{path}\n" for path in paths), encoding="utf-8")
        print(f"{filename}: verified {len(paths)} samples in order", flush=True)


def train(source, data, listfile, steps, rate, checkpoint, remap=False):
    # A new model basename resets Tesseract's iteration counter for each stage.
    with tempfile.TemporaryDirectory(dir=".") as folder:
        prefix = Path(folder) / "three"
        command = ["lstmtraining", "--model_output", prefix, "--max_iterations", str(steps),
                   "--traineddata", data, "--train_listfile", listfile, "--learning_rate", rate,
                   "--reset_learning_rate=true", "--continue_from", source, "--max_image_MB", "320"]
        if remap:
            command += ["--old_traineddata", "latin.traineddata"]
        with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              text=True) as process:
            for line in process.stdout:
                print(line, end="", flush=True)
                if "wrote best model:" in line:
                    for old in Path(folder).glob("three_*.checkpoint"):
                        old.unlink()
            if process.wait():
                raise subprocess.CalledProcessError(process.returncode, command)
        (Path(folder) / "three_checkpoint").replace(checkpoint)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", type=Path, required=True, help="work directory from train.py")
    parser.add_argument("--screen", type=Path, required=True, help="work directory from refine.py")
    parser.add_argument("--work", type=Path, required=True, help="new scratch directory")
    parser.add_argument("--verify-only", action="store_true", help="re-render and check inputs, skip training")
    args = parser.parse_args()
    manifest = json.loads(MANIFEST.read_text(encoding="utf-8"))
    base = args.base.resolve(strict=True)
    screen = args.screen.resolve(strict=True)
    args.work.mkdir(parents=True)
    os.chdir(args.work)
    os.environ["OMP_THREAD_LIMIT"] = "1"

    data = metadata(base, screen, manifest)
    prepare(base, screen, manifest)
    if args.verify_only:
        return
    first = Path("scripts_checkpoint")
    train("latin.lstm", data, "train.list", manifest["steps"], "0.00015", first, remap=True)
    selected = first
    if manifest["refine_steps"]:
        selected = Path("balanced_checkpoint")
        train(first, data, "natural.list", manifest["refine_steps"], "0.000055", selected)
    export(selected, data, "lunar.traineddata")
    verify(digest("lunar.traineddata"), manifest["model"], "INT8 recognizer")


if __name__ == "__main__":
    main()
