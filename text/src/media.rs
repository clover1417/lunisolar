use crate::{Cue, Document, Query, Reader, pages_from_tsv};
use anyhow::{Context, Result, bail, ensure};
use std::collections::HashMap;
use std::fs::File;
use std::io::Read;
use std::path::Path;
use std::process::{Command, Stdio};

const MAX_TEXT: u64 = 64 << 20;
const MAX_FRAME: u64 = 128 << 20;

fn output(cmd: &mut Command, limit: u64) -> Result<Vec<u8>> {
    let name = cmd.get_program().to_string_lossy().into_owned();
    let mut child = cmd
        .stdin(Stdio::null())
        .stdout(Stdio::piped())
        .spawn()
        .with_context(|| format!("cannot start {name}"))?;
    let mut data = vec![];
    let result = child
        .stdout
        .take()
        .context("missing child stdout")?
        .take(limit + 1)
        .read_to_end(&mut data);
    if result.is_err() || data.len() as u64 > limit {
        let _ = child.kill();
    }
    let status = child.wait()?;
    result?;
    ensure!(data.len() as u64 <= limit, "{name} output too large");
    ensure!(status.success(), "{name} failed ({status})");
    Ok(data)
}

fn page_range(cmd: &mut Command, page: Option<u32>) -> Result<()> {
    if let Some(page) = page {
        ensure!(page > 0, "page numbers begin at 1");
        let n = page.to_string();
        cmd.args(["-f", &n, "-l", &n]);
    }
    Ok(())
}

const MAX_PDF_SIDE: u32 = 2400;

// Avoid interpolating an existing full-page scan. Rendering the PDF itself
// still applies its rotation, crop and masks. Small logos do not set the DPI.
fn scan_sizes(path: &Path, page: Option<u32>, pages: &[crate::Page]) -> Result<HashMap<u32, u32>> {
    let mut cmd = Command::new("pdfimages");
    cmd.arg("-list").stderr(Stdio::null());
    page_range(&mut cmd, page)?;
    let list = String::from_utf8(output(cmd.arg(path), MAX_TEXT)?)?;
    let mut sizes = HashMap::new();
    for row in list.lines() {
        let fields = row.split_whitespace().collect::<Vec<_>>();
        let [
            number,
            _,
            "image",
            width,
            height,
            _,
            _,
            _,
            _,
            _,
            _,
            _,
            x_ppi,
            y_ppi,
            ..,
        ] = *fields.as_slice()
        else {
            continue;
        };
        let number = number.parse::<u32>()?;
        let Ok(index) = pages.binary_search_by_key(&number, |p| p.page) else {
            continue;
        };
        let p = &pages[index];
        let (w, h) = (width.parse::<u32>()?, height.parse::<u32>()?);
        let (x, y) = (x_ppi.parse::<f32>()?, y_ppi.parse::<f32>()?);
        let covers = |a: f32, b: f32| (a - b).abs() <= 0.02 * b;
        if covers(72.0 * w as f32 / x, p.width) && covers(72.0 * h as f32 / y, p.height) {
            let side = w.max(h).clamp(1, MAX_PDF_SIDE);
            sizes
                .entry(number)
                .and_modify(|s: &mut u32| *s = (*s).max(side))
                .or_insert(side);
        }
    }
    Ok(sizes)
}

fn pdf(reader: &mut Reader, path: &Path, page: Option<u32>) -> Result<Document> {
    let mut cmd = Command::new("pdftotext");
    cmd.args(["-enc", "UTF-8", "-tsv"]);
    page_range(&mut cmd, page)?;
    let tsv = String::from_utf8(output(cmd.arg(path).arg("-"), MAX_TEXT)?)?;
    let mut pages = pages_from_tsv(&tsv, "pdf")?;
    ensure!(!pages.is_empty(), "no PDF pages found");
    if pages.iter().all(|p| !p.words.is_empty()) {
        return Ok(Document::pages("pdf", pages));
    }
    let sizes = scan_sizes(path, page, &pages).unwrap_or_default();
    for p in pages.iter_mut().filter(|p| p.words.is_empty()) {
        let n = p.page.to_string();
        let side = sizes
            .get(&p.page)
            .copied()
            .unwrap_or(MAX_PDF_SIDE)
            .to_string();
        let image = output(
            Command::new("pdftoppm")
                .args([
                    "-f",
                    &n,
                    "-l",
                    &n,
                    "-scale-to",
                    &side,
                    "-singlefile",
                    "-gray",
                ])
                .arg(path),
            MAX_FRAME,
        )?;
        let mut scan = reader.image(&image, None)?;
        // Map OCR pixels back to PDF points so mixed documents share one unit.
        let (sx, sy) = (p.width / scan.width, p.height / scan.height);
        for word in &mut scan.words {
            word.x *= sx;
            word.y *= sy;
            word.width *= sx;
            word.height *= sy;
        }
        p.source = "ocr";
        p.text = scan.text;
        p.words = scan.words;
    }
    Ok(Document::pages("pdf", pages))
}

