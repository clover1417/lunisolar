mod layout;
mod live;
mod media;
mod recognizer;
mod script;

pub use live::{Event, live};

use anyhow::{Context, Result, bail, ensure};
use serde::Serialize;
use std::env;
use std::path::{Path, PathBuf};
use std::str::FromStr;

#[derive(Clone, Copy, Debug)]
pub struct Region {
    pub x: u32,
    pub y: u32,
    pub width: u32,
    pub height: u32,
}

impl FromStr for Region {
    type Err = anyhow::Error;

    fn from_str(src: &str) -> Result<Self> {
        let parts = src
            .split(',')
            .map(str::parse)
            .collect::<Result<Vec<u32>, _>>()?;
        let [x, y, width, height] = *parts.as_slice() else {
            bail!("expected x,y,width,height in pixels");
        };
        ensure!(
            width > 0 && height > 0,
            "region must have positive dimensions"
        );
        Ok(Self {
            x,
            y,
            width,
            height,
        })
    }
}

#[derive(Default)]
pub struct Query {
    pub page: Option<u32>,
    pub at: Option<f64>,
    pub region: Option<Region>,
}

#[derive(Clone, Debug, Serialize)]
pub struct Word {
    pub text: String,
    pub x: f32,
    pub y: f32,
    pub width: f32,
    pub height: f32,
    /// Recognition score from 0 to 100; absent for native text.
    pub confidence: Option<f32>,
    pub line: u32,
}

#[derive(Clone, Debug, Serialize)]
pub struct Page {
    pub page: u32,
    pub source: &'static str,
    pub width: f32,
    pub height: f32,
    pub words: Vec<Word>,
    pub text: String,
}

#[derive(Clone, Debug, Serialize)]
pub struct Cue {
    pub start_ms: u64,
    pub end_ms: u64,
    pub text: String,
}

#[derive(Clone, Debug, Serialize)]
pub struct Document {
    pub source: &'static str,
    pub text: String,
    pub pages: Vec<Page>,
    pub cues: Vec<Cue>,
}

impl Document {
    pub fn pages(source: &'static str, pages: Vec<Page>) -> Self {
        let text = pages
            .iter()
            .map(|page| page.text.as_str())
            .collect::<Vec<_>>()
            .join("\n\n");
        Self {
            source,
            text,
            pages,
            cues: vec![],
        }
    }
}

fn default_model(needs_positions: bool) -> Result<PathBuf> {
    if let Some(path) = env::var_os("LUNAR_OCR_MODEL") {
        return Ok(PathBuf::from(path));
    }
    let mut bases = Vec::new();
    if let Some(data) = env::var_os("XDG_DATA_HOME")
        .map(PathBuf::from)
        .filter(|p| p.is_absolute())
        .or_else(|| env::var_os("HOME").map(|h| PathBuf::from(h).join(".local/share")))
    {
        bases.push(data);
    }
    if let Some(prefix) = env::current_exe()?.parent().and_then(Path::parent) {
        bases.push(prefix.join("share"));
        if !needs_positions && prefix.join("lib/lunar-text/ocr/llama-mtmd-cli").is_file() {
            for base in &bases {
                let dir = base.join("lunar-text/models/glm-ocr");
                let model = dir.join("GLM-OCR-Q8_0.gguf");
                if model.is_file() && dir.join("mmproj-GLM-OCR-Q8_0.gguf").is_file() {
                    return Ok(model);
                }
            }
        }
    }
    let dirs = env::var_os("XDG_DATA_DIRS")
        .filter(|s| !s.is_empty())
        .unwrap_or_else(|| "/usr/local/share:/usr/share".into());
    bases.extend(env::split_paths(&dirs).filter(|p| p.is_absolute()));
    bases.into_iter().map(|base| base.join("lunar-text/models/lunar.traineddata")).find(|path| path.is_file())
        .context("missing lunar-text/models/lunar.traineddata, install the lunar-ocr-data package or set LUNAR_OCR_MODEL")
}

#[derive(Default)]
pub struct Reader {
    model: Option<PathBuf>,
    engine: Option<recognizer::Engine>,
}

impl Reader {
    pub fn with_model(model: PathBuf) -> Self {
        Self {
            model: Some(model),
            engine: None,
        }
    }

    pub fn image(&mut self, encoded: &[u8], region: Option<Region>) -> Result<Page> {
        if self.engine.is_none() {
            let path = match &self.model {
                Some(path) => path.clone(),
                None => default_model(false)?,
            };
            self.engine = Some(recognizer::Engine::open(&path)?);
        }
        self.engine.as_mut().unwrap().read(encoded, region)
    }

    pub fn file(&mut self, path: &Path, query: &Query) -> Result<Document> {
        media::extract(self, path, query)
    }
}

// Poppler and Tesseract both emit this layout. Their line numbers can restart
// inside a block; a level-4 record marks the next physical line.
fn pages_from_tsv(tsv: &str, source: &'static str) -> Result<Vec<Page>> {
    let mut pages = vec![];
    let mut line = 0;
    for row in tsv.lines() {
        let cells = row.splitn(12, '\t').collect::<Vec<_>>();
        let [level, page, _, _, _, _, x, y, width, height, score, text] = *cells.as_slice() else {
            continue;
        };
        match level {
            "1" => {
                pages.push(Page {
                    page: page.parse()?,
                    source,
                    width: width.parse()?,
                    height: height.parse()?,
                    words: vec![],
                    text: String::new(),
                });
                line = 0;
            }
            "4" => line += 1,
            "5" if !text.trim().is_empty() => {
                let page = pages.last_mut().context("word before page header")?;
                if let Some(prev) = page.words.last() {
                    page.text.push(if prev.line == line { ' ' } else { '\n' });
                }
                page.text.push_str(text);
                page.words.push(Word {
                    text: text.into(),
                    x: x.parse()?,
                    y: y.parse()?,
                    width: width.parse()?,
                    height: height.parse()?,
                    confidence: (source == "ocr")
                        .then(|| score.parse::<f32>())
                        .transpose()?,
                    line,
                });
            }
            _ => {}
        }
    }
    Ok(pages)
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn region_validation() {
        for s in ["-1,2,1,1", "0,0,0,1", "0,0,1", "0,0,1,1,1", "1,2,1,0"] {
            assert!(s.parse::<Region>().is_err());
        }
        assert_eq!("2,8,20,3".parse::<Region>().unwrap().width, 20);
    }

    #[test]
    fn tsv_keeps_accents_punctuation_and_case() {
        let doc = "1\t1\t0\t0\t0\t0\t0\t0\t100\t80\t-1\t###PAGE###\n\
                   4\t1\t0\t0\t0\t0\t0\t0\t10\t8\t-1\t\n\
                   5\t1\t0\t0\t0\t0\t1\t1\t1\t2\t98.4\tẢnh:\n\
                   5\t1\t0\t0\t0\t1\t3\t1\t1\t2\t90.5\tABC_1!\n\
                   4\t1\t0\t0\t0\t0\t0\t0\t10\t8\t-1\t\n\
                   5\t1\t0\t0\t0\t0\t2\t4\t1\t2\t73.5\t終わり";
        let page = pages_from_tsv(doc, "ocr").unwrap().remove(0);
        assert_eq!(page.text, "Ảnh: ABC_1!\n終わり");
        assert_eq!(page.words[1].confidence, Some(90.5));
        assert_eq!(page.words[2].line, 2);
    }
}
