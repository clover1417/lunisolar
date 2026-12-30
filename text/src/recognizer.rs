use super::{
    Page, Region, Word,
    layout::{Gray, Line, Rect},
    pages_from_tsv, script,
};
use anyhow::{Context, Result, ensure};
use std::{
    ffi::{CStr, CString, c_char, c_int, c_void},
    fs::File,
    os::fd::FromRawFd,
    path::{Path, PathBuf},
    process::Command,
    ptr::{NonNull, null_mut},
};

#[repr(C)]
struct Pix {
    _opaque: [u8; 0],
}
#[repr(C)]
struct BoxArea {
    _opaque: [u8; 0],
}
#[repr(C)]
struct Api {
    _opaque: [u8; 0],
}

unsafe extern "C" {
    fn pixReadHeaderMem(
        data: *const u8,
        size: usize,
        format: *mut c_int,
        w: *mut c_int,
        h: *mut c_int,
        bps: *mut c_int,
        spp: *mut c_int,
        cmap: *mut c_int,
    ) -> c_int;
    fn pixReadMem(data: *const u8, size: usize) -> *mut Pix;
    fn pixDestroy(pix: *mut *mut Pix);
    fn pixGetPixel(pix: *mut Pix, x: c_int, y: c_int, value: *mut u32) -> c_int;
    fn pixAlphaBlendUniform(pix: *mut Pix, color: u32) -> *mut Pix;
    fn pixConvertTo8(pix: *mut Pix, cmap: c_int) -> *mut Pix;
    fn pixGetAverageMasked(
        pix: *mut Pix,
        mask: *mut Pix,
        x: c_int,
        y: c_int,
        step: c_int,
        method: c_int,
        mean: *mut f32,
    ) -> c_int;
    fn pixWrite(name: *const c_char, pix: *mut Pix, format: c_int) -> c_int;
    fn pixInvert(dest: *mut Pix, src: *mut Pix) -> *mut Pix;
    fn pixScaleGrayLI(pix: *mut Pix, x: f32, y: f32) -> *mut Pix;
    fn pixCreate(width: c_int, height: c_int, depth: c_int) -> *mut Pix;
    fn pixGetData(pix: *mut Pix) -> *mut u32;
    fn pixGetWpl(pix: *mut Pix) -> c_int;
    fn pixAddBorder(pix: *mut Pix, size: c_int, value: u32) -> *mut Pix;
    fn boxCreate(x: c_int, y: c_int, width: c_int, height: c_int) -> *mut BoxArea;
    fn boxDestroy(area: *mut *mut BoxArea);
    fn pixClipRectangle(pix: *mut Pix, area: *mut BoxArea, out: *mut *mut BoxArea) -> *mut Pix;
}

#[link(name = "tesseract")]
unsafe extern "C" {
    fn TessBaseAPICreate() -> *mut Api;
    fn TessBaseAPIDelete(api: *mut Api);
    fn TessBaseAPIInit2(
        api: *mut Api,
        base: *const c_char,
        lang: *const c_char,
        mode: c_int,
    ) -> c_int;
    fn TessBaseAPISetVariable(api: *mut Api, name: *const c_char, value: *const c_char) -> c_int;
    fn TessBaseAPISetPageSegMode(api: *mut Api, mode: c_int);
    fn TessBaseAPISetImage2(api: *mut Api, pix: *mut Pix);
    fn TessBaseAPISetSourceResolution(api: *mut Api, ppi: c_int);
    fn TessBaseAPIRecognize(api: *mut Api, monitor: *mut c_void) -> c_int;
    fn TessBaseAPIGetTsvText(api: *mut Api, page: c_int) -> *mut c_char;
    fn TessBaseAPIClear(api: *mut Api);
    fn TessDeleteText(text: *const c_char);
}

const LSTM_ONLY: c_int = 1;
const BLOCK: c_int = 6;
const LINE: c_int = 7;
const AUTO: c_int = 3;
const SPARSE: c_int = 11;
const BORDER: c_int = 12;
const MEAN_ABS: c_int = 1;

struct Image(*mut Pix);
impl Image {
    unsafe fn owned(raw: *mut Pix) -> Result<Self> {
        ensure!(!raw.is_null(), "cannot decode or transform image");
        Ok(Self(raw))
    }