fn timestamp(s: &str) -> Result<u64> {
    let (time, fraction) = s
        .trim()
        .split_once([',', '.'])
        .context("missing cue fraction")?;
    ensure!((1..=3).contains(&fraction.len()), "invalid cue fraction");
    let ms = fraction.parse::<u64>()? * 10u64.pow(3 - fraction.len() as u32);
    let mut p = time.rsplit(':');
    let secs = p.next().context("missing seconds")?.parse::<u64>()?;
    let m = p.next().context("missing minutes")?.parse::<u64>()?;
    let h = p.next().unwrap_or("0").parse::<u64>()?;
    ensure!(
        p.next().is_none() && h <= 999999 && m < 60 && secs < 60,
        "invalid cue time"
    );
    Ok(((h * 60 + m) * 60 + secs) * 1000 + ms)
}

fn decode_subtitles(s: &str) -> Result<Document> {
    let mut lines = s.trim_start_matches('\u{feff}').lines();
    let mut cues = vec![];
    while let Some(first) = lines.find(|l| !l.trim().is_empty()) {
        let mut block = lines.by_ref().take_while(|l| !l.trim().is_empty());
        if matches!(
            first.split_whitespace().next(),
            Some("WEBVTT" | "NOTE" | "STYLE" | "REGION")
        ) {
            block.for_each(drop);
            continue;
        }
        let row = if first.contains("-->") {
            first
        } else {
            block.next().context("missing subtitle timing")?
        };
        let (start, end) = row.split_once("-->").context("bad cue")?;
        let end = end.split_whitespace().next().context("missing end time")?;
        let (start_ms, end_ms) = (timestamp(start)?, timestamp(end)?);
        ensure!(end_ms >= start_ms, "invalid subtitle duration");
        let text = block.collect::<Vec<_>>().join("\n");
        if !text.is_empty() {
            cues.push(Cue {
                start_ms,
                end_ms,
                text,
            });
        }
    }
    let text = cues
        .iter()
        .map(|cue| cue.text.as_str())
        .collect::<Vec<_>>()
        .join("\n");
    Ok(Document {
        source: "subtitles",
        text,
        pages: vec![],
        cues,
    })
}

fn ffmpeg() -> Command {
    let mut cmd = Command::new("ffmpeg");
    cmd.args([
        "-nostdin",
        "-loglevel",
        "error",
        "-protocol_whitelist",
        "file",
        "-threads",
        "2",
    ]);
    cmd
}

fn subtitles(path: &Path, optional: bool) -> Result<Document> {
    let mut cmd = ffmpeg();
    cmd.arg("-i")
        .arg(path)
        .args(["-map", "0:s:0", "-c:s", "srt", "-f", "srt", "pipe:1"]);
    if optional {
        cmd.stderr(Stdio::null());
    }
    decode_subtitles(&String::from_utf8(output(&mut cmd, MAX_TEXT)?)?)
}

fn plain_text(path: &Path) -> Result<String> {
    let mut bytes = Vec::new();
    File::open(path)?
        .take(MAX_TEXT + 1)
        .read_to_end(&mut bytes)?;
    ensure!(bytes.len() as u64 <= MAX_TEXT, "text too large");
    if let [a, b, rest @ ..] = bytes.as_slice()
        && matches!((*a, *b), (0xff, 0xfe) | (0xfe, 0xff))
    {
        let (pairs, tail) = rest.as_chunks::<2>();
        ensure!(tail.is_empty(), "incomplete UTF-16 code unit");
        let decode = if *a == 0xff {
            u16::from_le_bytes
        } else {
            u16::from_be_bytes
        };
        let units = pairs.iter().copied().map(decode);
        return Ok(char::decode_utf16(units).collect::<Result<String, _>>()?);
    }
    let mut text = String::from_utf8(bytes)?;
    if text.starts_with('\u{feff}') {
        text.remove(0);
    }
    Ok(text)
}

