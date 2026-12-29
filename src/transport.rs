use super::{Terminal, clip, kind, supports_option};
use anyhow::{Context, Result};
use crossterm::{
    cursor::{Hide, MoveTo},
    event::{
        self, EnableMouseCapture, Event, KeyCode, KeyEventKind, KeyModifiers, MouseButton,
        MouseEventKind,
    },
    execute, queue,
    style::{Color, Print, ResetColor, SetForegroundColor as Fg},
    terminal::{self, Clear, ClearType},
};
use serde_json::{Value, json};
use std::{
    io::{self, BufRead, BufReader, Write},
    os::{fd::OwnedFd, unix::net::UnixStream},
    path::Path,
    process::{Child, Command, ExitStatus},
    sync::mpsc,
    thread,
    time::{Duration, Instant},
};
use unicode_width::UnicodeWidthStr;
pub(super) const ACCENT: Color = Color::Rgb {
    r: 139,
    g: 213,
    b: 255,
};
pub(super) const QUIET: Color = Color::Rgb {
    r: 176,
    g: 188,
    b: 204,
};

fn clock(seconds: f64) -> String {
    let t = seconds as u64;
    if t >= 3600 {
        format!("{}:{:02}:{:02}", t / 3600, t / 60 % 60, t % 60)
    } else {
        format!("{:02}:{:02}", t / 60, t % 60)
    }
}

#[derive(Default)]
struct Transport {
    properties: Value,
    more: bool,
    folder: bool,
    controls: Vec<(u16, u16, KeyCode)>,
    adjustments: Vec<(u16, u16, KeyCode)>,
}

