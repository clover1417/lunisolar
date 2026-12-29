use crate::{
    cli::{View, size},
    config::Settings,
    host::remote,
};
use anyhow::{Context, Result, ensure};
use crossterm::{
    cursor::{Hide, MoveTo, Show},
    event::{
        self, DisableMouseCapture, Event, KeyCode, KeyEvent, KeyEventKind, KeyModifiers,
        MouseButton, MouseEventKind,
    },
    execute, queue,
    style::{Color, Print, ResetColor, SetForegroundColor},
    terminal::{self, Clear, ClearType, EnterAlternateScreen, LeaveAlternateScreen},
};
use std::{
    collections::HashSet,
    env, fs,
    io::{self, IsTerminal, Write},
    os::unix::process::ExitStatusExt,
    path::{Path, PathBuf},
    process::{Command, ExitStatus},
    sync::{
        LazyLock,
        atomic::{AtomicBool, Ordering},
    },
};
use unicode_width::UnicodeWidthChar;

#[path = "preview.rs"]
mod preview;
#[path = "transport.rs"]
mod transport;
static GRAPHICS_FAILED: AtomicBool = AtomicBool::new(false);

fn driver(term: &str, program: &str, multiplexed: bool) -> &'static str {
    if !multiplexed {
        if term.contains("kitty") || term.contains("ghostty") || program == "WezTerm" {
            return "kitty";
        }
        if term.contains("sixel") || term.starts_with("foot") {
            return "sixel";
        }
    }
    "tct"
}

fn supports_option(name: &str) -> bool {
    static OPTIONS: LazyLock<HashSet<String>> = LazyLock::new(|| {
        let Ok(info) = Command::new("mpv")
            .args(["--no-config", "--list-options"])
            .output()
        else {
            return HashSet::new();
        };
        String::from_utf8_lossy(&info.stdout)
            .lines()
            .filter_map(|line| line.split_ascii_whitespace().next()?.strip_prefix("--"))
            .filter(|key| {
                key.starts_with("vo-") || key.starts_with("play-dir") || *key == "input-ipc-client"
            })
            .map(str::to_owned)
            .collect()
    });
    OPTIONS.contains(name)
}

fn supports_size(output: &str) -> bool {
    // mpv validates driver-specific options before trying its --vo fallback list.
    ["width", "height"]
        .iter()
        .all(|axis| supports_option(&format!("vo-{output}-{axis}")))
}

fn kind(path: &Path) -> &'static str {
    match path
        .extension()
        .and_then(|s| s.to_str())
        .unwrap_or("")
        .to_ascii_lowercase()
        .as_str()
    {
        "png" | "jpg" | "jpeg" | "bmp" | "webp" | "gif" | "avif" | "heic" | "heif" | "jxl"
        | "tiff" | "tif" | "svg" | "ico" | "ppm" | "pgm" | "qoi" | "exr" | "apng" => "Image",
        "m4a" | "opus" | "mp3" | "flac" | "wav" | "ogg" | "oga" | "aac" | "aiff" | "alac"
        | "wma" | "ape" | "ac3" => "Audio",
        "mp4" | "mkv" | "mov" | "webm" | "ts" | "m2ts" | "m4v" | "avi" | "mpeg" | "mpg" | "ogv"
        | "wmv" | "flv" | "3gp" => "Video",
        _ => "File",
    }
}

