use super::{
    Browser, Settings, clip, kind,
    transport::{ACCENT, QUIET},
};
use crossterm::{
    cursor::MoveTo,
    event, queue,
    style::{Color, Print, ResetColor, SetBackgroundColor, SetForegroundColor},
    terminal::Clear,
};
use std::{
    io::{self, Read, Write},
    path::{Path, PathBuf},
    process::{Command, Stdio},
    thread,
    time::{Duration, Instant},
};

pub(super) fn columns(width: usize, height: u16) -> usize {
    if width >= 56 && height >= 11 {
        (width * 3 / 5).min(110)
    } else {
        0
    }
}

pub(super) fn show(path: &Path, name: &str, width: usize, height: u16) -> io::Result<()> {
    let w = columns(width, height);
    if w == 0 || !path.is_file() || kind(path) == "File" || event::poll(Duration::from_millis(90))?
    {
        return Ok(());
    }
    let h = ((height as usize - 7) * 2).min(72);
    let x = width - w;
    let y = (height as usize - h / 2 - 1) / 2;
    let Some(mut out) = render(path, x, y, w, h / 2)? else {
        return Ok(());
    };
    let bytes = path.metadata().map(|m| m.len()).unwrap_or_default();
    let subtitle = format!(
        "{}   ·   {:.1} MB   ·   {}",
        kind(path),
        bytes as f64 / 1e6,
        name
    );
    queue!(
        out,
        ResetColor,
        MoveTo(x as u16, (y + h / 2 + 1) as u16),
        SetForegroundColor(QUIET),
        Print(clip(&subtitle, w)),
        ResetColor
    )?;
    let mut stdout = io::stdout().lock();
    stdout.write_all(&out)?;
    stdout.flush()
}

