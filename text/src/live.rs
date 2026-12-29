use crate::{
    Region, Word, default_model,
    layout::{self, Line, Rect},
    recognizer::{self, Engine},
};
use anyhow::{Result, bail};
use serde::Serialize;
use std::{
    path::PathBuf,
    sync::{Mutex, mpsc},
    thread,
};

#[derive(Debug, Serialize)]
#[serde(untagged)]
pub enum Event {
    /// Where text was found, as x, y, width and height in source pixels, then the slope.
    /// The rows of a slanted line are measured at its middle.
    Found {
        width: i32,
        height: i32,
        lines: Vec<(i32, i32, i32, i32, f32)>,
    },
    Read {
        line: usize,
        words: Vec<Word>,
    },
    Done {
        done: bool,
    },
}

struct Queue {
    left: Vec<usize>,
    wish: Option<Rect>,
}

impl Queue {
    fn next(&mut self, lines: &[Line]) -> Option<usize> {
        let place = match self.wish {
            Some(w) => {
                let far = |r: &Rect| {
                    let x = (w.x0 - r.x1).max(r.x0 - w.x1).max(0);
                    let y = (w.y0 - r.y1).max(r.y0 - w.y1).max(0);
                    (x + y, r.y0, r.x0)
                };
                (0..self.left.len()).min_by_key(|&n| far(&lines[self.left[n]].bounds()))?
            }
            None if self.left.is_empty() => return None,
            None => 0,
        };
        Some(self.left.remove(place))
    }
}

fn keep(mut words: Vec<Word>) -> Vec<Word> {
    words.retain(|w| w.width <= 3.0 * w.height * w.text.chars().count() as f32);
    let score = |w: &Word| w.confidence.unwrap_or(100.0);
    let size = |w: &Word| w.text.chars().count();
    let total: usize = words.iter().map(size).sum();
    let mean = words.iter().map(|w| score(w) * size(w) as f32).sum::<f32>() / total.max(1) as f32;
    let letters = |c: &char| c.is_alphanumeric();
    let readable: usize = words
        .iter()
        .map(|w| w.text.chars().filter(letters).count())
        .sum();
    if mean < 40.0 || readable == 0 || (mean < 60.0 && readable * 2 < total) {
        return vec![];
    }
    let scrap = |w: &Word| size(w) <= 2 && score(w) < 60.0 && score(w) + 20.0 < mean;
    while words.last().is_some_and(scrap) {
        words.pop();
    }
    let first = words.iter().position(|w| !scrap(w)).unwrap_or(0);
    words.drain(..first);
    words.retain(|w| {
        size(w) > 1 || score(w) >= if w.text.is_ascii() { 35.0 } else { 60.0 } || mean < 75.0
    });
    words
}

fn listed(mut words: Vec<Word>, line: &Line) -> Vec<Word> {
    if let (Some(dot), Some(first)) = (line.bullet, words.first()) {
        let mark = Word {
            text: "\u{2022}".into(),
            x: dot.x0 as f32,
            y: line.area.y0 as f32,
            width: dot.width() as f32,
            height: line.area.height() as f32,
            confidence: None,
            ..first.clone()
        };
        words.insert(0, mark);
    }
    words
}