impl Transport {
    fn number(&self, name: &str, default: f64) -> f64 {
        self.properties[name].as_f64().unwrap_or(default)
    }
    fn image(&self) -> bool {
        let name = self.properties["filename"].as_str().unwrap_or("");
        kind(Path::new(name)) == "Image" && self.number("duration", 0.) <= 0.
    }
    fn render(&mut self) -> io::Result<()> {
        let (w, h) = terminal::size()?;
        if w < 8 || h < 3 {
            return Ok(());
        }
        let mut buf = Vec::with_capacity(900);
        let name = self.properties["filename"].as_str().unwrap_or("Loading…");
        let speed = self.number("speed", 1.);
        let volume = self.number("volume", 100.);
        let paused = self.properties["pause"] == true;
        let mute = self.properties["mute"] == true;
        let time = self.number("time-pos", 0.);
        let duration = self.number("duration", 0.);
        let looping = self.properties["loop-file"] == "inf";
        let zoom = 2f64.powf(self.number("video-zoom", 0.)) * 100.;
        let still = self.image();
        let audio = self.properties["current-vo"].is_null() && kind(Path::new(name)) == "Audio";
        let state = if still {
            "Image"
        } else if paused {
            "Paused"
        } else {
            "Playing"
        };
        let adjustable = !still && !self.more && w >= 78;
        let level = if mute {
            "Muted".to_owned()
        } else {
            format!("{volume:.0}%")
        };
        let mut detail = if still {
            format!("{zoom:.0}%")
        } else {
            format!(
                "{} / {}   {speed:.2}×   {level}{}",
                clock(time),
                if duration > 0. {
                    clock(duration)
                } else {
                    "Live".into()
                },
                if looping { "   Loop" } else { "" }
            )
        };
        self.adjustments.clear();
        if adjustable {
            let speed_label = format!("− {speed:.2}× +");
            let volume_label = format!("− {level} +");
            let repeat = if looping { "   Loop" } else { "" };
            let volume_end = w - 1 - repeat.width() as u16;
            let volume_begin = volume_end - volume_label.width() as u16;
            let speed_end = volume_begin - 3;
            let speed_begin = speed_end - speed_label.width() as u16;
            for (a, b, down, up) in [
                (
                    speed_begin,
                    speed_end,
                    KeyCode::Char('['),
                    KeyCode::Char(']'),
                ),
                (volume_begin, volume_end, KeyCode::Down, KeyCode::Up),
            ] {
                self.adjustments.push((a - 1, a + 2, down));
                self.adjustments.push((b - 2, b + 1, up));
            }
            self.adjustments
                .push((volume_begin + 2, volume_end - 2, KeyCode::Char('m')));
            self.adjustments
                .push((speed_begin + 2, speed_end - 2, KeyCode::Tab));
            detail = format!(
                "{} / {}    {speed_label}   {volume_label}{repeat}",
                clock(time),
                if duration > 0. {
                    clock(duration)
                } else {
                    "Live".into()
                }
            );
        }
        let has_neighbors = self.folder || self.number("playlist-count", 1.) > 1.;
        let title = if self.more {
            if still {
                "Image controls"
            } else {
                "b A/B     R Reverse     a Audio     s Subs"
            }
        } else {
            name
        };
        if audio && h >= 10 {
            let track = self.properties["media-title"].as_str().unwrap_or(name);
            let text = clip(track, (w - 4) as usize);
            let x = (w - text.width() as u16) / 2;
            queue!(
                buf,
                MoveTo(0, h / 2 - 2),
                Clear(ClearType::CurrentLine),
                MoveTo(x, h / 2 - 2),
                Fg(ACCENT),
                Print(text),
                ResetColor
            )?;
        }
        queue!(
            buf,
            Hide,
            ResetColor,
            MoveTo(0, h - 3),
            Clear(ClearType::CurrentLine),
            MoveTo(1, h - 3),
            Fg(ACCENT),
            Print(state),
            ResetColor
        )?;
        let left = state.len() + 3;
        let remaining = (w as usize).saturating_sub(left + 1);
        if remaining > detail.width() + 4 && !self.more {
            queue!(
                buf,
                MoveTo(left as u16, h - 3),
                Print(clip(title, remaining - detail.width() - 2)),
                MoveTo(w - 1 - detail.width() as u16, h - 3),
                Fg(QUIET),
                Print(detail)
            )?;
        } else if left < w as usize {
            queue!(
                buf,
                MoveTo(left as u16, h - 3),
                Print(clip(
                    if self.more || still { title } else { &detail },
                    remaining
                ))
            )?;
        }
        let width = w as usize - 3;
        let filled = if duration > 0. {
            (time / duration).clamp(0., 1.)
        } else {
            0.
        };
        let n = (width as f64 * filled) as usize;
        queue!(
            buf,
            ResetColor,
            MoveTo(0, h - 2),
            Clear(ClearType::CurrentLine),
            MoveTo(1, h - 2)
        )?;
        if still {
            queue!(
                buf,
                Fg(QUIET),
                Print(clip(
                    &format!(
                        "{} × {} px",
                        self.number("width", 0.),
                        self.number("height", 0.)
                    ),
                    width
                ))
            )?;
        } else {
            queue!(
                buf,
                Fg(ACCENT),
                Print("━".repeat(n)),
                Print("●"),
                Fg(Color::Rgb {
                    r: 97,
                    g: 95,
                    b: 97
                }),
                Print("━".repeat(width - n))
            )?;
        }
        queue!(
            buf,
            ResetColor,
            MoveTo(0, h - 1),
            Clear(ClearType::CurrentLine)
        )?;
        self.controls.clear();
        let mut x = 1u16;
        let gap = if w > 84 { 4 } else { 2 };
        let mut button_at =
            |start: Option<u16>, label: &str, code: KeyCode, color: Color| -> io::Result<()> {
                if let Some(start) = start {
                    x = x.max(start)
                }
                let end = x.saturating_add(label.width() as u16);
                if end >= w {
                    return Ok(());
                }
                self.controls.push((x.saturating_sub(1), end + 1, code));
                queue!(buf, MoveTo(x, h - 1), Fg(color), Print(label))?;
                x = end.saturating_add(gap);
                Ok(())
            };
        let mut button =
            |label: &str, code: KeyCode, color: Color| button_at(None, label, code, color);
        use KeyCode::*;
        if self.more {
            button("? Back", Tab, ACCENT)?;
            if !still {
                button("[ Slower", Char('['), Color::Reset)?;
                button("] Faster", Char(']'), Color::Reset)?;
                button(
                    "l Loop",
                    Char('l'),
                    if looping { ACCENT } else { Color::Reset },
                )?;
                button(
                    "m Mute",
                    Char('m'),
                    if mute { ACCENT } else { Color::Reset },
                )?;
                button("− Vol", Down, QUIET)?;
                button("+ Vol", Up, QUIET)?;
                button(", ◀", Char(','), QUIET)?;
                button(". ▶", Char('.'), QUIET)?;
            } else {
                button("r Rotate", Char('r'), Color::Reset)?;
                button("0 Fit", Char('0'), Color::Reset)?;
            }
        } else if w < 66 {
            if still {
                button("+ Zoom", Char('+'), ACCENT)?
            } else {
                button(
                    if paused {
                        "▶ Space Play"
                    } else {
                        "Ⅱ Space Pause"
                    },
                    Char(' '),
                    ACCENT,
                )?
            }
            button("? Controls", Tab, Color::Reset)?;
            button("q Back", Char('q'), QUIET)?;
        } else {
            if still {
                button_at(None, "↶ Rotate", Char('r'), QUIET)?;
                button_at(Some(w / 2 - 12), "−", Char('-'), Color::Reset)?;
                button_at(None, "0 Fit", Char('0'), ACCENT)?;
                button_at(None, "+", Char('+'), Color::Reset)?;
            } else {
                button_at(
                    None,
                    if paused {
                        "▶ Space Play"
                    } else {
                        "Ⅱ Space Pause"
                    },
                    Char(' '),
                    ACCENT,
                )?;
                let center = w / 2;
                if has_neighbors && w >= 92 {
                    button_at(Some(center - 18), "│◀", Char('N'), Color::Reset)?;
                }
                button_at(
                    Some(center - 10),
                    if w >= 113 { "5s Back" } else { "◀ 5s" },
                    Left,
                    Color::Reset,
                )?;
                button_at(
                    Some(center + 1),
                    if w >= 113 { "5s Forward" } else { "5s ▶" },
                    Right,
                    Color::Reset,
                )?;
                if has_neighbors && w >= 92 {
                    button_at(Some(center + 11), "▶│", Char('n'), Color::Reset)?;
                }
            }
            button_at(Some(w - 24), "? Controls", Tab, Color::Reset)?;
            button_at(Some(w - 8), "q Back", Char('q'), QUIET)?;
        }
        queue!(buf, ResetColor)?;
        let mut out = io::stdout().lock();
        out.write_all(&buf)?;
        out.flush()
    }
    fn action(&mut self, ev: Event) -> Option<Value> {
        use KeyCode::*;
        let code = match ev {
            Event::Key(k) if k.kind != KeyEventKind::Release => {
                if k.code == Char('c') && k.modifiers.contains(KeyModifiers::CONTROL) {
                    return Some(json!(["quit"]));
                }
                k.code
            }
            Event::Mouse(m) => {
                let (w, h) = terminal::size().ok()?;
                match m.kind {
                    MouseEventKind::ScrollUp => Up,
                    MouseEventKind::ScrollDown => Down,
                    MouseEventKind::Down(MouseButton::Left) if m.row + 3 == h => {
                        self.adjustments
                            .iter()
                            .find(|(a, b, _)| (*a..*b).contains(&m.column))?
                            .2
                    }
                    MouseEventKind::Down(MouseButton::Left) if m.row + 1 == h => {
                        self.controls
                            .iter()
                            .find(|(a, b, _)| (*a..*b).contains(&m.column))?
                            .2
                    }
                    MouseEventKind::Down(MouseButton::Left)
                    | MouseEventKind::Drag(MouseButton::Left)
                        if m.row + 2 == h && !self.image() && w > 3 =>
                    {
                        let pct = 100. * f64::from(m.column.saturating_sub(1)) / f64::from(w - 3);
                        return Some(json!(["seek", pct.min(100.), "absolute-percent+exact"]));
                    }
                    MouseEventKind::Down(MouseButton::Left) if !self.image() => Char(' '),
                    _ => return None,
                }
            }
            _ => return None,
        };
        let still = self.image();
        Some(match code {
            Char('?') | Tab | Esc if code != Esc || self.more => {
                self.more = !self.more;
                return None;
            }
            Esc | Char('q') => json!(["quit"]),
            Char(' ') | Char('k') | Char('p') => json!(["cycle", "pause"]),
            Char('N') | PageUp => json!(["playlist-prev", "weak"]),
            Char('n') | PageDown => json!(["playlist-next", "weak"]),
            Left if still => json!(["playlist-prev", "weak"]),
            Right if still => json!(["playlist-next", "weak"]),
            Left => json!(["seek", -5, "relative+exact"]),
            Right => json!(["seek", 5, "relative+exact"]),
            Home => json!(["seek", 0, "absolute"]),
            Char('+') | Char('=') => json!(["add", "video-zoom", 0.25]),
            Char('-') => json!(["add", "video-zoom", -0.25]),
            Char('0') => json!(["set", "video-zoom", 0]),
            Char('r') => json!(["cycle-values", "video-rotate", "90", "180", "270", "0"]),
            Up => json!(["add", "volume", 5]),
            Down => json!(["add", "volume", -5]),
            Char('m') => json!(["cycle", "mute"]),
            Char('l') => json!(["cycle-values", "loop-file", "inf", "no"]),
            Char(']') => json!(["multiply", "speed", 1.25]),
            Char('[') => json!(["multiply", "speed", 0.8]),
            Char('.') => json!(["frame-step"]),
            Char(',') => json!(["frame-back-step"]),
            Char('s') => json!(["cycle", "sub"]),
            Char('a') => json!(["cycle", "audio"]),
            Char('v') => json!(["cycle", "sub-visibility"]),
            Char('b') => json!(["ab-loop"]),
            Char('R') => json!(["cycle-values", "play-direction", "backward", "forward"]),
            Char('1'..='9') if !still => {
                let Char(n) = code else { return None };
                json!(["seek", n.to_digit(10)? * 10, "absolute-percent"])
            }
            _ => return None,
        })
    }
}

