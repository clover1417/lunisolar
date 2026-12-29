"""Build a compact single Tesseract 5 recognizer from the float vie release."""
import argparse
import concurrent.futures
import hashlib
import os
from pathlib import Path
import random
import subprocess
import unicodedata
import urllib.request

from PIL import Image, ImageDraw, ImageFont, ImageOps, ImageStat

ROOT = Path(__file__).resolve().parent
DATA = {
    "best.traineddata": ("tessdata_best/main/vie.traineddata",
                         "b6b49293d95d0b6dbd8780174627e82c75be957b6f4ed9862155540d6b00bb45"),
    "Latin.unicharset": ("langdata_lstm/main/Latin.unicharset",
                         "2c5344876ec1edfc3187530949c76b93aab97c6031fa94a48bf85f40a3c7e128"),
    "Latin.xheights": ("langdata_lstm/main/Latin.xheights",
                       "eba2839d153adb38ae35fdf4e0cec9acb6bf9557f4fb097573dde1d8f573ef01"),
    "Cyrillic.unicharset": ("langdata_lstm/main/Cyrillic.unicharset",
                            "75804950557227223e142862d8006df66d61d248ceacf46d4669641516b26876"),
    "Cyrillic.xheights": ("langdata_lstm/main/Cyrillic.xheights",
                          "333fa0c776019742b8103447f812a1eb706e7721594f5e521473f5f4b26c7309"),
    "Greek.unicharset": ("langdata_lstm/main/Greek.unicharset",
                         "c491485b52424626035c76ca27e5fd4824367f03577c386020618ee8ad8aa842"),
    "Greek.xheights": ("langdata_lstm/main/Greek.xheights",
                       "b4cc2b96e30594c0ce0bbe3a540907494d8768b1d7e5b2a3df29495bbbd9113e"),
    "radical-stroke.txt": ("langdata_lstm/main/radical-stroke.txt",
                           "9b441331169924e640233ae3abff9b4ac7019e33978a074c9d322f89afab1b89"),
}
FONTS = [
    "Noto Sans", "Noto Sans:style=Bold", "DejaVu Sans", "DejaVu Serif",
    "Liberation Sans", "Liberation Serif", "JetBrains Mono", "Noto Sans Mono",
]


def run(*cmd):
    subprocess.run(cmd, check=True)


def fetch_inputs():
    for name, (url, checksum) in DATA.items():
        file = Path(name)
        if not file.exists():
            with urllib.request.urlopen("https://raw.githubusercontent.com/tesseract-ocr/" + url, timeout=60) as response:
                file.write_bytes(response.read())
        if hashlib.sha256(file.read_bytes()).hexdigest() != checksum:
            raise ValueError(f"Unexpected contents: {file}")


def example(args):
    n, text, source = args
    if isinstance(source, Path):
        with Image.open(source) as original:
            rgba = original.convert("RGBA")
            background = Image.new("RGBA", rgba.size, "white")
            im = Image.alpha_composite(background, rgba).convert("L")
        if ImageStat.Stat(im).mean[0] < 127.5:
            im = ImageOps.invert(im)
        im = ImageOps.expand(im, border=12, fill=255)
    else:
        rng = random.Random(n)
        font = ImageFont.truetype(source, rng.randint(22, 44))
        l, t, r, b = font.getbbox(text)
        im = Image.new("L", (r - l + 32, b - t + 28), rng.randint(210, 255))
        ImageDraw.Draw(im).text((16 - l, 14 - t), text, font=font, fill=rng.randint(0, 40))
    w, h = im.size
    base = f"lines/{n:04d}"
    im.save(base + ".png")
    Path(base + ".box").write_text(
        "".join(f"{c} 0 0 {w} {h} 0\n" for c in text + "\t"), encoding="utf-8"
    )
    run("tesseract", base + ".png", base, "--psm", "7", "lstm.train")
    return base + ".lstmf"


