"""Synthetic fixtures; no desktop, model downloads or sample files required."""
import argparse
import ctypes as ct
import json
import math
import os
from pathlib import Path
import statistics
import subprocess
import tempfile
import time


MIXED_SCRIPT_LINES = ["Open файл και κείμενο", "Москва, Київ, Αθήνα"]


def bindings():
    lib = ct.CDLL("libcairo.so.2")
    ptr, num, integer, string = ct.c_void_p, ct.c_double, ct.c_int, ct.c_char_p
    for name, result, *args in [
        ("image_surface_create", ptr, integer, integer, integer),
        ("pdf_surface_create", ptr, string, num, num),
        ("create", ptr, ptr),
        ("set_source_rgb", None, ptr, num, num, num),
        ("paint", None, ptr),
        ("select_font_face", None, ptr, string, integer, integer),
        ("set_font_size", None, ptr, num),
        ("move_to", None, ptr, num, num),
        ("show_text", None, ptr, string),
        ("show_page", None, ptr),
        ("set_source_surface", None, ptr, ptr, num, num),
        ("surface_write_to_png", integer, ptr, string),
        ("surface_status", integer, ptr),
        ("surface_finish", None, ptr),
        ("destroy", None, ptr),
        ("surface_destroy", None, ptr),
    ]:
        function = getattr(lib, "cairo_" + name)
        function.restype, function.argtypes = result, args
    return lib


c = bindings()


def fixture(file, lines, size=32, dark=False, pdf=None, font="DejaVu Sans", transparent=False):
    width, height = 26 * size, (len(lines) + 1) * size * 2
    surface = c.cairo_image_surface_create(0 if transparent else 1, width, height)
    ctx = c.cairo_create(surface)
    bg = 0.15 if dark else 0.99
    if transparent:
        bg = 0.0 if dark else 1.0
    else:
        c.cairo_set_source_rgb(ctx, bg, bg, bg)
        c.cairo_paint(ctx)
    c.cairo_set_source_rgb(ctx, 1 - bg, 1 - bg, 1 - bg)
    c.cairo_select_font_face(ctx, font.encode(), 0, 0)
    c.cairo_set_font_size(ctx, size)
    for i, line in enumerate(lines, 1):
        c.cairo_move_to(ctx, size, size * 2 * i)
        c.cairo_show_text(ctx, line.encode())
    c.cairo_destroy(ctx)
    assert c.cairo_surface_write_to_png(surface, bytes(file)) == 0
    if pdf:
        doc = c.cairo_pdf_surface_create(bytes(pdf), width, height)
        ctx = c.cairo_create(doc)
        c.cairo_select_font_face(ctx, b"DejaVu Sans", 0, 0)
        c.cairo_set_font_size(ctx, size)
        c.cairo_move_to(ctx, size, size * 2)
        c.cairo_show_text(ctx, "Lunar Đà Nẵng".encode())
        c.cairo_show_page(ctx)
        c.cairo_set_source_surface(ctx, surface, 0, 0)
        c.cairo_paint(ctx)
        c.cairo_show_page(ctx)
        c.cairo_destroy(ctx)
        c.cairo_surface_finish(doc)
        assert c.cairo_surface_status(doc) == 0
        c.cairo_surface_destroy(doc)
    c.cairo_surface_destroy(surface)
    return width, height


def extract(*argv, data=None, error=False, env=None):
    proc = subprocess.run([args.binary, *argv], input=data, capture_output=True, timeout=20, env=env)
    if error:
        assert proc.returncode > 0 and proc.stderr, (argv, proc)
        return
    assert proc.returncode == 0, (argv, proc.stderr.decode(errors="replace"))
    return json.loads(proc.stdout) if "--json" in argv else proc.stdout.decode()


def packaged_reader(tmp, img, usual):
    """A package manager puts llama-mtmd-cli on the command path, next to nothing of ours."""
    programs, models = tmp / "programs", tmp / "home/lunar-text/models/glm-ocr"
    programs.mkdir()
    models.mkdir(parents=True)
    program = programs / "llama-mtmd-cli"
    program.write_text("#!/bin/sh\necho 日本語 from the command path\n", encoding="utf-8")
    program.chmod(0o755)
    env = os.environ | {"XDG_DATA_HOME": str(tmp / "home")}
    found = env | {"PATH": f"{programs}:{env['PATH']}"}
    assert extract(img, env=found).strip() == usual, "used the reader without its models"
    for name in ("GLM-OCR-Q8_0.gguf", "mmproj-GLM-OCR-Q8_0.gguf"):
        (models / name).touch()
    assert extract(img, env=found).strip() == "日本語 from the command path"
    assert extract(img, env=env | {"PATH": "/nowhere"}).strip() == usual