fn kitty() -> bool {
    std::env::var_os("KITTY_WINDOW_ID").is_some()
        && std::env::var_os("TMUX").is_none()
        && std::env::var_os("STY").is_none()
        && available("kitten")
}
fn available(name: &str) -> bool {
    std::env::var_os("PATH")
        .is_some_and(|p| std::env::split_paths(&p).any(|d| d.join(name).is_file()))
}
fn render(path: &Path, x: usize, y: usize, w: usize, rows: usize) -> io::Result<Option<Vec<u8>>> {
    let tty = crossterm::terminal::window_size()?;
    let kitty = kitty() && tty.width > 0 && tty.height > 0 && tty.columns > 0 && tty.rows > 0;
    let h = rows * 2;
    let mut cmd = Command::new("ffmpeg");
    cmd.args([
        "-nostdin",
        "-loglevel",
        "error",
        "-threads",
        "1",
        "-protocol_whitelist",
        "file",
        "-t",
        "10",
        "-i",
    ])
    .arg(path);
    let (pw, ph) = if kitty {
        (
            (w * tty.width as usize / tty.columns as usize).clamp(2, 1600),
            (h * tty.height as usize / 2 / tty.rows as usize).clamp(2, 1000),
        )
    } else {
        (w, h)
    };
    if kind(path) == "Audio" {
        cmd.args([
            "-filter_complex",
            &format!("showwavespic=s={pw}x{ph}:colors=0x8bd5ff:draw=full:scale=sqrt"),
        ]);
    } else if kitty {
        cmd.args([
            "-vf",
            &format!("scale={pw}:{ph}:force_original_aspect_ratio=decrease"),
        ]);
    } else {
        cmd.args(["-vf",&format!("scale={w}:{h}:force_original_aspect_ratio=decrease,pad={w}:{h}:(ow-iw)/2:(oh-ih)/2:color=0x11131b")]);
    }
    if kitty {
        cmd.args(["-c:v", "png", "-compression_level", "1"]);
    }
    let Ok(mut child) = cmd
        .args([
            "-frames:v",
            "1",
            "-threads",
            "1",
            "-pix_fmt",
            "rgb24",
            "-f",
            if kitty { "image2pipe" } else { "rawvideo" },
            "pipe:1",
        ])
        .stdin(Stdio::null())
        .stderr(Stdio::null())
        .stdout(Stdio::piped())
        .spawn()
    else {
        return Ok(None);
    };
    let mut pipe = child.stdout.take().unwrap();
    let reader = thread::spawn(move || {
        if kitty {
            let mut png = Vec::new();
            pipe.take(8 * 1024 * 1024).read_to_end(&mut png).ok()?;
            return (!png.is_empty()).then_some(png);
        }
        let mut data = vec![0; w * h * 3];
        pipe.read_exact(&mut data).ok().map(|_| data)
    });
    let start = Instant::now();
    while child.try_wait()?.is_none() {
        if start.elapsed() > Duration::from_secs(3)
            || event::poll(Duration::from_millis(15)).unwrap_or(true)
        {
            let _ = child.kill();
            let _ = child.wait();
            return Ok(None);
        }
    }
    let Ok(Some(data)) = reader.join() else {
        return Ok(None);
    };
    let color = |i: usize| Color::Rgb {
        r: data[i],
        g: data[i + 1],
        b: data[i + 2],
    };
    let mut out = Vec::with_capacity(w * h * 18);
    if kitty {
        let Ok(mut icat) = Command::new("kitten")
            .args([
                "icat",
                "--stdin=yes",
                "--transfer-mode=stream",
                "--passthrough=none",
                "--use-window-size",
                &format!("{},{},{},{}", tty.columns, tty.rows, tty.width, tty.height),
                "--place",
                &format!("{}x{}@{}x{}", w, h / 2, x, y),
            ])
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .stderr(Stdio::null())
            .spawn()
        else {
            return Ok(None);
        };
        if let Some(mut input) = icat.stdin.take() {
            let _ = input.write_all(&data);
        }
        if let Ok(result) = icat.wait_with_output()
            && result.status.success()
        {
            out.extend(result.stdout);
        }
    } else {
        for row in 0..h / 2 {
            queue!(out, MoveTo(x as u16, (y + row) as u16))?;
            let mut prev = None;
            for col in 0..w {
                let index = (2 * row * w + col) * 3;
                let pair = (color(index), color(index + w * 3));
                if prev != Some(pair) {
                    queue!(out, SetForegroundColor(pair.0), SetBackgroundColor(pair.1))?;
                    prev = Some(pair);
                }
                queue!(out, Print("▀"))?;
            }
        }
    }

    Ok(Some(out))
}
#[derive(Default)]
pub(super) struct Gallery {
    slots: Vec<(PathBuf, bool)>,
    start: usize,
    size: (usize, usize),
    pitch: (usize, usize),
    top: usize,
    pub cols: usize,
}
impl Gallery {
    pub fn available() -> bool {
        kitty() && available("ffmpeg")
    }
    pub fn reset(&mut self) {
        self.slots.clear()
    }
    pub fn hit(&self, x: u16, y: u16) -> Option<usize> {
        let (x, y) = (
            usize::from(x).checked_sub(2)?,
            usize::from(y).checked_sub(self.top)?,
        );
        let col = x / self.pitch.0;
        let idx = y / self.pitch.1 * self.cols + col;
        (col < self.cols && idx < self.slots.len()).then_some(self.start + idx)
    }
    pub fn paint(
        &mut self,
        browser: &Browser,
        settings: &Settings,
        width: usize,
        height: usize,
    ) -> io::Result<usize> {
        let count = browser.rows.len();
        self.cols = (width / 33).clamp(2, 5).min(count.max(1));
        let max_rows = (height / 10).clamp(1, 3);
        let rows = count.div_ceil(self.cols).clamp(1, max_rows);
        let cell = (width - 2) / self.cols;
        let tty = crossterm::terminal::window_size()?;
        let aspect = if tty.height > 0 && tty.columns > 0 {
            f64::from(tty.width) * f64::from(tty.rows)
                / (f64::from(tty.columns) * f64::from(tty.height))
        } else {
            0.5
        };
        let preferred = ((cell - 3) as f64 * aspect * 9. / 16.).ceil() as usize + 3;
        self.pitch = (cell, ((height - 4) / rows).min(preferred.max(7)));
        self.top = (height - rows * self.pitch.1) / 2;
        let (sx, sy) = self.pitch;
        let w = sx - 3;
        let h = sy - 3;
        let page = rows * self.cols;
        self.start = browser.selected / page * page;
        let entries: Vec<_> = browser
            .rows
            .iter()
            .skip(self.start)
            .take(page)
            .map(|&i| &browser.entries[i])
            .collect();
        let mut out = io::stdout().lock();
        if self.slots.is_empty()
            || self.size != (width, height)
            || !entries
                .iter()
                .map(|e| &e.path)
                .eq(self.slots.iter().map(|slot| &slot.0))
        {
            queue!(out, ResetColor, Clear(crossterm::terminal::ClearType::All))?;
            self.size = (width, height);
            self.slots = entries.iter().map(|e| (e.path.clone(), false)).collect();
        }
        let dir = clip(
            &browser.directory.to_string_lossy(),
            width.saturating_sub(22),
        );
        let counter = format!("{:>4} / {count}", (browser.selected + 1).min(count));
        queue!(
            out,
            MoveTo(2, 0),
            SetForegroundColor(QUIET),
            Print(dir),
            MoveTo((width - counter.len() - 2) as u16, 0),
            SetForegroundColor(ACCENT),
            Print(counter),
            ResetColor
        )?;
        let coords = |i| (2 + i % self.cols * sx, self.top + i / self.cols * sy);
        for (i, e) in entries.iter().enumerate() {
            let (x, y) = coords(i);
            let active = i + self.start == browser.selected;
            let icon = match kind(&e.path) {
                "Video" => "▶",
                "Audio" => "♫",
                "Image" => "◇",
                _ if e.folder => "▸",
                _ => "·",
            };
            queue!(
                out,
                MoveTo(x as u16, (y + h) as u16),
                SetForegroundColor(if active { ACCENT } else { QUIET }),
                Print(if active { "› " } else { "  " }),
                Print(icon),
                Print("  "),
                Print(clip(&e.name, w - 5)),
                ResetColor
            )?;
            if e.folder || kind(&e.path) == "File" {
                queue!(
                    out,
                    MoveTo((x + w / 2 - 2) as u16, (y + h / 2) as u16),
                    SetForegroundColor(QUIET),
                    Print(if e.folder { "╱╱" } else { "···" }),
                    ResetColor
                )?;
            }
        }
        queue!(
            out,
            MoveTo(1, (height - 1) as u16),
            Clear(crossterm::terminal::ClearType::CurrentLine),
            SetForegroundColor(QUIET),
            Print(clip(&browser.footer(true), width - 2)),
            ResetColor
        )?;
        out.flush()?;
        for i in 0..entries.len() {
            let idx = (i + browser.selected - self.start) % entries.len();
            let entry = &entries[idx];
            if self.slots[idx].1
                || entry.folder
                || !matches!(kind(&entry.path), "Image" | "Video" | "Audio")
                || !settings.active(if kind(&entry.path) == "Image" {
                    "image"
                } else {
                    "playback"
                })
            {
                continue;
            }
            if event::poll(Duration::ZERO)? {
                break;
            }
            let (x, y) = coords(idx);
            if let Some(data) = render(&entry.path, x, y, w, h)? {
                out.write_all(&data)?;
                out.flush()?;
                self.slots[idx].1 = true;
            }
        }
        Ok(page)
    }
}