def ground_truth(folder):
    for label in sorted(folder.glob("*.gt.txt")):
        image = label.with_name(label.name.removesuffix(".gt.txt") + ".png")
        text = unicodedata.normalize("NFC", label.read_text(encoding="utf-8-sig").strip())
        if not image.is_file() or len(text.splitlines()) != 1 or "\t" in text:
            raise ValueError(f"{label}: need one line of text and the matching PNG")
        yield text, image.resolve()


def main():
    arg = argparse.ArgumentParser(description=__doc__)
    arg.add_argument("--work", type=Path, required=True)
    arg.add_argument("--iterations", type=int, default=19600, help="Total training steps")
    arg.add_argument("--learning-rate", type=float, default=0.0001)
    arg.add_argument("--corpus", type=Path, default=ROOT / "corpus.txt")
    arg.add_argument("--samples", type=Path, help="Directory of line.png and line.gt.txt pairs")
    args = arg.parse_args()
    if args.iterations < 1:
        arg.error("--iterations must be positive")
    if not 0 < args.learning_rate < 1:
        arg.error("--learning-rate must be between 0 and 1")
    raw = args.corpus.read_text(encoding="utf-8-sig")
    text = [unicodedata.normalize("NFC", line.strip()) for line in raw.splitlines() if line.strip()]
    if not text or any("\t" in line for line in text):
        arg.error("expected nonempty text lines without tabs")
    samples = list(ground_truth(args.samples)) if args.samples else []
    if args.samples and not samples:
        arg.error("no *.gt.txt labels in --samples directory")
    args.work.mkdir(parents=True, exist_ok=True)
    os.chdir(args.work)
    if any(f.name not in DATA for f in Path(".").iterdir()):
        arg.error("use a new work directory to avoid reusing a previous checkpoint")
    os.environ["OMP_THREAD_LIMIT"] = "1"
    fetch_inputs()
    run("combine_tessdata", "-e", "best.traineddata", "best.lstm", "best.lstm-unicharset")
    labels = text + [label for label, _ in samples]
    Path("corpus.txt").write_text("\n".join(labels) + "\n", encoding="utf-8")
    run("unicharset_extractor", "--output_unicharset", "extension", "corpus.txt")
    run("merge_unicharsets", "best.lstm-unicharset", "extension", "merged")
    run("combine_lang_model", "--input_unicharset", "merged", "--script_dir", ".",
        "--output_dir", ".", "--lang", "lunar", "--version_str", "lunar-1")
    fonts = [subprocess.check_output(["fc-match", "-f", "%{file}", f], text=True) for f in FONTS]
    lines = [(line, font) for font in fonts for line in text] + samples
    random.Random(23).shuffle(lines)
    Path("lines").mkdir(exist_ok=True)
    with concurrent.futures.ThreadPoolExecutor(max_workers=3) as workers:
        files = list(workers.map(example, [(i, *pair) for i, pair in enumerate(lines)]))
    Path("lines.txt").write_text("\n".join(files) + "\n", encoding="utf-8")
    model = "lunar/lunar.traineddata"
    common = ["--traineddata", model, "--train_listfile", "lines.txt",
              "--learning_rate", str(args.learning_rate), "--max_image_MB", "256"]
    run("lstmtraining", "--model_output", "mixed", "--continue_from", "best.lstm",
        "--old_traineddata", "best.traineddata", "--max_iterations",
        str(min(3000, args.iterations)), *common)
    checkpoint = "mixed_checkpoint"
    if args.iterations > 3000:
        # A new output basename restarts the step counter at zero.
        run("lstmtraining", "--model_output", "mixedlong", "--continue_from", checkpoint,
            "--max_iterations", str(args.iterations - 3000), *common)
        checkpoint = "mixedlong_checkpoint"
    run("lstmtraining", "--stop_training", "--convert_to_int", "--continue_from",
        checkpoint, "--traineddata", model, "--model_output", "lunar.traineddata")


if __name__ == "__main__":
    main()
