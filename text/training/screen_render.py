"""Rasterize line samples with the same Cairo and resampling paths as desktop text."""
import ctypes as ct
import itertools
import math
import random

from PIL import Image, ImageOps

PROSE_FONTS = (
    "Liberation Sans", "Liberation Sans", "Liberation Sans", "Liberation Sans",
    "Adwaita Sans", "Adwaita Sans", "DejaVu Sans", "DejaVu Sans", "Noto Sans",
    "Noto Sans", "Liberation Serif", "Noto Serif", "DejaVu Serif", "Cantarell",
    "Liberation Mono", "Adwaita Mono",
)
UI_FONTS = (
    "DejaVu Sans", "DejaVu Sans", "DejaVu Sans", "Liberation Sans", "Noto Sans",
    "Noto Serif", "Adwaita Sans", "Liberation Mono", "Adwaita Mono", "DejaVu Sans Condensed",
)
LINK_FONTS = (
    "Liberation Sans", "Liberation Sans", "Liberation Sans", "Adwaita Sans",
    "Adwaita Sans", "Noto Sans", "Noto Sans", "DejaVu Sans", "DejaVu Sans",
    "Cantarell", "Liberation Serif", "Noto Serif", "DejaVu Serif", "Adwaita Mono",
    "Liberation Mono",
)


def bind(library, prefix, signatures):
    lib = ct.CDLL(library)
    for name, result, *args in signatures:
        function = getattr(lib, prefix + name)
        function.restype, function.argtypes = result, args
    return lib


P, I, D, S = ct.c_void_p, ct.c_int, ct.c_double, ct.c_char_p
cairo = bind("libcairo.so.2", "cairo_", [
    ("image_surface_create", P, I, I, I),
    ("image_surface_get_data", P, P),
    ("create", P, P),
    ("set_source_rgb", None, P, D, D, D),
    ("paint", None, P),
    ("select_font_face", None, P, S, I, I),
    ("set_font_size", None, P, D),
    ("move_to", None, P, D, D),
    ("text_extents", None, P, S, P),
    ("show_text", None, P, S),
    ("destroy", None, P),
    ("surface_flush", None, P),
    ("surface_destroy", None, P),
])
tess = bind("libtesseract.so", "TessBaseAPI", [
    ("Create", P),
    ("Init4", I, P, S, S, I, ct.POINTER(S), I, P, P, ct.c_size_t, I),
    ("SetPageSegMode", None, P, I),
    ("SetOutputName", None, P, S),
    ("SetInputName", None, P, S),
    ("ProcessPages", I, P, S, S, I, P),
    ("Clear", None, P),
    ("Delete", None, P),
])


def raster(text, font, bold, italic, px, bg, fg, rng):
    width, height = math.ceil((len(text) + 4) * px), math.ceil(2.5 * px)
    surface = cairo.cairo_image_surface_create(1, width, height)
    ctx = cairo.cairo_create(surface)
    try:
        cairo.cairo_set_source_rgb(ctx, bg, bg, bg)
        cairo.cairo_paint(ctx)
        cairo.cairo_set_source_rgb(ctx, fg, fg, fg)
        cairo.cairo_select_font_face(ctx, font.encode(), italic, bold)
        cairo.cairo_set_font_size(ctx, px)
        extents = (D * 6)()
        cairo.cairo_text_extents(ctx, text.encode(), ct.byref(extents))
        if extents[2] + px >= width:
            raise ValueError(f"line too wide: {text}")
        cairo.cairo_move_to(ctx, px * .7 + rng.random(), px * 1.5 + rng.random())
        cairo.cairo_show_text(ctx, text.encode())
        cairo.cairo_surface_flush(surface)
        data = ct.string_at(cairo.cairo_image_surface_get_data(surface), width * height * 4)
    finally:
        cairo.cairo_destroy(ctx)
        cairo.cairo_surface_destroy(surface)
    image = Image.frombytes("RGB", (width, height), data, "raw", "BGRX").convert("L")
    return ImageOps.invert(image) if fg > bg else image