fn reserve(driver: &str) -> Vec<(String, u32)> {
    let Ok(dim) = terminal::window_size() else {
        return vec![];
    };
    let rows = dim.rows.saturating_sub(3).max(1);
    let mut opts = Vec::new();
    if supports_option("vo-tct-height") {
        opts.push(("vo-tct-height".into(), u32::from(rows + 1)));
    }
    if driver != "tct" && dim.rows > 0 && dim.height > 0 {
        for (axis, n) in [
            ("rows", u32::from(rows)),
            (
                "height",
                u32::from(dim.height) * u32::from(rows) / u32::from(dim.rows),
            ),
        ] {
            let name = format!("vo-{driver}-{axis}");
            if supports_option(&name) {
                opts.push((name, n.max(1)))
            }
        }
    }
    opts
}

pub(super) fn configure(options: &mut std::collections::BTreeMap<String, String>, driver: &str) {
    for (name, n) in reserve(driver) {
        let v = options.entry(name).or_default();
        *v = v
            .parse::<u32>()
            .ok()
            .filter(|x| *x > 0)
            .unwrap_or(n)
            .min(n)
            .to_string();
    }
    if driver != "tct" && supports_option(&format!("vo-{driver}-alt-screen")) {
        options.insert(format!("vo-{driver}-alt-screen"), "no".into());
    }
}