    fn clip(&self, area: Region) -> Result<Self> {
        // SAFETY: the rectangle is checked before clipping and released after use.
        unsafe {
            let mut rect = boxCreate(
                area.x as i32,
                area.y as i32,
                area.width as i32,
                area.height as i32,
            );
            ensure!(!rect.is_null(), "cannot allocate selection");
            let crop = pixClipRectangle(self.0, rect, null_mut());
            boxDestroy(&mut rect);
            Self::owned(crop)
        }
    }

    fn normalize_polarity(&mut self) -> Result<()> {
        // SAFETY: the eight-bit image is uniquely owned during the in-place inversion.
        unsafe {
            let mut gray = 0.0;
            if pixGetAverageMasked(self.0, null_mut(), 0, 0, 4, MEAN_ABS, &mut gray) == 0
                && gray < 127.5
            {
                ensure!(
                    !pixInvert(self.0, self.0).is_null(),
                    "cannot normalize image polarity"
                );
            }
        }
        Ok(())
    }

    fn pixels(width: usize, height: usize, pixel: impl Fn(usize, usize) -> u8) -> Result<Self> {
        // SAFETY: the new image owns height rows of stride packed words.
        unsafe {
            let image = Self::owned(pixCreate(width as i32, height as i32, 8))?;
            let (data, stride) = (pixGetData(image.0), pixGetWpl(image.0) as usize);
            for y in 0..height {
                let out = std::slice::from_raw_parts_mut(data.add(y * stride), stride);
                for (n, word) in out.iter_mut().enumerate() {
                    *word = u32::from_be_bytes(std::array::from_fn(|i| {
                        let x = n * 4 + i;
                        if x < width { pixel(x, y) } else { 255 }
                    }));
                }
            }
            Ok(image)
        }
    }

    fn flatten(&self, width: u32, height: u32) -> Result<Self> {
        // White subtitle glyphs can disappear against a fixed white matte.
        // Sample visible RGB values, weighted by alpha, on a bounded grid.
        let mut balance = 0_i64;
        for y in (0..height).step_by(height.div_ceil(128) as usize) {
            for x in (0..width).step_by(width.div_ceil(128) as usize) {
                let mut pixel = 0;
                // SAFETY: x/y are within the validated crop. Leptonica packs RGBA high to low.
                unsafe { pixGetPixel(self.0, x as i32, y as i32, &mut pixel) };
                let [r, g, b, alpha] = pixel.to_be_bytes().map(i64::from);
                balance += alpha * (r + g + b - 3 * 128);
            }
        }
        let matte = if balance > 0 { 0 } else { 0xffffff00 };
        // SAFETY: this returns a new Leptonica reference.
        unsafe { Self::owned(pixAlphaBlendUniform(self.0, matte)) }
    }
}

impl Drop for Image {
    fn drop(&mut self) {
        // SAFETY: each Image owns a Leptonica reference, including pixClone aliases.
        unsafe { pixDestroy(&mut self.0) }
    }
}

struct Decoded {
    image: Image,
    area: Region,
    width: i32,
    height: i32,
}

fn decode(bytes: &[u8], region: Option<Region>) -> Result<Decoded> {
    ensure!(bytes.len() >= 12, "incomplete image");
    let (mut format, mut depth, mut cmap) = (0, 0, 0);
    let (mut width, mut height, mut samples) = (0, 0, 0);
    // SAFETY: Leptonica only reads the provided slice. All returned image
    // references are checked before use; a clipped region fits c_int below.
    unsafe {
        ensure!(
            pixReadHeaderMem(
                bytes.as_ptr(),
                bytes.len(),
                &mut format,
                &mut width,
                &mut height,
                &mut depth,
                &mut samples,
                &mut cmap
            ) == 0,
            "unsupported or corrupt image header"
        );
        ensure!(
            width > 0 && height > 0 && i64::from(width) * i64::from(height) <= 64_000_000,
            "OCR image dimensions must be positive and total at most 64 million pixels"
        );
        let area = region.unwrap_or(Region {
            x: 0,
            y: 0,
            width: width as u32,
            height: height as u32,
        });
        ensure!(
            area.width > 0
                && area.height > 0
                && area.x.saturating_add(area.width) <= width as u32
                && area.y.saturating_add(area.height) <= height as u32,
            "region lies outside the image"
        );
        ensure!(
            area.width <= 32700 && area.height <= 32700,
            "crop the image to at most 32700 pixels in each dimension"
        );
        let mut image = Image::owned(pixReadMem(bytes.as_ptr(), bytes.len()))?;
        if region.is_some() {
            image = image.clip(area)?;
        }
        if samples == 4 {
            image = image.flatten(area.width, area.height)?;
        }
        Ok(Decoded {
            image,
            area,
            width,
            height,
        })
    }
}