pub fn live(
    encoded: &[u8],
    region: Option<Region>,
    model: Option<PathBuf>,
    wishes: mpsc::Receiver<Option<Region>>,
    mut emit: impl FnMut(Event) -> Result<()>,
) -> Result<()> {
    let model = match model {
        Some(path) => path,
        None => default_model(true)?,
    };
    if model.extension().is_some_and(|ext| ext == "gguf") {
        bail!("this model reports no word positions");
    }
    let (picture, area, width, height) = recognizer::gray(encoded, region)?;
    let lines = layout::lines(&picture);
    let (left, top) = (area.x as i32, area.y as i32);
    emit(Event::Found {
        width,
        height,
        lines: lines
            .iter()
            .map(|line| {
                let r = &line.area;
                (r.x0 + left, r.y0 + top, r.width(), r.height(), line.slope)
            })
            .collect(),
    })?;
    let queue = Mutex::new(Queue {
        left: (0..lines.len()).collect(),
        wish: None,
    });
    let cores = thread::available_parallelism().map_or(1, |n| n.get());
    let workers = (cores / 2).clamp(1, 6).min(lines.len());
    thread::scope(|scope| {
        let (send, results) = mpsc::channel::<Result<(usize, Vec<Word>)>>();
        for _ in 0..workers {
            let send = send.clone();
            let (queue, lines, picture, model) = (&queue, &lines, &picture, &model);
            scope.spawn(move || {
                let mut engine = match Engine::open(model) {
                    Ok(Engine::Lstm(engine)) => engine,
                    Ok(_) => {
                        let _ =
                            send.send(Err(anyhow::anyhow!("this model reports no word positions")));
                        return;
                    }
                    Err(error) => {
                        let _ = send.send(Err(error));
                        return;
                    }
                };
                loop {
                    let Some(n) = queue.lock().unwrap().next(lines) else {
                        return;
                    };
                    let words = engine
                        .line(picture, &lines[n])
                        .map(|words| (n, listed(keep(words), &lines[n])));
                    if send.send(words).is_err() {
                        return;
                    }
                }
            });
        }
        drop(send);
        for result in results {
            while let Ok(wish) = wishes.try_recv() {
                queue.lock().unwrap().wish = wish.map(|r| Rect {
                    x0: r.x.min(width as u32) as i32 - left,
                    y0: r.y.min(height as u32) as i32 - top,
                    x1: r.x.saturating_add(r.width).min(width as u32) as i32 - left,
                    y1: r.y.saturating_add(r.height).min(height as u32) as i32 - top,
                });
            }
            let outcome = result.and_then(|(line, mut words)| {
                for word in &mut words {
                    word.x += left as f32;
                    word.y += top as f32;
                    word.line = line as u32 + 1;
                }
                emit(Event::Read { line, words })
            });
            if let Err(error) = outcome {
                queue.lock().unwrap().left.clear();
                bail!(error);
            }
        }
        Ok(())
    })?;
    emit(Event::Done { done: true })
}

#[cfg(test)]
mod tests {
    use super::*;

    fn line(x0: i32, y0: i32) -> Line {
        let area = Rect {
            x0,
            y0,
            x1: x0 + 100,
            y1: y0 + 20,
        };
        Line {
            area,
            slope: 0.0,
            bullet: None,
        }
    }

    fn word(text: &str, confidence: f32) -> Word {
        Word {
            text: text.into(),
            x: 0.0,
            y: 0.0,
            width: 1.0,
            height: 1.0,
            confidence: Some(confidence),
            line: 1,
        }
    }

    #[test]
    fn the_wanted_area_is_read_first() {
        let lines = [line(0, 0), line(0, 40), line(400, 300), line(400, 330)];
        let mut queue = Queue {
            left: vec![0, 1, 2, 3],
            wish: None,
        };
        assert_eq!(queue.next(&lines), Some(0));
        queue.wish = Some(Rect {
            x0: 410,
            y0: 335,
            x1: 420,
            y1: 340,
        });
        assert_eq!(queue.next(&lines), Some(3));
        assert_eq!(queue.next(&lines), Some(2));
        assert_eq!(queue.next(&lines), Some(1));
        assert_eq!(queue.next(&lines), None);
    }

    #[test]
    fn icons_and_noise_are_left_out() {
        let text = |words| keep(words).into_iter().map(|w| w.text).collect::<Vec<_>>();
        let row = vec![word("ı", 0.0), word("Freenet", 92.0), word("1.0", 90.0)];
        assert_eq!(text(row), ["Freenet", "1.0"]);
        assert_eq!(text(vec![word("m4", 81.0)]), ["m4"]);
        assert!(text(vec![word("%#", 90.0)]).is_empty());
        assert!(text(vec![word("qx", 12.0), word("wv", 20.0)]).is_empty());
        assert!(text(vec![word(".-...", 47.0), word("v.J1...", 40.0)]).is_empty());
        let mut track = word("ị", 91.0);
        (track.width, track.height) = (553.0, 21.0);
        assert!(text(vec![track]).is_empty());
    }
}
