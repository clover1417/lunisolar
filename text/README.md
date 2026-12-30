# lunar text

The rust helper reads text offline. Native text, timed captions and searchable PDF pages skip OCR. A `Reader` opens a single local LSTM on its first image and reuses it on subsequent pages. There is no language-selection step, network request or background service.

## Build and verify

Run these commands from `text/`:

```sh
make
make test
make benchmark
make install PREFIX="$HOME/.local"
```

Build requirements: rust 1.88 or newer, cargo, a native linker, pkg-config, tesseract 5 and leptonica development files. The helper links their C APIs directly. Runtime OCR requires neither the `tesseract` executable nor a system language pack. The bundled model is included in the build; ordinary launches never fetch it.

| Input | Extraction |
| --- | --- |
| PNG, JPEG, TIFF, WebP and other images supported by the installed leptonica | Native image decoding and OCR of the first image or a selected rectangle |
| PDF | Poppler `pdftotext -tsv`; `pdftoppm` and OCR for pages with no text words. When available, `pdfimages -list` avoids enlarging full-page scans. |
| TXT, MD, CSV, TSV, LOG, SRT and WebVTT | rust parser, UTF-8 or UTF-16 with a byte order mark |
| ASS, SSA | FFmpeg subtitle decoder |
| MP4, MKV, WebM and other listed video containers | First subtitle stream when convertible to text, otherwise OCR of the first frame; `--at` and `--region` force frame extraction |
| HEIC, HEIF, AVIF, JXL, ICO | FFmpeg first image when the installed build has a decoder |

FFmpeg and poppler run as local subprocesses only for their inputs. The test suite uses python 3, libcairo.so.2, DejaVu Sans, poppler and ffmpeg with FFV1 support. It creates synthetic image, video, subtitle and PDF fixtures in a temporary directory. The image checks include a two-line Latin, Cyrillic and Greek fixture in 32 px DejaVu Sans. `make benchmark` measures character edit distance (including whitespace), exact lines, and fresh-process median and p95 latency over 20 runs per image size. It uses the launcher's OpenMP default of one thread unless overridden. These results describe rendered samples only. Photos, handwriting and other fonts can behave differently.

The three-script and earlier desktop Latin models were measured in 60 fresh processes each per image size on the same intel Core i7-12700H core, with one OpenMP thread, tesseract 5.5.6 and leptonica 1.87.0. Model order alternated after a warm-up pair. Times include startup and text output. One other core was running low-priority training during this comparison.

| Synthetic image | Three-script median / p95 | Desktop Latin median / p95 |
| --- | ---: | ---: |
| 624 x 96, one line | 81.2 / 98.4 ms | 80.2 / 90.7 ms |
| 624 x 240, four lines | 104.2 / 127.9 ms | 100.9 / 122.6 ms |
| 624 x 816, sixteen lines | 200.6 / 233.3 ms | 194.6 / 219.8 ms |

An earlier comparison used the same methodology with the desktop Latin and original Latin models:

| Synthetic image | Desktop Latin median / p95 | Original Latin median / p95 |
| --- | ---: | ---: |
| 624 x 96, one line | 71.2 / 88.9 ms | 72.2 / 79.5 ms |
| 624 x 240, four lines | 92.7 / 100.9 ms | 92.4 / 101.4 ms |
| 624 x 816, sixteen lines | 177.2 / 193.3 ms | 176.3 / 187.0 ms |

For comparison, the earlier 20-run benchmark on the original Latin model measured:

| Synthetic image | Fresh process median | p95 |
| --- | ---: | ---: |
| 624 x 96, one line | 109.9 ms | 130.9 ms |
| 624 x 240, four lines | 119.7 ms | 171.7 ms |
| 624 x 816, sixteen lines | 218.1 ms | 241.5 ms |

A separate test on the original Latin model repeatedly passed the same 832 x 192 two-line PNG to one retained rust `Reader`. The initial call took 89.4 ms. Its next 20 calls took 17.2 ms median and 19.8 ms p95.

## Command line