pub(crate) enum Engine {
    Lstm(Tesseract),
    Glm(PathBuf),
}

pub(crate) struct Tesseract(NonNull<Api>);

unsafe extern "C" {
    fn memfd_create(name: *const c_char, flags: u32) -> c_int;
}

/// Our own copy first, then the one a package manager put on the command path.
pub(crate) fn mixed_script_program() -> Option<PathBuf> {
    let own = std::env::current_exe()
        .ok()?
        .parent()?
        .join("../lib/lunar-text/ocr");
    let path = std::env::var_os("PATH").unwrap_or_default();
    std::iter::once(own)
        .chain(std::env::split_paths(&path).filter(|dir| dir.is_absolute()))
        .map(|dir| dir.join("llama-mtmd-cli"))
        .find(|program| program.is_file())
}

fn glm(model: &Path, image: &Image, width: i32, height: i32) -> Result<Page> {
    use std::os::fd::AsRawFd;
    let projector = model.with_file_name(format!(
        "mmproj-{}",
        model
            .file_name()
            .context("missing model name")?
            .to_string_lossy()
    ));
    ensure!(
        projector.is_file(),
        "missing visual projection weights {}",
        projector.display()
    );
    // An anonymous descriptor keeps the screenshot off disk and makes stdin seekable.
    let file = unsafe {
        let fd = memfd_create(c"lunar-ocr".as_ptr(), 1);
        ensure!(
            fd >= 0,
            "cannot allocate private image: {}",
            std::io::Error::last_os_error()
        );
        File::from_raw_fd(fd)
    };
    let name = CString::new(format!("/proc/self/fd/{}", file.as_raw_fd()))?;
    // SAFETY: pixWrite borrows the live Leptonica image and a NUL-terminated path.
    ensure!(
        unsafe { pixWrite(name.as_ptr(), image.0, 3) } == 0,
        "cannot encode OCR input"
    );
    let result = Command::new(mixed_script_program().context("GLM-OCR needs llama-mtmd-cli")?)
        .arg("-m")
        .arg(model)
        .arg("--mmproj")
        .arg(projector)
        .args([
            "--jinja",
            "--no-warmup",
            "--temp",
            "0",
            "-t",
            "6",
            "-c",
            "4096",
            "-n",
            "2048",
            "-p",
            "Text Recognition:",
            "--image",
            "/proc/self/fd/0",
        ])
        .stdin(file)
        .output()
        .context("cannot launch llama-mtmd-cli for GLM-OCR")?;
    ensure!(
        result.status.success(),
        "GLM-OCR failed: {}",
        String::from_utf8_lossy(&result.stderr)
            .lines()
            .last()
            .unwrap_or("no diagnostic")
    );
    let text = String::from_utf8(result.stdout)?.trim().to_owned();
    Ok(Page {
        page: 1,
        source: "ocr",
        width: width as f32,
        height: height as f32,
        text,
        words: Vec::new(),
    })
}

impl Drop for Tesseract {
    fn drop(&mut self) {
        // SAFETY: this pointer came from TessBaseAPICreate and has not been shared.
        unsafe { TessBaseAPIDelete(self.0.as_ptr()) }
    }
}

impl Engine {
    pub(crate) fn open(path: &Path) -> Result<Self> {
        if path.extension().is_some_and(|e| e == "gguf") {
            ensure!(path.is_file(), "cannot open OCR model {}", path.display());
            return Ok(Self::Glm(std::path::absolute(path)?));
        }
        ensure!(
            path.extension().is_some_and(|e| e == "traineddata"),
            "expected a .traineddata or GLM-OCR .gguf model"
        );
        // Keep a model symlink's name. Init2 opens <dir>/<stem>.traineddata.
        let path = std::path::absolute(path)?;
        ensure!(path.is_file(), "cannot open OCR model {}", path.display());
        let dir = CString::new(
            path.parent()
                .context("missing OCR model directory")?
                .as_os_str()
                .as_encoded_bytes(),
        )?;
        let name = CString::new(
            path.file_stem()
                .context("missing model name")?
                .as_encoded_bytes(),
        )?;
        ensure!(
            !name.as_bytes().contains(&b'+') && !name.as_bytes().starts_with(b"~"),
            "specify one OCR model"
        );
        // SAFETY: the API copies the directory and language, which remain valid for Init2.
        unsafe {
            let api = Tesseract(
                NonNull::new(TessBaseAPICreate()).context("Tesseract allocation failed")?,
            );
            ensure!(
                TessBaseAPIInit2(api.0.as_ptr(), dir.as_ptr(), name.as_ptr(), LSTM_ONLY) == 0,
                "cannot initialize {}",
                path.display()
            );
            Ok(Self::Lstm(api))
        }
    }

