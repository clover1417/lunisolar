# Training the shared OCR model

`train.py` starts with [Tesseract's float Vietnamese network](https://github.com/tesseract-ocr/tessdata_best/blob/main/vie.traineddata), merges the corpus characters using [Unicode script data](https://github.com/tesseract-ocr/langdata_lstm), fine-tunes one LSTM, and exports an integer model with no per-language dictionaries. The starter has 270 character entries. Its inventory omits Ỵ and ỵ, which the training corpus adds. The [training guide](https://tesseract-ocr.github.io/tessdoc/tess4/TrainingTesseract-4.00.html) describes Tesseract's fine-tuning and character-set extension tools.

This optional developer step needs Python 3.9+, Pillow, fontconfig, Tesseract 5 with training tools, the `lstm.train` config and its default English CLI data. Fonts used: Noto Sans regular and bold, DejaVu Sans and Serif, Liberation Sans and Serif, JetBrains Mono, and Noto Sans Mono. Fontconfig substitutes installed fonts if a face is missing. Results depend on installed fonts, Tesseract and rendering versions.

From `text/`, use three new work directories with several GiB for checkpoints. Each subsequent script also requires the development libraries for Tesseract and Cairo. Additional fonts: Adwaita Sans and Mono, Cantarell, DejaVu Sans Condensed, Noto Serif and Liberation Mono. The recorded refinement used Python 3.14.10, Pillow 13.0.0, Cairo 1.18.6, Tesseract 5.5.6 and Leptonica 1.87.0.

```sh
python3 training/train.py --work .work/retrain
OMP_THREAD_LIMIT=1 python3 training/refine.py --base .work/retrain --work .work/desktop
OMP_THREAD_LIMIT=1 python3 training/three.py --base .work/retrain --screen .work/desktop --work .work/three
LUNAR_OCR_MODEL="$PWD/.work/three/lunar.traineddata" make test benchmark
```

The first command downloads only the eight public inputs listed in `train.py` and verifies each SHA-256 digest. For a fully offline run pre-stage those files under the listed local names in an otherwise empty work directory. Image generation, labels, checkpoints and inference stay local. The script never replaces the installed model.

## Bundled three-script checkpoint

`three.py` runs offline from the float desktop checkpoint. Keep both earlier work directories, including `contrast_checkpoint`, the encoded samples in `lines/` and `add/`, and the Latin script metadata. Add `--verify-only` with a fresh work directory to reconstruct and hash the inputs without starting the two training stages.

The new examples are original interface labels, generated word forms, names, sentence templates, mixed-script phrases, punctuation and numbers. The compressed [line manifest](three-lines.tsv.gz) is a UTF-8 tab-separated file. Each row specifies the sample source, render seed and zero-based order in each stage. Empty order cells mean the sample is unused for that stage. Rows for new examples also specify the rendering style and source text. Earlier samples refer to the original Latin training files. No external word lists, language dictionaries, translation catalogues, evaluation images or Glim content were used for this extension.

| Stage | Training samples | Steps | Learning rate |
| --- | --- | ---: | ---: |
| Script extension | 17,517 new, 13,508 Latin replay | 80,000 | 0.00015 |
| Balanced refinement | 9,844 new, 18,175 Latin replay, 4,900 script replay | 12,500 | 0.000055 |

The extension merges 69 Greek and 74 Cyrillic entries with the 318-entry Latin character set. The resulting network has 460 output codes, including the blank. The alphabet strings are in `three.py`. The character-set tools can report missing legacy glyph metrics for the new characters. The LSTM uses its own learned features. The INT8 export contains one network and no language-specific dictionaries.

The replay test independently regenerated all 27,361 new encoded samples byte for byte. It checked both ordered input hashes, covering 45,536 distinct files including the 18,175 prior Latin inputs. [three.json](three.json) records those hashes, the float source and expanded metadata hashes, the stage lengths and the expected export. A different font or rasterizer can change the inputs; the verifier rejects a mismatch before training.

| SHA-256 | Artifact |
| --- | --- |
| `0cb6233926a21ccde4f920cdcfe847570f7a599cd669b92750570f54141f238d` | `three-lines.tsv.gz` |
| `8d64af8c2a7801ab8629da5387f590bd8813febb8385744e39d07db412cd61c9` | Bundled `lunar.traineddata` |

The selected export passed the mixed-text smoke test and all four [Glim hover pages](../README.md#glim-compatibility-measurements). It made 1/1,062 primary, 1/365 extended Latin and 0/271 Cyrillic/Greek character edits. The [additional held-out tests](../README.md#additional-held-out-text) include mixed-script lines, which still produce more errors than the single-script samples. Validation sets were used for model selection.

## Earlier desktop Latin checkpoint

`refine.py` runs offline. It checks that the float checkpoint exports to the previous Latin model's digest before further training. The base directory must retain its float checkpoint, `lunar/lunar.traineddata`, `lines.txt` and encoded line samples. A previously exported integer model cannot resume training.

The [source labels](screen-labels.tsv) contain 7,881 distinct synthetic strings. Each row lists deterministic rasterization seeds for prose, interface or mixed-contrast text. A dash means that rendering style is unused. `screen_render.py` draws each line with Cairo. It varies font size, fractional scaling, bold, italic and contrast, and enlarges some crops to match the sizes read by Glim. Each seed below 10,000 belongs to the first stage. Larger seeds belong to the second stage.

| Stage | Training samples | Steps | Learning rate |
| --- | --- | ---: | ---: |
| Desktop | 6,340 English prose and interface samples, 1,520 mixed samples, 2,792 Latin base samples | 8,500 | 0.000075 |
| Contrast | 4,499 samples with varied ink contrast, 3,024 extended Latin samples, 3,193 replayed desktop samples, 2,792 Latin base samples | 11,000 | 0.00005 |

Each stage starts from the preceding float checkpoint and resets the learning rate. The desktop Latin network retained all 318 character entries. No Glim page images, DOM rows or validation lines were training examples. The validation sets informed checkpoint selection, so their scores describe these fixtures rather than unobserved languages or fonts.

| SHA-256 | Artifact |
| --- | --- |
| `3f7c6016ebd2de9ba9b7e9a7fc60fcf374abd66a196d18222182f00a2d38fc60` | `screen-labels.tsv` |
| `52198b7070e475dc3fbf227d5efd8b35128d69dbd2b4638c0829592e86143e49` | First stage integer export |
| `c0ccfca53651d4ee5cf829343740eb902973f68d9089330b4642ca24424c2581` | Desktop Latin integer export |

A second run from the saved Latin float checkpoint reproduced all 15,383 encoded samples byte-for-byte and both training orders. It resumed from the step 8,000 desktop checkpoint after interruption. Both stage exports matched the digests above.

The desktop Latin checkpoint passed the mixed-text smoke test. It made 0 edits in 1,062 primary characters and 6 in 365 extended Latin characters. It matched 615 normalized and 608 literal words out of 628 whole-frame words. The [Glim hover test](../README.md#glim-compatibility-measurements) passed 3/4 pages. Continuing to 15,000 second-stage steps yielded 617 normalized and 612 literal whole-frame words but passed only 2/4 hover pages, so that candidate was excluded.

## Previous Latin checkpoint

The previous model was trained locally with Tesseract 5.5.6. The 349 lines in `corpus.txt` yielded 2,792 rendered samples. The base network trained for 3,000 steps, followed by a new training stage with the selected checkpoint at step 16,600. The learning rate was 0.0001. The integer export has 318 character entries including Tesseract's control symbols. Its SHA-256 is `f8676fa339754e3e9eeb075596c4612a872259f63f57f52f86ff35c6cebbd81d`.

Selection used the synthetic validation lines in `tests/smoke.py` and a separate whole-frame test in `tests/glim.py`. The DejaVu Sans primary set had 2 character edits across 1,062 reference characters (14, 24 and 36 px). The extended Latin set had 8 edits across 365 characters (24 px). The images were rendered from lines outside the training corpus. These sets are validation samples used to choose the checkpoint. They do not provide a population-level accuracy estimate.

### Screen text cross-check

An independent set in `tests/screens.py` contains 16 English and 16 mixed Vietnamese/English labels. Each group is rendered with DejaVu Sans Condensed, Liberation Mono and Adwaita Mono, in a dark theme at 14 px and a light theme at 18 px. The test checks installed fonts with `fc-match`. From `text/`, run:

```sh
OMP_THREAD_LIMIT=1 python3 tests/screens.py ../build/bin/lunar-text
OMP_THREAD_LIMIT=1 LUNAR_OCR_MODEL=../../glim/build/eng.traineddata \
  python3 tests/screens.py ../build/bin/lunar-text
```

| Model used by Lunar | English edits | Mixed edits |
| --- | ---: | ---: |
| Three-script Lunar | 7/2,808 | 10/2,028 |
| Desktop Latin | 8/2,808 | 6/2,028 |
| Previous Latin | 20/2,808 | 18/2,028 |
| Glim English | 8/2,808 | 393/2,028 |

An earlier experimental 6,000-step refinement of the previous Latin model added 188 unrelated English interface phrases rendered in eight fonts and three display scales. It improved English to 16 edits but increased mixed edits to 22, and changed a Vietnamese accent in the smoke test. The [Glim hover comparison](../README.md#glim-compatibility-measurements) improved from 604 to 610 words and from 474 to 490 full rows out of 628. It still missed Glim's thresholds on every page. No Glim screenshot or DOM label file was fed to training.

A separate 5,000-step run added 96 Vietnamese phrases alongside those English examples. It reached 612 hover words and 496 full rows, again missing the per-page thresholds. English screen edits fell to 18, mixed screen edits rose to 20 and extended Latin edits rose from 8 to 11. Both UI experiments were excluded from the release.

### Earlier Glim English mode experiments on the previous model

In a temporary directory, unpack the previous Latin model with `combine_tessdata -u`. Use `combine_tessdata -e` on Glim's English data to extract only `lstm-unicharset` and the `lstm-word-dawg`, `lstm-punc-dawg` and `lstm-number-dawg` dictionaries. Decode each with `dawg2wordlist` using the English character set, then rebuild with `wordlist2dawg` using the previous Latin model's character set. This preserved all ASCII entries and 337,748 of 338,080 words overall. Repack with `combine_tessdata`, extract the resulting `.lstm` and compare it byte-for-byte to that model's. Run `python3 tests/glim_hover.py ../../glim/build --model /path/to/staged.traineddata`.

On page 1, Glim requires 153 correct words and 150 full rows out of 157. English dictionaries reached 151 words and 130 rows. The result held when adding either `tessedit_char_whitelist` (characters common to the two inventories, including space) or `tessedit_char_blacklist` (non-ASCII letters) to the staged `.config`. The whitelist alone scored 150 words and 130 rows. All four variants failed the first page, ruling out a four-page pass. The dictionary variants read `If` as `lf` and `fails` as `falls`; both errors use permitted English letters.

## Add examples

Use `--corpus FILE` for UTF-8 text with one line per example. Include the original corpus when adding vocabulary so earlier examples remain represented. Each nonempty line is rendered with all eight fonts. `--samples DIR` additionally accepts cropped single-line images and matching ground truth, following the `line.png` and `line.gt.txt` naming convention. One pair contributes one training sample. Use distinct images for evaluation. The workflow includes Latin, Cyrillic and Greek script metadata. More scripts require corresponding assets, fonts and validation.

```sh
python3 training/train.py --work .work/custom --corpus mixed.txt --samples labeled/
../build/bin/lunar-text --model .work/custom/lunar.traineddata held-out.png
```

The same workflow can run in a notebook shell with the dependencies installed and the `text/` directory mounted. No cloud dependency is needed for normal use.

## Earlier script experiment

The supplementary `extra-scripts.txt` contains original Cyrillic, Greek and mixed-case Latin examples for training experiments. It is excluded from normal builds. To reproduce the earlier three-script experiment from `text/`:

```sh
mkdir -p .work
cat training/corpus.txt training/extra-scripts.txt > .work/three-scripts.txt
python3 training/train.py --work .work/three-scripts --corpus .work/three-scripts.txt \
  --iterations 30000 --learning-rate 0.0003
LUNAR_OCR_MODEL="$PWD/.work/three-scripts/lunar.traineddata" make benchmark
```

That earlier experiment produced 4,944 samples and one network with 443 character entries. On the 24 px Cyrillic/Greek set it reduced character edits from 241 to 62 out of 271 but transcribed none of the 16 lines exactly. It confused similar letters from different alphabets. Primary Latin edits increased from 2 to 22 out of 1,062, and the mixed-language smoke image regressed. That candidate was excluded. The bundled recognizer uses the later two-stage extension above.