```sh
../build/bin/lunar-text photo.png
../build/bin/lunar-text --json --region 10,40,640,160 photo.png
../build/bin/lunar-text --json --page 2 notes.pdf
../build/bin/lunar-text --at 3.5 lecture.mkv
../build/bin/lunar-text --json captions.vtt
../build/bin/lunar-text --model /path/to/custom.traineddata - < selection.png
```

Plain output is UTF-8. Diagnostics go to stderr. JSON has `source`, `text`, `pages` and `cues`. A page contains `page` (one-based), `source`, `width`, `height`, `text` and `words`. Each word has `text`, `line`, `x`, `y`, `width`, `height`, and `confidence` (tesseract's 0 to 100 score or null for native text). Coordinates start at the original image's top left, even for a region. PDF coordinates use points on both OCR and native pages. Cues contain `start_ms`, `end_ms` and `text`. Directly extracted captions preserve inline formatting tags.

lunar and solar use `lunar-text --live photo.png` to select text in place. The first JSON line lists the detected rows with their positions and slopes. Each subsequent line identifies a row and its words, in completion order, followed by `{"done":true}`. While reading, send `x,y,width,height` lines on standard input to prioritize a region. Selection uses the local traineddata model for word coordinates. Providers and explicitly selected page-only models still work through the JSON or plain text fallback.

Image streams and decoded frame data have a 128 MiB input limit. Image headers must describe at most 64 million pixels; selected regions are limited to 32,700 pixels per axis. Text inputs and individual text subprocess outputs are limited to 64 MiB. Video OCR reads a selected frame. PDF fallback operates per page, so a scan with an unrelated text watermark can need a separate image crop.

## Mixed-script images

For a page mixing Japanese, Chinese, Korean, Arabic and Latin text, the optional [GLM-OCR GGUF](https://huggingface.co/ggml-org/GLM-OCR-GGUF) adapter uses one language model and its matching vision projector. Put `GLM-OCR-Q8_0.gguf` and `mmproj-GLM-OCR-Q8_0.gguf` together in `$XDG_DATA_HOME/lunar-text/models/glm-ocr/` (default `~/.local/share/lunar-text/models/glm-ocr/`). Install [llama-mtmd-cli](https://github.com/ggml-org/llama.cpp/releases/tag/b13718) and its libraries under `$PREFIX/lib/lunar-text/ocr/` or on the command search path. On arch that's `sudo pacman -S llama-cpp`, plus `ggml-vulkan` to run it on the GPU.

```sh
model="${XDG_DATA_HOME:-$HOME/.local/share}/lunar-text/models/glm-ocr/GLM-OCR-Q8_0.gguf"
lunar ocr --model "$model" image.png
LUNAR_OCR_MODEL="$model" lunar open image.png
```

This is an alternative to the fast default model. It takes seconds on a laptop CPU and returns page text without word coordinates. A single mixed-script test here recovered Japanese, Chinese and Korean but made mistakes in Greek, Cyrillic and Devanagari. The helper passes the requested region through a private memory file to the local runtime. It never uploads the pixels. There is no language picker or parallel recognition pass.

## One model shared with glim

Package the three files in `models/` together under `$PREFIX/share/lunar-text/models/`. The `install-data` and `install-bin` targets allow separate packages:

```sh
make install-data PREFIX=/usr DESTDIR="$PWD/.work/model-package"
make install-bin PREFIX=/usr DESTDIR="$PWD/.work/helper-package"
```

Both applications can depend on the same data package without owning independent copies. Removing either application must leave the data installed while another package depends on it. The shared files avoid duplicate storage; each live recognition engine still has its own runtime state.

Model resolution order:

1. Explicit `--model` or `Reader::with_model`.
2. `LUNAR_OCR_MODEL` pointing to a trusted `.traineddata` or GLM-OCR `.gguf` file.
3. When `llama-mtmd-cli` and the complete GLM-OCR Q8 pair are installed, both apps use that shared model automatically. The copy in `lib/lunar-text/ocr/` goes first, then the one on the command path. Only a text extraction request loads it. This path returns transcription without word positions.
4. `$XDG_DATA_HOME/lunar-text/models/lunar.traineddata` (default `~/.local/share`).
5. `../share/lunar-text/models/lunar.traineddata` relative to the executable's directory.
6. The same relative data path under each absolute entry in `XDG_DATA_DIRS`, normally `/usr/local/share:/usr/share`.

glim's current C++ build uses its own English `eng.traineddata`. Its four static page tests also passed with lunar's bundled model. The separate checks for desktop labels, held shortcuts and changing text failed with that substitution. To use the common data package, glim would pass the resolved model directory and filename stem `lunar` to `TessBaseAPI::Init` in `OEM_LSTM_ONLY` mode. The staged tests leave the glim checkout unchanged.

A rust integration can depend on this library and retain one reader on a worker:

```rust
use lunar_text::Reader;

fn extract_selection(reader: &mut Reader, png: &[u8]) -> anyhow::Result<String> {
    Ok(reader.image(png, None)?.text)
}
```

Create the reader with `Reader::default()` once on that worker. Both the helper and library use the same model lookup. The existing glim checkout is independent until it adopts this contract.

### glim compatibility measurements

These commands use glim's existing build and its four browser screenshots, each with 157 word boxes. Run from `text/` with a sibling glim checkout:

```sh
OMP_THREAD_LIMIT=1 python3 tests/glim.py ../build/bin/lunar-text ../../glim/tests/pages
OMP_THREAD_LIMIT=1 LUNAR_OCR_MODEL=../../glim/build/eng.traineddata \
  python3 tests/glim.py ../build/bin/lunar-text ../../glim/tests/pages
python3 tests/glim_hover.py ../../glim/build
```

**Whole frame:** lunar processed each 1920 x 1080 screenshot once. A predicted word could match once, with its center inside the original CSS word box scaled to image coordinates. The three-script model matched 613/628 words using lowercased letters and numbers, and 607/628 with exact case and punctuation. The earlier desktop Latin model matched 615/628 normalized and 608/628 literal. The original Latin model matched 601/628 normalized and 594/628 literal. glim's English model in the same lunar binary matched 612/628 normalized and 609/628 literal.

**Hover:** The final command stages two temporary copies of glim's own `glim-page-tests` binary and dictionary, symlinks a different model as `eng.traineddata` for each copy, and runs every page with `--all` and qt's offscreen platform. It leaves the source checkout and installed data untouched. Each hover uses glim's own crop and reading logic on a 1536 x 864 rendering. A full row means the text returned for that hover contained the whole row of its source element.

| Model | Page | Correct hover words | Full rows | Mixed elements |
| --- | ---: | ---: | ---: | ---: |
| glim English | 1 | 156 | 156 | 2 |
| glim English | 2 | 156 | 156 | 2 |
| glim English | 3 | 153 | 156 | 0 |
| glim English | 4 | 155 | 155 | 4 |
| Three-script lunar | 1 | 157 | 157 | 2 |
| Three-script lunar | 2 | 157 | 157 | 0 |
| Three-script lunar | 3 | 154 | 157 | 0 |
| Three-script lunar | 4 | 155 | 155 | 6 |
| Desktop Latin | 1 | 157 | 157 | 2 |
| Desktop Latin | 2 | 157 | 157 | 7 |
| Desktop Latin | 3 | 154 | 157 | 0 |
| Desktop Latin | 4 | 155 | 155 | 4 |
| Original Latin | 1 | 149 | 129 | 2 |
| Original Latin | 2 | 152 | 117 | 0 |
| Original Latin | 3 | 152 | 118 | 0 |
| Original Latin | 4 | 151 | 110 | 7 |

Each page requires at least 153 correct words, at least 150 full rows and at most 6 hovers with adjacent elements. The three-script model passed 4/4 pages (623/628 words, 626/628 full rows, 8 mixed). glim's English model passed 4/4 (620 words, 623 rows, 8 mixed).

The desktop Latin model passed 3/4 (623 words, 626 rows, 13 mixed). Seven hovers on page 2 returned text from adjacent buttons despite all 157 words and rows being recognized. The original Latin model passed 0/4 (604 words, 474 rows, 9 mixed). The comparison exits with status 1 when either tested model misses a threshold. It is separate from lunar's own test target.

### glim application checks

The page scores cover reading static browser text. In a separate offscreen test with glim's existing binaries, replacing only the English data failed `glim-tests` on a folder label below an icon and `glim-hover-tests` on expanding wrapped context while holding the shortcut. On a changing background, the motion test recognized the replacement title directly at quality 77 but retained the previous title in the active card.

glim also consults tesseract's word dictionary when joining hyphenated lines and scoring unfamiliar words. The shared LSTM includes no dictionary. glim's reader can cap a word requiring spelling verification at 77, while its engine uses 78 as the threshold for a reliable update. glim's own English data passed these checks. Keep the existing English data for glim until the full integration passes.

## Model scope and training

The bundled 1,705,007-byte model recognizes Latin, Greek and Cyrillic in a single network. It includes the Vietnamese characters U+1EA0 through U+1EF9, modern monotonic Greek and the Russian and Ukrainian alphabets. A line can mix scripts without a language picker. Visually similar letters can still be confused. Chinese, Japanese, Korean and Arabic remain outside the image recognizer's inventory. Direct Unicode extraction from text, searchable PDFs and captions does not depend on that inventory. A custom OCR provider can replace the helper.

The primary validation lines (English, Vietnamese, German and French) yielded 47/48 exact lines and 1/1,062 character edits across three font sizes. Extended Latin yielded 15/16 exact lines at 24 px. The 16-line Greek, Cyrillic and mixed sample yielded 16/16 exact lines. For comparison, the earlier desktop Latin model reached 48/48, 13/16 and 0/16 respectively. Its extended errors occurred in French, Polish and Turkish. The original Latin model reached 46/48 primary and 10/16 extended lines. The earlier desktop Latin run passed individual Spanish, Portuguese, German, Italian, Czech, Slovak, Hungarian, Romanian and Croatian examples. It failed the image-only tests for Chinese, Japanese, Korean and Arabic.

### Additional held-out text

`OMP_THREAD_LIMIT=1 python3 tests/heldout.py ../build/bin/lunar-text` prints JSON arrays of character edits, reference characters, exact lines and total lines. These labels were kept out of training. Validation scores informed checkpoint selection. They measure these synthetic fixtures only.

Each group has 16 lines. The four renderings use Noto Sans 16 px on a dark background, DejaVu Sans 24 px, Liberation Mono 18 px and Carlito 22 px. The mixed group puts words from different scripts on the same line.

| Group | Three-script edits | Exact lines | Desktop Latin edits | Exact lines |
| --- | ---: | ---: | ---: | ---: |
| English | 1/1,788 | 63/64 | 2/1,788 | 62/64 |
| Vietnamese | 1/1,356 | 63/64 | 2/1,356 | 62/64 |
| Other Latin | 13/1,316 | 52/64 | 20/1,316 | 48/64 |
| Greek | 1/1,272 | 63/64 | 1,122/1,272 | 0/64 |
| Russian | 3/1,324 | 61/64 | 1,140/1,324 | 0/64 |
| Ukrainian | 4/1,328 | 60/64 | 1,179/1,328 | 0/64 |
| Mixed scripts | 21/1,396 | 54/64 | 719/1,396 | 0/64 |

The same test renders the first three groups in Cantarell, Noto Serif, Liberation Sans, Adwaita Sans and DejaVu Serif at 16 px dark and 23 px light. English, Vietnamese and other Latin edit counts were 4/4,470, 15/3,390 and 35/3,290 respectively. The earlier desktop Latin model had 4/4,470, 15/3,390 and 74/3,290.

See [training instructions](training/README.md), [model provenance](models/LUNAR-TEXT-NOTICE) and the [Apache 2.0 license](models/TESSDATA-LICENSE).