fn frame(path: &Path, seconds: Option<f64>) -> Result<Vec<u8>> {
    let mut cmd = ffmpeg();
    if let Some(seconds) = seconds {
        ensure!(seconds.is_finite() && seconds >= 0.0, "invalid timestamp");
        cmd.arg("-ss").arg(seconds.to_string());
    }
    cmd.arg("-i").arg(path).args([
        "-map",
        "0:v:0",
        "-frames:v",
        "1",
        "-f",
        "image2pipe",
        "-pix_fmt",
        "gray",
        "-c:v",
        "pgm",
        "pipe:1",
    ]);
    let bytes = output(&mut cmd, MAX_FRAME)?;
    ensure!(!bytes.is_empty(), "no frame at the requested time");
    Ok(bytes)
}

pub(crate) fn extract(reader: &mut Reader, path: &Path, query: &Query) -> Result<Document> {
    let name = path;
    let path = name
        .canonicalize()
        .with_context(|| format!("cannot open {}", name.display()))?;
    ensure!(
        path.is_file(),
        "expected a regular file: {}",
        path.display()
    );
    let ext = name
        .extension()
        .or_else(|| path.extension())
        .unwrap_or_default()
        .to_string_lossy()
        .to_ascii_lowercase();
    let ext = ext.as_str();
    if ext == "pdf" {
        ensure!(
            query.at.is_none() && query.region.is_none(),
            "use --page with PDFs"
        );
        return pdf(reader, &path, query.page);
    }
    ensure!(query.page.is_none(), "--page requires a PDF");
    if matches!(ext, "srt" | "ass" | "ssa" | "vtt" | "webvtt") {
        ensure!(
            query.at.is_none() && query.region.is_none(),
            "subtitles have no image geometry"
        );
        return if matches!(ext, "srt" | "vtt" | "webvtt") {
            decode_subtitles(&plain_text(&path)?)
        } else {
            subtitles(&path, false)
        };
    }
    if matches!(ext, "txt" | "md" | "csv" | "tsv" | "log") {
        ensure!(
            query.at.is_none() && query.region.is_none(),
            "plain text has no image geometry"
        );
        return Ok(Document {
            source: "text",
            text: plain_text(&path)?,
            pages: vec![],
            cues: vec![],
        });
    }
    let video = matches!(
        ext,
        "mp4"
            | "mkv"
            | "webm"
            | "mov"
            | "m4v"
            | "avi"
            | "wmv"
            | "mpeg"
            | "mpg"
            | "ts"
            | "m2ts"
            | "ogv"
            | "flv"
            | "3gp"
    );
    if video
        && query.at.is_none()
        && query.region.is_none()
        && let Ok(doc) = subtitles(&path, true)
        && !doc.cues.is_empty()
    {
        return Ok(doc);
    }
    let image =
        if video || query.at.is_some() || matches!(ext, "heic" | "heif" | "avif" | "jxl" | "ico") {
            frame(&path, query.at)?
        } else {
            let mut bytes = vec![];
            File::open(&path)?
                .take(MAX_FRAME + 1)
                .read_to_end(&mut bytes)?;
            if bytes.len() as u64 > MAX_FRAME {
                bail!("input exceeds 128 MiB");
            }
            bytes
        };
    let page = reader.image(&image, query.region)?;
    Ok(Document::pages(
        if video || query.at.is_some() {
            "frame"
        } else {
            "ocr"
        },
        vec![page],
    ))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn cue_time() {
        assert_eq!(timestamp("01:00:02,330").unwrap(), 3602330);
        assert_eq!(timestamp("00:30.5").unwrap(), 30500);
        assert_eq!(timestamp("00:30.05").unwrap(), 30050);
        assert!(timestamp("01:99:02,330").is_err());
        assert!(timestamp("500000000000000000:00:00,000").is_err());
        assert!(timestamp("0:1:2:3.000").is_err());
        assert!(timestamp("00:00.1234").is_err());
    }

    #[test]
    fn webvtt_notes_and_settings() {
        let s = "\u{feff}WEBVTT\n\nNOTE abc\nxyz\n \nscene 1\n00:00.200 --> 00:00.800 align:left\nĐà Nẵng";
        let d = decode_subtitles(s).unwrap();
        assert_eq!(d.text, "Đà Nẵng");
        assert_eq!(d.cues[0].start_ms, 200);
        assert_eq!(d.cues[0].end_ms, 800);
        assert!(decode_subtitles("00:01.000 --> 00:00.500\ninvalid").is_err());
    }

    #[test]
    fn preserving_lines() {
        let d = decode_subtitles("1\r\n00:00:00,150 --> 00:00:01,100\r\n日本語\r\nTiếng Việt\r\n\r\n2\r\n00:00:01,100 --> 00:00:02,000\r\nOK").unwrap();
        assert_eq!(d.cues[1].start_ms, 1100);
        assert_eq!(d.text, "日本語\nTiếng Việt\nOK");
        assert!(d.pages.is_empty());
    }
}