fn player(config: &Settings, view: &View, paths: &[PathBuf]) -> Result<Command> {
    let mut options = view.playback(config.options(&view.profile)?)?;
    let output = env::var("LUNAR_TERM_DRIVER").unwrap_or_else(|_| {
        driver(
            &env::var("TERM").unwrap_or_default(),
            &env::var("TERM_PROGRAM").unwrap_or_default(),
            env::var_os("TMUX").is_some() || env::var_os("STY").is_some(),
        )
        .into()
    });
    ensure!(
        matches!(output.as_str(), "kitty" | "sixel" | "tct"),
        "LUNAR_TERM_DRIVER must be kitty, sixel or tct"
    );
    let output = if GRAPHICS_FAILED.load(Ordering::Relaxed) {
        "tct"
    } else {
        output.as_str()
    };
    if let Some(fit) = &view.fit {
        let (width, height) = size(fit)?;
        if output != "tct" && supports_size(output) {
            options.insert(format!("vo-{output}-width"), width.to_string());
            options.insert(format!("vo-{output}-height"), height.to_string());
        }
        // Both mpv's own fallback and our signal retry must preserve the viewport.
        if (output == "tct" || supports_size("tct"))
            && let Ok(dim) = terminal::window_size()
            && dim.width > 0
            && dim.height > 0
        {
            for (axis, pixels, total, cells) in [
                ("width", width, dim.width, dim.columns),
                ("height", height, dim.height, dim.rows),
            ] {
                let chars = (pixels * u32::from(cells) / u32::from(total))
                    .min(u32::from(cells))
                    .max(1);
                options.insert(format!("vo-tct-{axis}"), chars.to_string());
            }
        }
    }
    if interactive() && !paths.iter().any(|p| p == Path::new("-")) {
        transport::configure(&mut options, output);
    }
    let mut cmd = Command::new("mpv");
    cmd.args([
        "--no-config",
        "--image-display-duration=inf",
        "--save-position-on-quit=no",
    ]);
    for (key, value) in options {
        ensure!(
            key.starts_with(|c: char| c.is_ascii_alphabetic())
                && key.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'-'),
            "invalid player option: {key}"
        );
        // mpv 0.35 only has play-dir, which newer mpv deprecates.
        let key = if key == "play-direction"
            && !supports_option("play-direction")
            && supports_option("play-dir")
        {
            "play-dir"
        } else {
            &key
        };
        cmd.arg(format!("--{key}={value}"));
    }
    let driver = if output == "tct" {
        output.to_owned()
    } else {
        format!("{output},tct")
    };
    cmd.arg(format!("--vo={driver}"))
        .arg("--terminal=yes")
        .arg("--");
    for path in paths {
        let name = path.to_str().unwrap_or_default();
        if remote(name) {
            config.require("playback")?;
            config.require("streaming")?;
            if let Some(mut resolver) = config.provider("streaming")? {
                let response = resolver.arg(name).output()?;
                ensure!(response.status.success(), "stream resolver failed");
                let data = String::from_utf8(response.stdout)?;
                let url = data.trim();
                ensure!(remote(url), "resolver must return a supported URL");
                cmd.arg(url);
            } else {
                cmd.arg(path);
            }
        } else if name == "-" {
            config.require("playback")?;
            cmd.arg("-");
        } else {
            config.require(if kind(path) == "Image" {
                "image"
            } else {
                "playback"
            })?;
            ensure!(path.is_file(), "expected a media file: {}", path.display());
            cmd.arg(std::path::absolute(path)?);
        }
    }
    Ok(cmd)
}

fn interactive() -> bool {
    io::stdin().is_terminal() && io::stdout().is_terminal() && supports_option("input-ipc-client")
}
fn invoke(cmd: &mut Command, siblings: &[&Path]) -> Result<ExitStatus> {
    if interactive() && !cmd.get_args().any(|a| a == "-") {
        return transport::run(cmd, siblings);
    }
    let tty = io::stdin().is_terminal() && io::stdout().is_terminal();
    // Save the original termios state before mpv changes it, even if a driver aborts.
    if tty {
        terminal::enable_raw_mode()?;
    }
    let result = cmd.status();
    if tty {
        terminal::disable_raw_mode()?;
        if result
            .as_ref()
            .is_ok_and(|status| status.signal().is_some())
        {
            execute!(
                io::stdout(),
                DisableMouseCapture,
                ResetColor,
                Show,
                LeaveAlternateScreen
            )?;
        }
    }
    result.context("cannot start mpv for terminal playback")
}