def smoke(tmp):
    text = tmp / "-Tiếng Việt.txt"
    text.write_text("日本語\nTiếng Việt\nالعربية\n", encoding="utf-8")
    missing = ["--model", tmp / "absent.traineddata"]
    assert extract(text, *missing) == text.read_text(encoding="utf-8")
    img, dark, pdf = tmp / "mixed.png", tmp / "dark.png", tmp / "mixed.pdf"
    lines = ["Lunar photo album", "Đà Nẵng, Việt Nam"]
    expected = "\n".join(lines)
    size = fixture(img, lines, pdf=pdf)
    fixture(dark, ["English và Tiếng Việt"], dark=True)
    doc = extract(img, "--json")
    page, = doc["pages"]
    assert doc["source"] == "ocr" and doc["text"] == expected, doc
    assert (page["width"], page["height"]) == size
    events = [json.loads(row) for row in extract(img, "--live", data=b"12,80,520,80\n").splitlines()]
    layout, *results, done = events
    assert (layout["width"], layout["height"]) == size and len(layout["lines"]) == 2
    assert done == {"done": True}
    words = {result["line"]: result["words"] for result in results}
    assert [" ".join(word["text"] for word in words[i]) for i in range(2)] == lines
    assert words[0][0]["y"] < 80 <= words[1][0]["y"]
    assert len(page["words"]) == 7
    packaged_reader(tmp, img, expected)
    for word in page["words"]:
        assert 0 <= word["confidence"] <= 100
        assert 0 < word["width"] <= size[0] - word["x"]
        assert 0 < word["height"] <= size[1] - word["y"]
    assert extract("-", data=dark.read_bytes()).strip() == "English và Tiếng Việt"
    scripts = tmp / "mixed-scripts.png"
    fixture(scripts, MIXED_SCRIPT_LINES)
    recognized = extract(scripts).splitlines()
    assert recognized == MIXED_SCRIPT_LINES, recognized
    sparse = tmp / "screen.png"
    fixture(sparse, [lines[0], "", "", "            " + lines[1], "", "", "Settings"],
            size=40, dark=True)
    assert extract(sparse).splitlines() == [*lines, "Settings"]
    alpha = tmp / "transparent.png"
    for white_text in [False, True]:
        fixture(alpha, ["White and black text"], size=30, dark=white_text, transparent=True)
        assert extract(alpha).strip() == "White and black text"
    area = extract(img, "--region", "12,80,520,80", "--json")["pages"][0]
    assert area["text"] == lines[1] and area["words"][0]["y"] >= 80, area
    assert area["width"] == size[0] and area["height"] == size[1]
    native = extract(pdf, "--page", "1", *missing, "--json")["pages"][0]
    assert native["source"] == "pdf" and native["text"] == "Lunar Đà Nẵng", native
    first, scan = extract(pdf, "--json")["pages"]
    assert first == native and scan["source"] == "ocr" and scan["text"] == expected, scan
    assert scan["page"] == 2 and scan["width"] == size[0]
    assert abs(scan["words"][0]["x"] - page["words"][0]["x"]) < 3
    assert extract(pdf, "--page", "2").strip() == expected
    backing = tmp / "document"
    pdf.rename(backing)
    pdf.symlink_to(backing)
    assert extract(pdf, "--page", "1", *missing).strip() == native["text"]
    srt = tmp / "movie.srt"
    srt.write_text("1\n00:00:00,100 --> 00:00:00,900\n日本語\nTiếng Việt\n\n", encoding="utf-8")
    doc = extract(srt, *missing, "--json")
    assert doc["cues"] == [{"start_ms": 100, "end_ms": 900, "text": "日本語\nTiếng Việt"}]
    utf16 = tmp / "utf16.srt"
    utf16.write_text(srt.read_text(encoding="utf-8"), encoding="utf-16")
    assert extract(utf16, *missing, "--json") == doc
    vtt = tmp / "movie.vtt"
    vtt.write_text("WEBVTT\n\n00:00.100 --> 00:00.900\n日本語\nTiếng Việt\n", encoding="utf-8")
    assert extract(vtt, *missing, "--json") == doc
    movie = tmp / "movie.mkv"
    subprocess.run(["ffmpeg", "-nostdin", "-loglevel", "error", "-loop", "1", "-framerate",
                    "5", "-i", img, "-i", srt, "-t", "1", "-c:v", "ffv1", "-threads", "1",
                    "-c:s", "srt", movie], check=True, timeout=20)
    assert extract(movie, *missing, "--json") == doc
    frame = extract(movie, "--at", "0.4", "--json")
    assert frame["source"] == "frame" and frame["text"] == expected, frame
    for invalid in [
        [img, *missing], [img, "--page", "2"], [img, "--region", "65530,0,100,10"],
        [movie, "--at", "nan"], [pdf, "--page", "0"], [pdf, "--page", "3"],
        [tmp], [text, "--at", "0"], [movie, "--at", "90"],
    ]:
        extract(*invalid, error=True)
    extract("-", data=b"not an encoded image", error=True)
    print("OK: Latin/Greek/Cyrillic OCR, live selection, packaged reader, stdin, region, native text,"
          " PDF text and scans, SRT, WebVTT, embedded captions, video frame, invalid inputs")