    pub(crate) fn read(&mut self, bytes: &[u8], region: Option<Region>) -> Result<Page> {
        let Decoded {
            mut image,
            area,
            width,
            height,
        } = decode(bytes, region)?;
        // SAFETY: every returned image reference is checked before use.
        let (image, scale) = unsafe {
            if let Self::Glm(model) = self {
                return glm(model, &image, width, height);
            }
            image = Image::owned(pixConvertTo8(image.0, 0))?;
            image.normalize_polarity()?;
            let tiny = area.height <= 40 || (area.width <= 280 && area.height <= 120);
            let scale = if tiny && area.width < 16000 {
                image = Image::owned(pixScaleGrayLI(image.0, 2.0, 2.0))?;
                2.0
            } else {
                1.0
            };
            image = Image::owned(pixAddBorder(image.0, BORDER, 255))?;
            (image, scale)
        };
        let segmentation = if area.height < 170 || area.width < 420 {
            BLOCK
        } else if area.width > area.height && area.height >= 360 {
            SPARSE
        } else {
            AUTO
        };
        let Self::Lstm(engine) = self else {
            unreachable!()
        };
        let mut page = engine.page(&image, area, scale, segmentation)?;
        page.width = width as f32;
        page.height = height as f32;
        if scale == 1.0 {
            engine.recover_prefixes(&image, area, &mut page);
        }
        Ok(page)
    }
}

impl Tesseract {
    fn page(
        &mut self,
        image: &Image,
        area: Region,
        scale: f32,
        segmentation: c_int,
    ) -> Result<Page> {
        let api = self.0.as_ptr();
        // SAFETY: we exclusively own the API. Keep its Pix alive through Clear,
        // including on recognition failure. GetTsvText returns a separate buffer.
        let data = unsafe {
            TessBaseAPISetPageSegMode(api, segmentation);
            TessBaseAPISetImage2(api, image.0);
            TessBaseAPISetSourceResolution(api, 192);
            let text = if TessBaseAPIRecognize(api, null_mut()) == 0 {
                TessBaseAPIGetTsvText(api, 0)
            } else {
                null_mut()
            };
            TessBaseAPIClear(api);
            ensure!(!text.is_null(), "OCR failed");
            let tsv = CStr::from_ptr(text).to_string_lossy().into_owned();
            TessDeleteText(text);
            tsv
        };
        let mut page = pages_from_tsv(&data, "ocr")?
            .pop()
            .context("missing OCR page")?;
        for word in &mut page.words {
            let to_source = |n: f32, end: u32| ((n - BORDER as f32) / scale).clamp(0.0, end as f32);
            let x = to_source(word.x, area.width);
            let y = to_source(word.y, area.height);
            word.width = to_source(word.x + word.width, area.width) - x;
            word.height = to_source(word.y + word.height, area.height) - y;
            word.x = x + area.x as f32;
            word.y = y + area.y as f32;
        }
        Ok(page)
    }

    // A leading space inside a low-confidence TSV word can mask a small initial
    // word. Re-read only its row, keeping the original if any later text changes.
    fn recover_prefixes(&mut self, image: &Image, area: Region, page: &mut Page) {
        let mut replacements = vec![];
        let mut start = 0;
        for row in page.words.chunk_by(|a, b| a.line == b.line) {
            let first = &row[0];
            if first.text.starts_with(char::is_whitespace)
                && first.confidence.is_some_and(|score| score < 40.0)
                && let Some(bounds) = small_row(row)
                && let Ok(crop) = image.clip(Region {
                    x: bounds.x - area.x + BORDER as u32,
                    y: bounds.y - area.y + BORDER as u32,
                    ..bounds
                })
                && let Ok(mut fresh) = self.enlarge_row(&crop, bounds)
                && recovered(row, &fresh.words)
            {
                for word in &mut fresh.words {
                    word.line = first.line;
                }
                replacements.push((start..start + row.len(), fresh.words));
            }
            start += row.len();
        }
        if replacements.is_empty() {
            return;
        }
        for (range, words) in replacements.into_iter().rev() {
            page.words.splice(range, words);
        }
        page.text.clear();
        let mut previous = None;
        for word in &page.words {
            if let Some(line) = previous {
                page.text.push(if word.line == line { ' ' } else { '\n' });
            }
            page.text.push_str(&word.text);
            previous = Some(word.line);
        }
    }