fn can_retry_mkv(cmd: &Command) -> bool {
    let mut args = cmd.get_args();
    for arg in args.by_ref() {
        if arg == "--" {
            break;
        }
        let option = arg.as_encoded_bytes();
        if option.starts_with(b"--demuxer=") || option.starts_with(b"--playlist=") {
            return false;
        }
    }
    // player() makes only verified local files absolute, leaving URLs and stdin intact.
    let Some(path) = args.next().map(Path::new) else {
        return false;
    };
    args.next().is_none()
        && path.is_absolute()
        && path
            .extension()
            .is_some_and(|ext| ext.eq_ignore_ascii_case("mkv"))
}

fn play(config: &Settings, view: &View, paths: &[PathBuf], siblings: &[&Path]) -> Result<()> {
    let mut cmd = player(config, view, paths)?;
    let mut status = invoke(&mut cmd, siblings)?;
    while !status.success() {
        // Older mpv Matroska readers reject V_FFV1. Exit 2 means nothing played.
        let option = if status.code() == Some(2) && can_retry_mkv(&cmd) {
            "--demuxer=lavf"
        } else if matches!(status.signal(), Some(6 | 11))
            && !GRAPHICS_FAILED.load(Ordering::Relaxed)
            && !cmd.get_args().any(|a| a == "-")
            && cmd
                .get_args()
                .any(|a| a == "--vo=sixel,tct" || a == "--vo=kitty,tct")
        {
            GRAPHICS_FAILED.store(true, Ordering::Relaxed);
            "--vo=tct"
        } else {
            anyhow::bail!("terminal playback exited with {status}");
        };
        let mut retry = Command::new(cmd.get_program());
        for arg in cmd.get_args() {
            if arg == "--" {
                retry.arg(option);
            }
            retry.arg(arg);
        }
        cmd = retry;
        status = invoke(&mut cmd, siblings)?;
    }
    Ok(())
}

struct Terminal;

impl Terminal {
    fn enter() -> Result<Self> {
        terminal::enable_raw_mode()?;
        let guard = Self;
        execute!(io::stdout(), EnterAlternateScreen, Hide)?;
        Ok(guard)
    }
}
impl Drop for Terminal {
    fn drop(&mut self) {
        let _ = execute!(
            io::stdout(),
            DisableMouseCapture,
            ResetColor,
            Show,
            LeaveAlternateScreen
        );
        let _ = terminal::disable_raw_mode();
    }
}

fn clip(text: &str, width: usize) -> String {
    let mut remaining = width;
    let mut output = String::new();
    for ch in text.chars() {
        let ch = if ch.is_control() { '�' } else { ch };
        let n = ch.width().unwrap_or(1);
        if n > remaining {
            break;
        }
        output.push(ch);
        remaining -= n;
    }
    output
}

fn filename_cmp(left: &str, right: &str) -> std::cmp::Ordering {
    fn digits(mut bytes: &[u8]) -> (&[u8], &[u8]) {
        while let [b'0', rest @ ..] = bytes {
            bytes = rest;
        }
        let len = bytes.iter().take_while(|c| c.is_ascii_digit()).count();
        bytes.split_at(len)
    }

    let (mut a, mut b) = (left.as_bytes(), right.as_bytes());
    while let ([x, xs @ ..], [y, ys @ ..]) = (a, b) {
        if x.is_ascii_digit() && y.is_ascii_digit() {
            let (n, tail_a) = digits(a);
            let (m, tail_b) = digits(b);
            let order = n.len().cmp(&m.len()).then_with(|| n.cmp(m));
            if !order.is_eq() {
                return order;
            }
            (a, b) = (tail_a, tail_b);
        } else if x != y {
            return x.cmp(y);
        } else {
            (a, b) = (xs, ys);
        }
    }
    a.len().cmp(&b.len())
}