def edit_distance(s, t):
    row = list(range(len(s) + 1))
    for i, a in enumerate(t):
        next_row = [i + 1]
        for j, b in enumerate(s):
            next_row.append(min(row[j] + (a != b), 1 + row[j + 1], 1 + next_row[-1]))
        row = next_row
    return row[-1]


def benchmark(tmp):
    held_out = [
        "Look for the camera under the tree.",
        "Bình minh trên đỉnh núi",
        "Đà Nẵng, Việt Nam",
        "Enable motion blur",
        "Bản xem trước 1920 × 1080",
        "Lunar gửi ảnh của bạn",
        "Thành phố Hồ Chí Minh",
        "Tăng âm lượng 120%",
        "Cấu hình độ phân giải",
        "Text & numbers: 42/60 FPS",
        "Lịch sử bệnh đột quỵ",
        "Quảng trường Nhà hát",
        "Schönes Wochenende!",
        "Éléphant blanc",
        "Không khí buổi sớm",
        "Color Profile: Display P3",
    ]
    extended = [
        "La fenêtre est déjà fermée.",
        "L'été à Noël",
        "¿Qué canción escucháis?",
        "Crianças também usam o botão.",
        "Die größte Tür im Gebäude",
        "Lunedì fino a giovedì",
        "Skriv en fråga här.",
        "Blåbær og grønne æbler",
        "Přepnout mezi okny",
        "Nový súbor sa nepodarilo nájsť",
        "Zmień rozmiar zdjęcia",
        "Połącz się z urządzeniem",
        "Képernyő és háttér",
        "Gün ışığı ve rüzgâr",
        "Selectați o altă aplicație",
        "Uključite uređaj",
    ]
    scripts = [
        *MIXED_SCRIPT_LINES,
        "Доступ открыт",
        "Галерея моих фото",
        "Синий экран",
        "Новый документ",
        "Видео сохранено",
        "Обзор за неделю",
        "Открыть список",
        "День народження",
        "Пошук у мережі",
        "Αύριο έχει ζέστη",
        "Μουσική και εικόνες",
        "Γράψτε το όνομά σας",
        "Χρήσιμες οδηγίες",
        "Αποθήκευση αρχείων",
    ]
    img = tmp / "bench.png"
    for group, sample, size in [
        *[("primary", held_out, px) for px in (14, 24, 36)],
        ("extended", extended, 24),
        ("Cyrillic/Greek", scripts, 24),
    ]:
        fixture(img, sample, size, font=args.font)
        expected = "\n".join(sample)
        actual = extract(img).strip()
        errors = edit_distance(expected, actual)
        lines = actual.splitlines()
        exact = sum(a == b for a, b in zip(sample, lines))
        print(f"{group} {size}px: CER {errors}/{len(expected)} = {errors / len(expected):.2%}, "
              f"{exact}/{len(sample)} lines exact")
        for i, line in enumerate(sample):
            if i >= len(lines) or line != lines[i]:
                print(f"  {line!r} -> {lines[i:i+1]}")
    for number in (1, 4, 16):
        width, height = fixture(img, held_out[:number], 24, font=args.font)
        times = []
        for _ in range(args.runs):
            start = time.perf_counter()
            extract(img)
            times.append(1000 * (time.perf_counter() - start))
        p95 = sorted(times)[math.ceil(0.95 * len(times)) - 1]
        print(f"{number} line{'s' if number != 1 else ''}, {width}x{height}, {len(times)} processes: "
              f"median {statistics.median(times):.1f} ms, p95 {p95:.1f} ms")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("--benchmark", action="store_true")
    parser.add_argument("--font", default="DejaVu Sans", help="Benchmark font")
    parser.add_argument("--runs", type=int, default=20)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="lunar text ") as root:
        os.environ["XDG_DATA_HOME"] = str(Path(root) / "data")
        if args.benchmark:
            benchmark(Path(root))
        else:
            smoke(Path(root))