    fn enlarge_row(&mut self, crop: &Image, bounds: Region) -> Result<Page> {
        // SAFETY: both results own new 8-bit images; the crop is bounded above.
        let enlarged = unsafe {
            let scaled = Image::owned(pixScaleGrayLI(crop.0, 2.0, 2.0))?;
            Image::owned(pixAddBorder(scaled.0, BORDER, 255))?
        };
        self.page(&enlarged, bounds, 2.0, BLOCK)
    }
}

fn small_row(row: &[Word]) -> Option<Region> {
    let x = row.iter().map(|w| w.x.round() as u32).min()?;
    let y = row.iter().map(|w| w.y.round() as u32).min()?;
    let right = row.iter().map(|w| (w.x + w.width).round() as u32).max()?;
    let bottom = row.iter().map(|w| (w.y + w.height).round() as u32).max()?;
    let width = right.checked_sub(x)?;
    let height = bottom.checked_sub(y)?;
    ((1..16000).contains(&width) && (1..=40).contains(&height)).then_some(Region {
        x,
        y,
        width,
        height,
    })
}

fn weak_initial(row: &[Word]) -> bool {
    let [first, next, ..] = row else {
        return false;
    };
    let gap = next.x - first.x - first.width;
    let offset = (first.y + first.height - next.y - next.height).abs();
    first.text.chars().count() == 1
        && first.text.chars().all(char::is_alphanumeric)
        && first.confidence.is_some_and(|c| (40.0..60.0).contains(&c))
        && next.confidence.is_some_and(|c| c >= 75.0)
        && (0.0..=0.6 * next.height).contains(&gap)
        && (0.5 * next.height..=1.5 * next.height).contains(&first.height)
        && offset <= 0.4 * next.height
}

fn recovered(row: &[Word], fresh: &[Word]) -> bool {
    let (Some(old), Some(new)) = (row.first(), fresh.first()) else {
        return false;
    };
    let suffix = if old.text.starts_with(char::is_whitespace) {
        row
    } else if old.text.to_lowercase() == new.text.to_lowercase() {
        &row[1..]
    } else {
        return false;
    };
    fresh.len() == suffix.len() + 1
        && new.confidence > old.confidence
        && new.confidence.is_some_and(|c| c >= 60.0)
        && new.text.chars().all(char::is_alphanumeric)
        && fresh.iter().all(|word| word.line == new.line)
        && fresh[1..]
            .iter()
            .zip(suffix)
            .all(|(a, b)| a.text == b.text.trim_start())
}

pub(crate) fn gray(bytes: &[u8], region: Option<Region>) -> Result<(Gray, Region, i32, i32)> {
    let Decoded {
        image,
        area,
        width,
        height,
    } = decode(bytes, region)?;
    let (w, h) = (area.width as usize, area.height as usize);
    // SAFETY: the converted image has eight bits per pixel and h rows of `row` words.
    let data = unsafe {
        let image = Image::owned(pixConvertTo8(image.0, 0))?;
        let (words, row) = (pixGetData(image.0), pixGetWpl(image.0) as usize);
        let mut data = Vec::with_capacity(w * h + 3);
        for y in 0..h {
            let line = std::slice::from_raw_parts(words.add(y * row), row);
            data.extend(line.iter().flat_map(|word| word.to_be_bytes()).take(w));
        }
        data
    };
    let picture = Gray {
        width: w,
        height: h,
        data,
    };
    Ok((picture, area, width, height))
}

struct Strip {
    image: Image,
    scale: f32,
    x: i32,
    y: i32,
}