struct Entry {
    path: PathBuf,
    name: String,
    search: String,
    folder: bool,
}
struct Browser {
    directory: PathBuf,
    entries: Vec<Entry>,
    rows: Vec<usize>,
    selected: usize,
    hidden: bool,
    query: String,
    typing: bool,
    status: String,
}
impl Browser {
    fn open(path: &Path, hidden: bool) -> Result<Self> {
        let directory = fs::canonicalize(path)?;
        let mut entries = Vec::new();
        for item in fs::read_dir(&directory)? {
            let item = item?;
            let name = item.file_name().to_string_lossy().into_owned();
            let path = item.path();
            let ty = item.file_type()?;
            let folder = ty.is_dir() || (ty.is_symlink() && path.is_dir());
            entries.push(Entry {
                path,
                search: name.to_lowercase(),
                name,
                folder,
            });
        }
        entries.sort_unstable_by(|a, b| {
            b.folder
                .cmp(&a.folder)
                .then_with(|| filename_cmp(&a.search, &b.search))
                .then_with(|| a.name.cmp(&b.name))
        });
        let mut state = Self {
            directory,
            entries,
            rows: Vec::new(),
            selected: 0,
            hidden,
            query: String::new(),
            typing: false,
            status: String::new(),
        };
        state.filter();
        Ok(state)
    }
    fn filter(&mut self) {
        let query = self.query.to_lowercase();
        self.rows.clear();
        self.rows.extend(
            self.entries
                .iter()
                .enumerate()
                .filter_map(|(index, entry)| {
                    ((self.hidden || !entry.name.starts_with('.')) && entry.search.contains(&query))
                        .then_some(index)
                }),
        );
        self.selected = 0;
    }
    fn change(&mut self, path: &Path) {
        match Self::open(path, self.hidden) {
            Ok(mut next) => {
                if let Some(index) = next
                    .rows
                    .iter()
                    .position(|&i| next.entries[i].path == self.directory)
                {
                    next.selected = index;
                }
                *self = next;
            }
            Err(error) => self.status = error.to_string(),
        }
    }
    fn footer(&self, grid: bool) -> String {
        if self.typing {
            format!("  /{}_", self.query)
        } else if !self.status.is_empty() {
            format!("  {}", self.status)
        } else if !self.query.is_empty() {
            format!("  /{}    Esc clears filter", self.query)
        } else if grid {
            "  Enter Open     / Filter     g List     q Back".into()
        } else {
            "  Enter Open    / Filter    ← Parent    . Hidden    q Quit".into()
        }
    }
    fn paint(&self) -> Result<usize> {
        let (w, h) = terminal::size()?;
        let width = w.saturating_sub(1) as usize;
        let count = h.saturating_sub(4).max(1) as usize;
        let mut out = io::stdout().lock();
        queue!(out, ResetColor, MoveTo(0, 0), Clear(ClearType::All))?;
        if h < 5 || width < 14 {
            queue!(out, Print(clip("Resize the terminal", width)))?;
            out.flush()?;
            return Ok(count);
        }
        let accent = transport::ACCENT;
        let muted = transport::QUIET;
        let total = self.rows.len();
        let list = width.saturating_sub(preview::columns(width, h) + 2);
        let head = format!("  {}", self.directory.display());
        queue!(
            out,
            SetForegroundColor(muted),
            Print(clip(&head, width.saturating_sub(14)))
        )?;
        let counter = format!("{} / {}", (self.selected + 1).min(total), total);
        if width > counter.len() + 2 {
            queue!(
                out,
                MoveTo((width - counter.len() - 2) as u16, 0),
                SetForegroundColor(accent),
                Print(counter)
            )?;
        }
        let first = self
            .selected
            .saturating_sub(count / 2)
            .min(total.saturating_sub(count));
        if total == 0 {
            queue!(
                out,
                MoveTo(0, 2),
                Print(clip("  No matching entries", width))
            )?;
        }
        for (line, &index) in self.rows.iter().skip(first).take(count).enumerate() {
            let entry = &self.entries[index];
            let active = first + line == self.selected;
            let label = if entry.folder {
                "Folder"
            } else {
                kind(&entry.path)
            };
            let marker = if active { "›" } else { " " };
            let symbol = match label {
                "Folder" => "▸",
                "Audio" => "♫",
                "Video" => "▶",
                "Image" => "◇",
                _ => "·",
            };
            let text = if list >= 32 {
                format!(" {marker} {symbol}  {}", entry.name)
            } else {
                format!("{marker} {}", entry.name)
            };
            let color = if active || entry.folder {
                accent
            } else {
                Color::Reset
            };
            queue!(out, MoveTo(0, line as u16 + 2), ResetColor)?;
            queue!(out, SetForegroundColor(color), Print(clip(&text, list)))?;
        }
        let footer = self.footer(false);
        queue!(
            out,
            ResetColor,
            MoveTo(0, h - 1),
            SetForegroundColor(muted),
            Print(clip(&footer, width)),
            ResetColor
        )?;
        out.flush()?;
        Ok(count)
    }
    fn browse(&mut self, settings: &Settings, view: &View) -> Result<()> {
        let mut screen = Terminal::enter()?;
        let mut gallery = preview::Gallery::default();
        let gallery_supported = preview::Gallery::available();
        let mut prefer_gallery = gallery_supported;
        loop {
            let (w, h) = terminal::size()?;
            let grid = prefer_gallery && w >= 56 && h >= 13 && !self.rows.is_empty();
            let page = if grid {
                execute!(io::stdout(), Print("\x1b[?1000h\x1b[?1006h"))?;
                gallery.paint(self, settings, w as usize, h as usize)?
            } else {
                execute!(io::stdout(), DisableMouseCapture)?;
                gallery.reset();
                self.paint()?
            };
            if !grid
                && !self.typing
                && let Some(&index) = self.rows.get(self.selected)
            {
                let e = &self.entries[index];
                if !e.folder
                    && settings.active(if kind(&e.path) == "Image" {
                        "image"
                    } else {
                        "playback"
                    })
                {
                    let (w, h) = terminal::size()?;
                    preview::show(&e.path, &e.name, w.saturating_sub(1) as usize, h)?;
                }
            }
            let key = match event::read()? {
                Event::Key(key) => key,
                Event::Mouse(m) if grid && !self.typing => {
                    let code = match m.kind {
                        MouseEventKind::Down(MouseButton::Left) => {
                            let Some(idx) = gallery.hit(m.column, m.row) else {
                                continue;
                            };
                            self.selected = idx;
                            KeyCode::Enter
                        }
                        MouseEventKind::ScrollDown => KeyCode::Down,
                        MouseEventKind::ScrollUp => KeyCode::Up,
                        _ => continue,
                    };
                    KeyEvent::new(code, KeyModifiers::NONE)
                }
                _ => continue,
            };
            if key.kind == KeyEventKind::Release {
                continue;
            }
            self.status.clear();
            if key.code == KeyCode::Char('c') && key.modifiers.contains(KeyModifiers::CONTROL) {
                break;
            }
            if self.typing {
                match key.code {
                    KeyCode::Esc => {
                        self.typing = false;
                        self.query.clear();
                    }
                    KeyCode::Enter => {
                        self.typing = false;
                        continue;
                    }
                    KeyCode::Backspace => {
                        self.query.pop();
                    }
                    KeyCode::Char(c) => self.query.push(c),
                    _ => continue,
                }
                self.filter();
                continue;
            }
            let last = self.rows.len().saturating_sub(1);
            match key.code {
                KeyCode::Esc if !self.query.is_empty() => {
                    self.query.clear();
                    self.filter();
                }
                KeyCode::Esc | KeyCode::Char('q') => break,
                KeyCode::Char('/') => self.typing = true,
                KeyCode::Char('.') => {
                    self.hidden = !self.hidden;
                    self.filter();
                }
                KeyCode::Char('g') if gallery_supported => prefer_gallery = !prefer_gallery,
                KeyCode::Left if grid => self.selected = self.selected.saturating_sub(1),
                KeyCode::Right if grid => self.selected = (self.selected + 1).min(last),
                KeyCode::Down if grid => self.selected = (self.selected + gallery.cols).min(last),
                KeyCode::Up if grid => self.selected = self.selected.saturating_sub(gallery.cols),
                KeyCode::Down | KeyCode::Char('j') => self.selected = (self.selected + 1).min(last),
                KeyCode::Up | KeyCode::Char('k') => self.selected = self.selected.saturating_sub(1),
                KeyCode::PageDown => self.selected = (self.selected + page).min(last),
                KeyCode::PageUp => self.selected = self.selected.saturating_sub(page),
                KeyCode::Home => self.selected = 0,
                KeyCode::End => self.selected = last,
                KeyCode::Backspace | KeyCode::Left => self.change(&self.directory.join("..")),
                KeyCode::Char('r') => {
                    gallery.reset();
                    self.change(&self.directory.clone())
                }
                KeyCode::Right | KeyCode::Enter => {
                    let Some(&index) = self.rows.get(self.selected) else {
                        continue;
                    };
                    let entry = &self.entries[index];
                    if entry.folder {
                        self.change(&entry.path.clone());
                    } else {
                        gallery.reset();
                        drop(screen);
                        let siblings: Vec<_> = self
                            .rows
                            .iter()
                            .map(|&i| &self.entries[i])
                            .filter(|e| {
                                !e.folder
                                    && e.path.to_str().is_some()
                                    && match kind(&e.path) {
                                        "Image" => settings.active("image"),
                                        "Video" | "Audio" => settings.active("playback"),
                                        _ => false,
                                    }
                            })
                            .map(|e| e.path.as_path())
                            .collect();
                        let result =
                            play(settings, view, std::slice::from_ref(&entry.path), &siblings);
                        screen = Terminal::enter()?;
                        if let Err(error) = result {
                            self.status = format!("{error:#}");
                        }
                    }
                }
                _ => {}
            }
        }
        Ok(())
    }
}