fn send(socket: &mut UnixStream, cmd: Value) -> io::Result<()> {
    writeln!(socket, "{}", json!({"command":cmd}))
}

fn drive(
    mut socket: UnixStream,
    child: &mut Child,
    driver: &str,
    fit: bool,
    siblings: &[&Path],
) -> Result<ExitStatus> {
    let (tx, rx) = mpsc::channel();
    let read = socket.try_clone()?;
    thread::spawn(move || {
        for line in BufReader::new(read).lines().map_while(Result::ok) {
            if let Ok(value) = serde_json::from_str::<Value>(&line)
                && tx.send(value).is_err()
            {
                break;
            }
        }
    });
    for (id, key) in [
        "pause",
        "filename",
        "width",
        "height",
        "playlist-count",
        "path",
        "duration",
        "time-pos",
        "volume",
        "speed",
        "mute",
        "loop-file",
        "video-zoom",
        "current-vo",
        "media-title",
    ]
    .iter()
    .enumerate()
    {
        if send(&mut socket, json!(["observe_property", id, key])).is_err() {
            return Ok(child.wait()?);
        }
    }
    let mut view = Transport {
        folder: siblings.len() > 1,
        ..Transport::default()
    };
    let mut dirty = true;
    let mut last = Instant::now();
    let mut quit = None;
    loop {
        if let Some(status) = child.try_wait()? {
            return Ok(status);
        }
        if quit.is_some_and(|t: Instant| t.elapsed() > Duration::from_secs(2)) {
            let _ = child.kill();
            return Ok(child.wait()?);
        }
        for event in rx.try_iter() {
            if event["event"] == "property-change"
                && let Some(key) = event["name"].as_str()
            {
                view.properties[key] = event["data"].clone();
                dirty = true;
            } else if event["event"] == "playback-restart" {
                dirty = true;
            }
        }
        if (dirty && last.elapsed() >= Duration::from_millis(80))
            || last.elapsed() >= Duration::from_millis(800)
        {
            view.render()?;
            dirty = false;
            last = Instant::now();
        }
        if event::poll(Duration::from_millis(24))? {
            let input = event::read()?;
            if matches!(input, Event::Resize(..)) && !fit {
                for (name, n) in reserve(driver) {
                    send(&mut socket, json!(["set", name, n]))?;
                }
            }
            if matches!(input,Event::Mouse(m) if m.kind==MouseEventKind::Moved) {
                continue;
            }
            if let Some(mut action) = view.action(input) {
                if view.folder
                    && (action[0] == "playlist-prev" || action[0] == "playlist-next")
                    && let Some(path) = view.properties["path"].as_str()
                    && let Some(i) = siblings.iter().position(|p| *p == Path::new(path))
                {
                    let len = siblings.len();
                    let direction = if action[0] == "playlist-next" {
                        1
                    } else {
                        len - 1
                    };
                    for offset in 1..len {
                        let next = siblings[(i + direction * offset) % len];
                        if next.is_file() {
                            action = json!(["loadfile", next, "replace"]);
                            break;
                        }
                    }
                }
                if action[0] == "quit" {
                    quit = Some(Instant::now());
                }
                if send(&mut socket, action).is_err() {
                    return Ok(child.wait()?);
                }
            }
            view.render()?;
        }
    }
}