fn resample(source: &[f32], from: usize, to: usize) -> Vec<f32> {
    let ratio = from as f32 / to as f32;
    let spread = ratio.max(1.0);
    let reach = 3.0 * spread;
    let rows = source.len() / from;
    let mut out = vec![0.0; to * rows];
    let sinc = |x: f32| {
        let x = x * std::f32::consts::PI;
        if x.abs() < 1e-4 { 1.0 } else { x.sin() / x }
    };
    let mut weights = vec![];
    for n in 0..to {
        let center = (n as f32 + 0.5) * ratio - 0.5;
        let first = (center - reach).ceil() as isize;
        let last = (center + reach).floor() as isize;
        weights.clear();
        weights.extend((first..=last).map(|i| {
            let d = (i as f32 - center) / spread;
            sinc(d) * sinc(d / 3.0)
        }));
        let sum: f32 = weights.iter().sum();
        for row in 0..rows {
            let line = &source[row * from..][..from];
            let value: f32 = (first..=last)
                .zip(&weights)
                .map(|(i, w)| line[i.clamp(0, from as isize - 1) as usize] * w)
                .sum();
            out[n * rows + row] = value / sum;
        }
    }
    out
}

fn strip(picture: &Gray, line: &Line, target: f32) -> Result<Strip> {
    let tall = line.area.height();
    let pad = (tall / 5).max(2);
    let area = Rect {
        x0: (line.area.x0 - pad).max(0),
        y0: line.area.y0 - pad,
        x1: (line.area.x1 + pad).min(picture.width as i32),
        y1: line.area.y1 + pad,
    };
    let (w, h) = (area.width() as usize, area.height() as usize);
    let drops: Vec<f32> = (0..w)
        .map(|x| line.drop_at(area.x0 as f32 + x as f32))
        .collect();
    let last = picture.height as i32 - 1;
    let mut cut = Vec::with_capacity(w * h);
    for y in 0..h {
        for (x, drop) in drops.iter().enumerate() {
            let at = (area.y0 + y as i32) as f32 + drop;
            let (above, share) = (at.floor(), at - at.floor());
            let pixel = |row: i32| {
                let row = row.clamp(0, last) as usize * picture.width;
                f32::from(picture.data[row + area.x0 as usize + x])
            };
            let mut value = pixel(above as i32);
            if share > 0.0 {
                value += share * (pixel(above as i32 + 1) - value);
            }
            cut.push(value.round() as u8);
        }
    }
    let mut histogram = [0_usize; 256];
    for &v in &cut {
        histogram[v as usize] += 1;
    }
    let level = |share: usize| {
        let mut seen = 0;
        let goal = w * h * share / 200;
        histogram
            .iter()
            .position(|&n| {
                seen += n;
                seen > goal
            })
            .unwrap_or(255) as i32
    };
    let (low, ground, high) = (level(3), level(100), level(197));
    // A textured border just outside the row can fuse a whole word into one glyph.
    for y in (0..pad as usize).chain(h - pad as usize..h) {
        let row = &mut cut[y * w..][..w];
        if w >= 32 && row.windows(3).filter(|p| p[0].abs_diff(p[2]) > 24).count() * 10 > w * 7 {
            row.fill(ground as u8);
        }
    }
    let light = high - ground > ground - low;
    let range = if light { high - ground } else { ground - low }.max(24);
    let scale = (target / tall as f32).clamp(0.1, 6.0);
    let ink: Vec<f32> = cut
        .iter()
        .map(|&v| {
            let v = i32::from(v);
            let ink = if light { v - ground } else { ground - v };
            (ink * 255 / range).clamp(0, 255) as f32
        })
        .collect();
    let (wide, high) = (
        ((w as f32 * scale).round() as usize).clamp(1, 32000),
        ((h as f32 * scale).round() as usize).max(1),
    );
    let ink = resample(&ink, w, wide);
    let ink = resample(&ink, h, high);
    let strip = Image::pixels(wide, high, |x, y| {
        255 - ink[y * wide + x].round().clamp(0.0, 255.0) as u8
    })?;
    // SAFETY: the strip owns a valid eight-bit image for the border operation.
    let image = unsafe { Image::owned(pixAddBorder(strip.0, BORDER, 255))? };
    Ok(Strip {
        image,
        scale,
        x: area.x0,
        y: area.y0,
    })
}