pub fn run(config: &Settings, view: View) -> Result<()> {
    config.require("terminal")?;
    let paths: Vec<_> = view.files.iter().map(PathBuf::from).collect();
    let directory = match paths.as_slice() {
        [] => env::current_dir()?,
        [path] if path.is_dir() => path.clone(),
        _ => return play(config, &view, &paths, &[]),
    };
    ensure!(
        io::stdin().is_terminal() && io::stdout().is_terminal(),
        "folder browsing requires an interactive terminal"
    );
    view.playback(config.options(&view.profile)?)?;
    Browser::open(&directory, false)?.browse(config, &view)
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn numeric_filenames() {
        let mut names = ["page 10", "page 2", "page 02", "page 002", "page 1"];
        names.sort_unstable_by(|a, b| filename_cmp(a, b).then_with(|| a.cmp(b)));
        assert_eq!(
            names,
            ["page 1", "page 002", "page 02", "page 2", "page 10"]
        );
        assert!(filename_cmp("猫2.3", "猫02.11").is_lt());
        assert!(filename_cmp("猫00", "猫0").is_eq());
        assert!(filename_cmp("a", "a0").is_lt());
        assert!(filename_cmp("p٢", "p10").is_gt());
        assert!(filename_cmp(&"9".repeat(100), &"1".repeat(101)).is_lt());
    }
    #[test]
    fn terminal_protocols() {
        assert_eq!(driver("xterm-kitty", "", false), "kitty");
        assert_eq!(driver("foot", "", false), "sixel");
        assert_eq!(driver("xterm-kitty", "", true), "tct");
        assert_eq!(driver("xterm", "", false), "tct");
    }
    #[test]
    fn display_text() {
        assert_eq!(clip("A猫B", 3), "A猫");
        assert_eq!(clip("A猫B", 2), "A");
        assert_eq!(clip("a\x1b\nb", 4), "a��b");
    }
    #[test]
    fn options_and_streaming() {
        let mut config = Settings::default();
        let view = View {
            speed: Some(1.5),
            repeat: Some("2..8".into()),
            reverse: true,
            ..View::default()
        };
        let paths = [PathBuf::from("https://example.org/video.mp4")];
        let cmd = player(&config, &view, &paths).unwrap();
        let args = cmd
            .get_args()
            .map(|x| x.to_str().unwrap())
            .collect::<Vec<_>>();
        assert!(args.contains(&"--speed=1.5"));
        assert!(args.contains(&"--start=8"));
        assert!(
            args.contains(&"--play-direction=backward") || args.contains(&"--play-dir=backward")
        );
        assert!(args.ends_with(&["--", "https://example.org/video.mp4"]));
        config.modules.insert("streaming".into(), false);
        assert!(player(&config, &view, &paths).is_err());
    }
}
