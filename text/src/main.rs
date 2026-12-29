use anyhow::{Context, Result, ensure};
use clap::Parser;
use lunar_text::{Document, Event, Query, Reader, Region};
use std::io::{self, Read, Write};
use std::path::{Path, PathBuf};
use std::sync::mpsc;

#[derive(Parser)]
#[command(version, about)]
struct Args {
    /// Image, PDF, video, subtitle or text file. Use - for encoded image bytes.
    file: PathBuf,
    /// Return word coordinates and subtitle times as JSON.
    #[arg(long)]
    json: bool,
    /// Report words line by line as JSON while reading. Standard input takes x,y,w,h
    /// rows that name the area to read first.
    #[arg(long, conflicts_with_all = ["json", "at", "page"])]
    live: bool,
    /// Extract this video frame (seconds), ignoring embedded subtitles.
    #[arg(long, value_name = "SECONDS", conflicts_with = "page")]
    at: Option<f64>,
    /// Select one PDF page, numbered from 1.
    #[arg(long, value_name = "N", conflicts_with = "region")]
    page: Option<u32>,
    /// Read only this rectangle, in source pixels.
    #[arg(long, value_name = "X,Y,W,H")]
    region: Option<Region>,
    /// Use one local .traineddata or GLM-OCR .gguf model.
    #[arg(long, value_name = "PATH")]
    model: Option<PathBuf>,
}

fn encoded(input: impl Read) -> Result<Vec<u8>> {
    const LIMIT: u64 = 128 << 20;
    let mut bytes = Vec::new();
    input.take(LIMIT + 1).read_to_end(&mut bytes)?;
    ensure!(bytes.len() as u64 <= LIMIT, "input exceeds 128 MiB");
    Ok(bytes)
}

fn main() -> Result<()> {
    let args = Args::parse();
    if args.live {
        return live(&args.file, args.region, args.model);
    }
    let mut reader = args.model.map(Reader::with_model).unwrap_or_default();
    let query = Query {
        page: args.page,
        at: args.at,
        region: args.region,
    };
    let document = if args.file.as_os_str() == "-" {
        ensure!(
            args.page.is_none() && args.at.is_none(),
            "stdin accepts an encoded image"
        );
        let encoded = encoded(io::stdin().lock())?;
        Document::pages("ocr", vec![reader.image(&encoded, args.region)?])
    } else {
        reader.file(&args.file, &query)?
    };
    let mut out = io::stdout().lock();
    if args.json {
        serde_json::to_writer(&mut out, &document)?;
        writeln!(out)?;
    } else {
        out.write_all(document.text.as_bytes())?;
        if !document.text.ends_with('\n') && !document.text.is_empty() {
            writeln!(out)?;
        }
    }
    Ok(())
}

fn live(file: &Path, region: Option<Region>, model: Option<PathBuf>) -> Result<()> {
    let source =
        std::fs::File::open(file).with_context(|| format!("cannot read {}", file.display()))?;
    let image = encoded(source)?;
    let (wish, wishes) = mpsc::channel();
    std::thread::spawn(move || {
        for row in io::stdin().lines().map_while(Result::ok) {
            if wish.send(row.parse::<Region>().ok()).is_err() {
                break;
            }
        }
    });
    let mut out = io::stdout().lock();
    lunar_text::live(&image, region, model, wishes, |event: Event| {
        serde_json::to_writer(&mut out, &event)?;
        writeln!(out)?;
        out.flush()?;
        Ok(())
    })
}