impl Tesseract {
    pub(crate) fn line(&mut self, picture: &Gray, line: &Line) -> Result<Vec<Word>> {
        let mut best = (-1.0, vec![]);
        for target in [34.0, 46.0, 27.0] {
            let mut words = self.attempt(picture, line, target)?;
            script::settle(words.iter_mut().map(|word| &mut word.text));
            let size = |w: &Word| w.text.chars().count() as f32;
            let total = words.iter().map(size).sum::<f32>().max(1.0);
            let sum = |w: &Word| w.confidence.unwrap_or_default() * size(w);
            let score = words.iter().map(sum).sum::<f32>() / total;
            if score > best.0 {
                best = (score, words);
            }
            if best.0 >= 75.0 {
                break;
            }
        }
        let mut words = best.1;
        if line.slope == 0.0
            && weak_initial(&words)
            && let Some(bounds) = small_row(&words)
            && let Ok(mut retry) = self.retry_initial(picture, bounds)
            && recovered(&words, &retry.words)
        {
            words[0] = retry.words.remove(0);
        }
        Ok(words)
    }

    fn retry_initial(&mut self, picture: &Gray, area: Region) -> Result<Page> {
        ensure!(
            (area.x + area.width) as usize <= picture.width
                && (area.y + area.height) as usize <= picture.height,
            "row outside picture"
        );
        let start = area.y as usize * picture.width + area.x as usize;
        let mut crop = Image::pixels(area.width as usize, area.height as usize, |x, y| {
            picture.data[start + y * picture.width + x]
        })?;
        crop.normalize_polarity()?;
        self.enlarge_row(&crop, area)
    }

    fn attempt(&mut self, picture: &Gray, line: &Line, target: f32) -> Result<Vec<Word>> {
        let strip = strip(picture, line, target)?;
        let api = self.0.as_ptr();
        // SAFETY: as in Engine::read. The strip outlives the recognition.
        let tsv = unsafe {
            TessBaseAPISetVariable(api, c"tessedit_do_invert".as_ptr(), c"0".as_ptr());
            TessBaseAPISetPageSegMode(api, LINE);
            TessBaseAPISetImage2(api, strip.image.0);
            TessBaseAPISetSourceResolution(api, 300);
            let text = if TessBaseAPIRecognize(api, null_mut()) == 0 {
                TessBaseAPIGetTsvText(api, 0)
            } else {
                null_mut()
            };
            TessBaseAPIClear(api);
            ensure!(!text.is_null(), "OCR failed");
            let tsv = CStr::from_ptr(text).to_string_lossy().into_owned();
            TessDeleteText(text);
            tsv
        };
        let mut words = pages_from_tsv(&tsv, "ocr")?
            .pop()
            .map(|page| page.words)
            .unwrap_or_default();
        for word in &mut words {
            let place = |n: f32, start: i32| (n - BORDER as f32) / strip.scale + start as f32;
            let (x1, y1) = (
                place(word.x + word.width, strip.x),
                place(word.y + word.height, strip.y),
            );
            word.x = place(word.x, strip.x);
            word.y = place(word.y, strip.y);
            word.width = x1 - word.x;
            word.height = y1 - word.y;
            let lean = line.slope.abs() * word.width;
            word.y += line.drop_at(word.x + word.width / 2.0) - lean / 2.0;
            word.height += lean;
        }
        Ok(words)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn recovery_requires_a_better_initial_and_the_same_remaining_text() {
        let word = |text: &str, score| Word {
            text: text.into(),
            confidence: Some(score),
            x: 0.0,
            y: 0.0,
            width: 10.0,
            height: 18.0,
            line: 1,
        };
        let mut initial = [word("ở", 54.0), word("đây", 93.0), word("có", 93.0)];
        initial[1].x = 15.0;
        assert!(weak_initial(&initial));
        initial[1].x = 35.0;
        assert!(!weak_initial(&initial));
        let row = [word(" đây", 27.0), word("có", 93.0)];
        let mut retry = [word("Ở", 83.0), word("đây", 93.0), word("có", 93.0)];
        assert!(recovered(&row, &retry));
        assert!(recovered(&initial, &retry));
        retry[0] = word("A", 93.0);
        assert!(!recovered(&initial, &retry));
        retry[0] = word("?", 93.0);
        assert!(!recovered(&row, &retry));
        retry[0] = word("A", 11.0);
        assert!(!recovered(&row, &retry));
        retry[0] = word("A", 93.0);
        retry[2] = word("cơ", 94.0);
        assert!(!recovered(&row, &retry));
    }
}