pub(super) fn run(cmd: &Command, siblings: &[&Path]) -> Result<ExitStatus> {
    let _guard = Terminal::enter()?;
    execute!(io::stdout(), EnableMouseCapture, Clear(ClearType::All))?;
    let (local, remote) = UnixStream::pair()?;
    let mut mpv = Command::new(cmd.get_program());
    let mut args = cmd.get_args();
    let mut driver = "tct".to_string();
    let mut fit = false;
    for arg in args.by_ref() {
        if arg == "--" {
            break;
        }
        if let Some(s) = arg.to_str() {
            if let Some(vo) = s.strip_prefix("--vo=") {
                driver = vo.split(',').next().unwrap_or("tct").into();
            }
            fit |= s.starts_with("--vo-") && s.contains("-width=");
        }
        mpv.arg(arg);
    }
    mpv.args([
        "--input-terminal=no",
        "--input-ipc-client=fd://0",
        "--really-quiet",
        "--",
    ])
    .args(args)
    .stdin(OwnedFd::from(remote));
    let mut child = mpv
        .spawn()
        .context("cannot start mpv for terminal playback")?;
    drop(mpv);
    let result = drive(local, &mut child, &driver, fit, siblings);
    if result.is_err() {
        let _ = child.kill();
        let _ = child.wait();
    }
    result
}