def contrast(image, text, px, rng):
    # Place an intensity change in a word gap, like an inline hyperlink.
    occupied = image.point([255 if i < 246 else 0 for i in range(256)]).getprojection()[0]
    gaps = []
    start = 0
    for filled, run in itertools.groupby(occupied):
        end = start + len(list(run))
        if not filled and 0 < start < end < image.width:
            gaps.append((end - start, (end + start) // 2))
        start = end
    gaps.sort(reverse=True)
    splits = sorted(x for width, x in gaps[:len(text.split()) - 1] if width >= max(2, px * .13))
    left, right = 0, image.width
    if splits and rng.random() < .8:
        boundary = rng.choice(splits)
        if rng.random() < .5:
            left = boundary
        else:
            right = boundary

    bg = rng.randint(210, 255)
    ink = rng.randint(0, 55)
    accent = rng.randint(90, min(156, bg - 82))

    def lut(color):
        return [round((bg - color) * v / 255 + color) for v in range(256)]

    section = image.crop((left, 0, right, image.height)).point(lut(accent))
    result = image.point(lut(ink))
    result.paste(section, (left, 0))
    return result


def render(seed, style, text):
    rng = random.Random((475983 if style == "link" else 325667) + seed)
    if style == "link":
        font = rng.choice(LINK_FONTS)
        size = rng.choice([13, 14, 15, 16, 16, 17, 18, 18, 19, 20, 22, 24])
        dpr = rng.choice([1., 1.25, 1.25, 1.5, 1.75, 2.])
        factor = rng.choice([1, 2, 2, 2, 3, 3])
        bold, italic = rng.random() < .11, False
    elif style == "prose":
        font = rng.choice(PROSE_FONTS)
        size = rng.choice([13, 14, 15, 16, 16, 17, 18, 19, 20, 21, 22, 24])
        dpr = rng.choice([1., 1.25, 1.25, 1.25, 1.5, 1.75, 2.])
        factor = rng.choice([1, 2, 2, 2, 3, 3])
        bold, italic = rng.random() < .19, rng.random() < .05
    else:
        font = rng.choice(UI_FONTS)
        size = rng.choice([14, 15, 16, 18, 21, 24, 28, 30, 32, 34, 38])
        dpr = rng.choice([1., 1., 1., 1.25, 1.5])
        factor = 1 if size > 18 else rng.choice([1, 1, 2])
        bold, italic = rng.random() < .12, False

    if style == "link":
        image = raster(text, font, bold, italic, size * dpr, 1., 0., rng)
        image = contrast(image, text, size * dpr, rng)
    else:
        fg, bg = rng.uniform(0., .27), rng.uniform(.86, 1.)
        if rng.random() < .25:
            bg, fg = fg, bg
        image = raster(text, font, bold, italic, size * dpr, bg, fg, rng)

    # Glim rescales a display to logical pixels, then magnifies text lines.
    if dpr != 1:
        image = image.resize(tuple(round(v / dpr) for v in image.size), Image.Resampling.BILINEAR)
    if factor > 1:
        image = image.resize(tuple(v * factor for v in image.size), Image.Resampling.BILINEAR)
    low, high = image.getextrema()
    if high - low < 70:
        raise ValueError(f"unusable contrast for seed {seed}")
    rect = image.point([255 if v < high - 6 else 0 for v in range(256)]).getbbox()
    return ImageOps.expand(image.crop(rect), border=max(6, 3 * factor), fill=high)


def encode(samples, folder):
    # Reuse the encoder rather than launching the Tesseract CLI once per line.
    folder.mkdir()
    api = tess.TessBaseAPICreate()
    try:
        config = (S * 1)(b"lstm.train")
        if tess.TessBaseAPIInit4(api, None, b"eng", 3, config, 1, None, None, 0, 0):
            raise RuntimeError("Tesseract needs its lstm.train config and English CLI data")
        tess.TessBaseAPISetPageSegMode(api, 7)
        for seed, style, text in samples:
            image = render(seed, style, text)
            w, h = image.size
            prefix = folder / f"{seed:05d}"
            png, box = prefix.with_suffix(".png"), prefix.with_suffix(".box")
            image.save(png, compress_level=2)
            box.write_text("".join(f"{c} 0 0 {w} {h} 0\n" for c in text + "\t"), encoding="utf-8")
            tess.TessBaseAPISetInputName(api, bytes(png))
            tess.TessBaseAPISetOutputName(api, bytes(prefix))
            ok = tess.TessBaseAPIProcessPages(api, bytes(png), None, 0, None)
            tess.TessBaseAPIClear(api)
            if not ok or not prefix.with_suffix(".lstmf").is_file():
                raise RuntimeError(f"could not encode seed {seed}: {text}")
            png.unlink()
            box.unlink()
    finally:
        tess.TessBaseAPIDelete(api)
