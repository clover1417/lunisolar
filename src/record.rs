use crate::{
    config::{Record, Settings},
    host::{component, execute, record_settings, sibling},
};
use anyhow::{Context, Result, bail, ensure};
use serde_json::Value;
use std::{
    env,
    ffi::OsString,
    fs::{self, File},
    io::{BufRead, BufReader, IsTerminal, Write},
    os::unix::{net::UnixStream, process::CommandExt},
    path::{Path, PathBuf},
    process::{Command, Stdio},
    time::{Duration, Instant},
};

const SOURCES: &[&str] = &[
    "--screen",
    "--region",
    "--window",
    "--camera-only",
    "--mic-only",
    "--audio-only",
];

fn runtime(name: &str) -> PathBuf {
    env::var_os("XDG_RUNTIME_DIR")
        .map_or_else(env::temp_dir, PathBuf::from)
        .join(name)
}
fn connect(socket: &str) -> Option<UnixStream> {
    UnixStream::connect(runtime(socket)).ok()
}
fn ask(command: &str) -> Option<String> {
    let mut stream = connect("solar-record.sock")?;
    stream
        .set_read_timeout(Some(Duration::from_secs(30)))
        .ok()?;
    writeln!(stream, "{command}").ok()?;
    let mut line = String::new();
    BufReader::new(stream).read_line(&mut line).ok()?;
    Some(line.trim().to_owned())
}
fn status() -> Option<Value> {
    serde_json::from_str(&ask("status")?).ok()
}
fn over(s: &Value) -> bool {
    matches!(s["state"].as_str(), Some("saved" | "discarded" | "failed"))
}
fn filming(s: &Value) -> bool {
    s["replay"] != true || s["recording"] == true
}
fn clock(ms: i64) -> String {
    let s = ms / 1000;
    match s / 3600 {
        0 => format!("{}:{:02}", s / 60, s % 60),
        h => format!("{h}:{:02}:{:02}", s / 60 % 60, s % 60),
    }
}
fn time(s: &Value) -> String {
    clock(s["ms"].as_i64().unwrap_or(0))
}
fn size(bytes: i64) -> String {
    let mb = bytes as f64 / 1e6;
    if mb < 1000. {
        format!("{mb:.1} MB")
    } else {
        format!("{:.2} GB", mb / 1000.)
    }
}
fn key() -> Option<String> {
    let known: Value =
        serde_json::from_str(&fs::read_to_string(runtime("solar-keys.json")).ok()?).ok()?;
    ["record", "record-now"]
        .iter()
        .find_map(|id| known[id].as_str().filter(|k| !k.is_empty()))
        .map(str::to_owned)
}
fn idle() -> String {
    match key() {
        Some(key) => format!("Nothing is recording. Start with {key} or solar record start"),
        None => "Nothing is recording. Start with solar record start".into(),
    }
}

pub fn run(c: &Settings, args: Vec<OsString>) -> Result<()> {
    c.require("record")?;
    let words: Vec<String> = args
        .iter()
        .map(|a| a.to_string_lossy().into_owned())
        .collect();
    let words: Vec<&str> = words.iter().map(String::as_str).collect();
    match words[..] {
        ["start" | "now", ..] => start(c, &args[1..], words[0] == "now"),
        ["toggle", ..] => toggle(c, &args[1..]),
        ["stop"] => stop(),
        ["stop", ..] | ["volume" | "camera", ..] => tell(&words.join(" "), |s| s.into()),
        ["pause" | "resume" | "toggle-pause"] => tell(words[0], |_| match status() {
            Some(s) if s["state"] == "paused" => format!("Paused at {}", time(&s)),
            Some(s) => format!("Recording, {}", time(&s)),
            None => String::new(),
        }),
        ["mute" | "unmute" | "toggle-mute", ..] => tell(&words.join(" "), |_| muted()),
        ["discard"] => tell("discard", |_| "Discarded".into()),
        ["save", ..] => save(&words.join(" ")),
        ["replay"] => replay(c, "toggle", &[]),
        ["replay", "on", ..] => replay(c, "on", &args[2..]),
        ["replay", state] => replay(c, state, &[]),
        ["last"] => execute(component("capture")?.arg("--last")),
        ["choose"] if status().is_some_and(|s| !over(&s) && filming(&s)) => toggle(c, &[]),
        ["choose" | "setup"] => {
            let args = ["--region", "--edit", "--record"].map(Into::into);
            execute(&mut crate::host::capture_command(c, &args)?)
        }
        [first, ..] if !first.starts_with('-') => engine(c, &args),
        _ if words.contains(&"--arm") => engine(c, &with_choices(c, args)?),
        _ if words
            .iter()
            .any(|w| matches!(*w, "--help" | "-h" | "--version")) =>
        {
            engine(c, &args)
        }
        _ if std::io::stdin().is_terminal() && std::io::stdout().is_terminal() => {
            view::run(c, args)
        }
        _ => engine(c, &with_choices(c, args)?),
    }
}

fn engine_command(c: &Settings) -> Result<Command> {
    let mut cmd = match c.provider("record")? {
        Some(cmd) => cmd,
        None => component("record")?,
    };
    record_settings(&mut cmd, c);
    Ok(cmd)
}
fn engine(c: &Settings, args: &[OsString]) -> Result<()> {
    execute(engine_command(c)?.args(args))
}

fn start_settings(cmd: &mut Command, c: &Settings, now: bool) {
    if now {
        let mut instant = c.clone();
        instant.record.countdown = 0;
        record_settings(cmd, &instant);
    } else {
        record_settings(cmd, c);
    }
}

fn start(c: &Settings, extra: &[OsString], now: bool) -> Result<()> {
    if let Some(s) = status().filter(|s| !over(s)) {
        if !filming(&s) {
            return tell("record start", |_| "Recording".into());
        }
        if matches!(s["state"].as_str(), Some("ready" | "preparing")) {
            println!("Starting now");
            return controls("skip");
        }
        if now && matches!(s["state"].as_str(), Some("recording" | "paused")) {
            controls("show")?;
        }
        println!("Already recording, {}. Stop with solar stop", time(&s));
        return Ok(());
    }
    ensure!(
        env::var_os("WAYLAND_DISPLAY").is_some() || env::var_os("DISPLAY").is_some(),
        "start this inside a desktop session"
    );
    let mut screens = component("capture")?;
    start_settings(&mut screens, c, now);
    screens
        .arg("--begin")
        .arg("--")
        .args(extra)
        .stdin(Stdio::null())
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .process_group(0)
        .spawn()?;
    if std::io::stdout().is_terminal() {
        println!("Preparing to record");
    }
    Ok(())
}
fn controls(action: &str) -> Result<()> {
    if let Some(mut stream) = connect("solar-controls.sock") {
        writeln!(stream, "{action}")?;
    }
    Ok(())
}
fn toggle(c: &Settings, extra: &[OsString]) -> Result<()> {
    match status().filter(|s| !over(s)) {
        Some(s) if !filming(&s) => tell("record start", |_| "Recording".into()),
        Some(s) if s["state"] == "saving" => Ok(()),
        Some(s) if matches!(s["state"].as_str(), Some("ready" | "preparing")) => controls("skip"),
        Some(_) => stop(),
        None => start(c, extra, true),
    }
}
fn stop() -> Result<()> {
    let s = status().filter(|s| !over(s)).with_context(idle)?;
    if s["replay"] == true {
        ensure!(
            filming(&s),
            "Nothing is recording. Instant replay stays on, turn it off with solar record replay off"
        );
        return tell("record stop", |_| "Saved".into());
    }
    let mut stream = connect("solar-record.sock").with_context(idle)?;
    writeln!(stream, "watch")?;
    let mut lines = BufReader::new(stream).lines();
    ask("stop");
    let mut last = s;
    while let Some(Ok(line)) = lines.next() {
        if let Ok(now) = serde_json::from_str(&line) {
            last = now;
        }
    }
    println!("{}", farewell(&last)?);
    Ok(())
}
fn farewell(s: &Value) -> Result<String> {
    let file = s["file"].as_str().unwrap_or_default();
    Ok(match s["state"].as_str() {
        Some("saved") => format!(
            "Saved {file}  {}  {}",
            time(s),
            size(s["bytes"].as_i64().unwrap_or(0))
        ),
        Some("discarded") => "Discarded".into(),
        Some("failed") => bail!(
            "{}",
            s["notice"]["text"]
                .as_str()
                .unwrap_or("The recorder stopped")
        ),
        _ if fs::metadata(file).is_ok_and(|m| m.len() > 0) => {
            bail!("The recorder stopped by itself. Everything up to then is in {file}")
        }
        _ => bail!("The recorder stopped by itself"),
    })
}
fn tell(command: &str, said: impl Fn(&str) -> String) -> Result<()> {
    let answer = ask(command).with_context(idle)?;
    ensure!(
        answer != "error" && !answer.is_empty(),
        "That does not fit what is running now"
    );
    println!("{}", said(&answer));
    Ok(())
}
fn muted() -> String {
    let s = status().unwrap_or_default();
    let mut said = vec![];
    for (is, muted, name) in [
        ("mic", "muted", "Microphone"),
        ("sound", "soundMuted", "Sound"),
    ] {
        if s[is] == true {
            said.push(format!(
                "{name} {}",
                if s[muted] == true { "off" } else { "on" }
            ));
        }
    }
    said.join(", ")
}
fn save(command: &str) -> Result<()> {
    let s = status().filter(|s| s["replay"] == true).context(
        "Instant replay is off, so there is nothing to save. Turn it on with solar record replay on",
    )?;
    let answer = ask(command).with_context(idle)?;
    let now: Value = serde_json::from_str(&answer).unwrap_or(s);
    ensure!(answer != "error", "That could not be saved");
    println!("Saved {}", now["file"].as_str().unwrap_or(&answer));
    Ok(())
}
fn replay(c: &Settings, wish: &str, extra: &[OsString]) -> Result<()> {
    let now = status().filter(|s| !over(s));
    let on = now.as_ref().is_some_and(|s| s["replay"] == true);
    match (wish, on) {
        ("on" | "toggle", false) => {
            ensure!(
                now.is_none(),
                "Stop the recording first, then turn on instant replay"
            );
            let mut given = vec![
                "--replay".into(),
                c.record.replay_seconds.to_string().into(),
                "--replay-storage".into(),
                c.record.replay_storage.clone().into(),
            ];
            given.extend_from_slice(extra);
            let log = File::create(runtime("solar-record.log"))?;
            let mut child = engine_command(c)?
                .args(with_choices(c, given)?)
                .stdin(Stdio::null())
                .stdout(Stdio::null())
                .stderr(log)
                .process_group(0)
                .spawn()?;
            let began = Instant::now();
            while began.elapsed() < Duration::from_secs(60) {
                if status().is_some_and(|s| s["state"] == "recording") {
                    println!(
                        "Instant replay is on and keeps the last {}",
                        clock(i64::from(c.record.replay_seconds) * 1000)
                    );
                    return Ok(());
                }
                if child.try_wait()?.is_some() {
                    bail!("{}", reason());
                }
                std::thread::sleep(Duration::from_millis(50));
            }
            bail!("The recorder did not answer")
        }
        ("off" | "toggle", true) => tell("stop", |_| "Instant replay is off".into()),
        ("on", true) => {
            println!("Instant replay is on already");
            Ok(())
        }
        ("off", false) => {
            println!("Instant replay is off");
            Ok(())
        }
        _ => bail!("use solar record replay on or off"),
    }
}
fn reason() -> String {
    fs::read_to_string(runtime("solar-record.log"))
        .ok()
        .and_then(|s| s.trim().lines().last().map(str::to_owned))
        .filter(|s| !s.is_empty())
        .unwrap_or_else(|| "The recorder gave no reason".into())
}

fn with_choices(c: &Settings, given: Vec<OsString>) -> Result<Vec<OsString>> {
    let mut all = options(&c.record, &given, &mut Known::default())?;
    all.extend(given);
    Ok(all)
}
#[derive(Default)]
struct Known {
    list: Option<Value>,
}
impl Known {
    fn list(&mut self) -> &Value {
        self.list.get_or_insert_with(|| {
            sibling("record")
                .ok()
                .and_then(|bin| {
                    Command::new(bin)
                        .args(["list", "--json", "--devices-only"])
                        .output()
                        .ok()
                })
                .and_then(|out| serde_json::from_slice(&out.stdout).ok())
                .unwrap_or_default()
        })
    }
    fn window(&mut self, app: &str) -> Option<String> {
        let windows = self.list()["windows"].as_array()?;
        let found = windows.iter().find(|w| w["app"] == app)?;
        match &found["id"] {
            Value::String(id) => Some(id.clone()),
            id => Some(id.to_string()),
        }
    }
    fn camera(&mut self) -> Option<String> {
        let state = env::var_os("XDG_STATE_HOME")
            .map(PathBuf::from)
            .filter(|p| p.is_absolute())
            .or_else(|| Some(PathBuf::from(env::var_os("HOME")?).join(".local/state")))?;
        let kept: Value = fs::read_to_string(state.join("solar/devices.json"))
            .ok()
            .and_then(|s| serde_json::from_str(&s).ok())
            .unwrap_or_default();
        if let Some(device) = kept["camera"].as_str().filter(|d| Path::new(d).exists()) {
            return Some(device.to_owned());
        }
        Some(self.list()["cameras"][0]["id"].as_str()?.to_owned())
    }
}
fn options(r: &Record, given: &[OsString], known: &mut Known) -> Result<Vec<OsString>> {
    let given: Vec<_> = given.iter().map(|a| a.to_string_lossy()).collect();
    let has = |names: &[&str]| {
        given.iter().any(|word| {
            names.iter().any(|n| {
                word == n
                    || word
                        .strip_prefix(n)
                        .is_some_and(|rest| rest.starts_with('='))
            })
        })
    };
    let mut all: Vec<String> = vec![];
    let mut add = |name: &str, value: &str| {
        if !has(&[name]) {
            all.extend([name.to_owned(), value.to_owned()]);
        }
    };
    let mut flags = vec![];
    let (kind, what) = r.source.split_once(' ').unwrap_or((&r.source, ""));
    let mut picture = !has(&["--mic-only", "--audio-only"]);
    let mut desktop = picture && !has(&["--camera-only"]);
    if !has(SOURCES) {
        match kind {
            "region" => add("--region", what),
            "window" => {
                let id = (if what == "pick" {
                    Some(what.to_owned())
                } else {
                    known.window(what)
                })
                .with_context(|| format!("{what} has no open window. Choose what to record"))?;
                add("--window", &id);
            }
            "camera" => {
                let device = if r.camera == "off" {
                    known.camera().context("No camera is connected")?
                } else {
                    r.camera.clone()
                };
                add("--camera-only", &device);
                desktop = false;
            }
            "audio" => {
                flags.push("--audio-only");
                (picture, desktop) = (false, false);
            }
            _ if what.is_empty() => (),
            _ => add("--screen", what),
        }
    }
    match if (picture && !desktop) || has(&["--mic-only"]) {
        "off"
    } else {
        r.sound.as_str()
    } {
        "apps" if r.sound_apps.is_empty() => add("--sound", "off"),
        "apps" => {
            if !has(&["--sound"]) {
                for app in &r.sound_apps {
                    flags.extend(["--sound", app]);
                }
            }
        }
        sound => add("--sound", sound),
    }
    let volume = |percent: u32| format!("{}", f64::from(percent) / 100.);
    add("--sound-volume", &volume(r.sound_volume));
    if !has(&["--mic-only", "--mic-standby"]) {
        if desktop && r.microphone == "off" && has(&["--arm"]) && !has(&["--mic"]) {
            add("--mic-standby", "default");
        } else {
            add("--mic", &r.microphone);
        }
    }
    add("--mic-volume", &volume(r.microphone_volume));
    add("--tracks", &r.tracks);
    add("--audio-codec", &r.audio_codec);
    if !has(&["--output"]) {
        add("--format", &r.format);
    }
    if picture {
        add("--quality", &r.quality);
        add("--color", &r.color);
        add("--codec", &r.codec);
        add("--fps", &r.fps);
        add("--scale", &r.scale);
        if r.encoder == "software" {
            flags.push("--software");
        }
        if r.hdr {
            flags.push("--hdr");
        }
    }
    if desktop {
        add("--camera", &r.camera);
        if !has(&["--camera-box", "--position", "--size"]) {
            match r.camera_box.split_once(' ') {
                Some((corner, percent)) => {
                    add("--position", corner);
                    add("--size", percent);
                }
                None => add("--camera-box", &r.camera_box),
            }
        }
        add("--camera-shape", &r.camera_shape);
        if !has(&["--cursor", "--no-cursor"]) {
            flags.push(if r.cursor { "--cursor" } else { "--no-cursor" });
        }
    }
    if r.camera_mirror && picture {
        flags.push("--mirror");
    }
    if !has(&["--replay"]) {
        add("--limit", &r.limit_seconds.to_string());
        add("--limit-size", &r.limit_mb.to_string());
    }
    if !r.keep_awake {
        flags.push("--no-inhibit");
    }
    let mut previous = "";
    for flag in flags {
        let named = previous == "--sound";
        previous = flag;
        if named {
            all.push(format!("app:{flag}"));
        } else if flag == "--sound" || !has(&[flag]) {
            all.push(flag.into());
        }
    }
    Ok(all.into_iter().map(Into::into).collect())
}

#[cfg(feature = "terminal")]
mod view {
    use super::*;
    use crossterm::{
        event::{self, Event, KeyCode, KeyEventKind, KeyModifiers},
        terminal,
    };
    use std::io::ErrorKind;

    struct Raw;
    impl Raw {
        fn begin() -> Result<Self> {
            terminal::enable_raw_mode()?;
            print!("\x1b[?25l");
            Ok(Self)
        }
    }
    impl Drop for Raw {
        fn drop(&mut self) {
            print!("\r\x1b[2K\x1b[?25h");
            let _ = std::io::stdout().flush();
            let _ = terminal::disable_raw_mode();
        }
    }

    pub fn run(c: &Settings, args: Vec<OsString>) -> Result<()> {
        if status().is_some_and(|s| !over(&s)) {
            println!("Already recording. Here it is");
            return watch();
        }
        let log = File::create(runtime("solar-record.log"))?;
        let mut child = engine_command(c)?
            .args(with_choices(c, args)?)
            .stdin(Stdio::null())
            .stdout(Stdio::null())
            .stderr(log)
            .process_group(0)
            .spawn()?;
        while connect("solar-record.sock").is_none() {
            if let Some(code) = child.try_wait()? {
                ensure!(code.success(), "{}", reason());
                return Ok(());
            }
            std::thread::sleep(Duration::from_millis(30));
        }
        watch()
    }
    fn watch() -> Result<()> {
        let mut stream = connect("solar-record.sock").with_context(idle)?;
        writeln!(stream, "watch")?;
        stream.set_read_timeout(Some(Duration::from_millis(40)))?;
        let mut lines = BufReader::new(stream);
        let (mut text, mut last) = (vec![], Value::Null);
        let raw = Raw::begin()?;
        loop {
            match lines.read_until(b'\n', &mut text) {
                Ok(0) => break,
                Ok(_) => {
                    if let Ok(now) = serde_json::from_slice(&text) {
                        last = now;
                        let wide = terminal::size().map_or(80, |(w, _)| usize::from(w));
                        print!("\r\x1b[2K{}", shown(&last, wide));
                        std::io::stdout().flush()?;
                    }
                    text.clear();
                    if over(&last) {
                        break;
                    }
                }
                Err(e) if matches!(e.kind(), ErrorKind::WouldBlock | ErrorKind::TimedOut) => (),
                Err(_) => break,
            }
            while event::poll(Duration::ZERO)? {
                let Event::Key(key) = event::read()? else {
                    continue;
                };
                if key.kind == KeyEventKind::Release {
                    continue;
                }
                let control = key.modifiers.contains(KeyModifiers::CONTROL);
                match key.code {
                    KeyCode::Char('q') => drop(ask(if last["replay"] == true && filming(&last) {
                        "record stop"
                    } else {
                        "stop"
                    })),
                    KeyCode::Char('c') if control => drop(ask("stop")),
                    KeyCode::Char(' ' | 'p') => drop(ask("toggle-pause")),
                    KeyCode::Char('m') => drop(ask("toggle-mute")),
                    _ => (),
                }
            }
        }
        drop(raw);
        println!("{}", farewell(&last)?);
        Ok(())
    }
    fn reach(peak: f64) -> f64 {
        if peak <= 0. {
            return 0.;
        }
        (20. * peak.log10() / 48. + 1.).clamp(0., 1.)
    }
    pub(super) fn shown(s: &Value, wide: usize) -> String {
        let state = match s["state"].as_str() {
            Some("paused") => "\x1b[33mPaused\x1b[0m",
            Some("saving") => "Saving",
            Some("ready" | "preparing") => "Getting ready",
            _ if !filming(s) => "\x1b[36mInstant replay\x1b[0m",
            _ => "\x1b[31m●\x1b[0m Recording",
        };
        let mut parts = vec![state.to_owned(), time(s)];
        if filming(s) {
            parts.push(size(s["bytes"].as_i64().unwrap_or(0)));
        }
        for (is, muted, level, name) in [
            ("sound", "soundMuted", "soundLevel", "sound"),
            ("mic", "muted", "micLevel", "mic"),
        ] {
            if s[is] != true {
                continue;
            }
            let lit = (reach(s[level].as_f64().unwrap_or(0.)) * 8.).round() as usize;
            parts.push(if s[muted] == true {
                format!("{name} off")
            } else {
                format!(
                    "{name} \x1b[32m{}\x1b[90m{}\x1b[0m",
                    "▮".repeat(lit),
                    "▯".repeat(8 - lit)
                )
            });
        }
        if let Some(text) = s["notice"]["text"].as_str() {
            parts.push(format!("\x1b[33m{text}\x1b[0m"));
        }
        parts.push("\x1b[90mq stops and saves, space pauses, m mutes\x1b[0m".into());
        let mut line = String::new();
        let mut used = 0;
        for part in parts {
            let long = unicode_width::UnicodeWidthStr::width(plain(&part).as_str());
            if used + long + 2 > wide {
                break;
            }
            line += if used > 0 { "  " } else { "" };
            line += &part;
            used += long + 2;
        }
        line
    }
    pub(super) fn plain(text: &str) -> String {
        let mut inside = false;
        text.chars()
            .filter(|c| {
                let hidden = inside || *c == '\x1b';
                inside = hidden && *c != 'm';
                !hidden
            })
            .collect()
    }
}
#[cfg(not(feature = "terminal"))]
mod view {
    use super::*;
    pub fn run(c: &Settings, args: Vec<OsString>) -> Result<()> {
        engine(c, &with_choices(c, args)?)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    #[test]
    fn instant_recording_only_skips_the_countdown_for_this_launch() {
        let mut saved = Settings::default();
        saved.record.countdown = 8;
        saved.record.source = "region 0,0 420x864".into();
        saved.record.microphone = "default".into();
        let launch = |now| {
            let mut cmd = Command::new("solar-capture");
            start_settings(&mut cmd, &saved, now);
            let (_, value) = cmd
                .get_envs()
                .find(|(key, _)| *key == "SOLAR_RECORD")
                .unwrap();
            serde_json::from_slice::<Value>(value.unwrap().as_encoded_bytes()).unwrap()
        };
        let original = launch(false);
        let mut immediate = original.clone();
        immediate["countdown"] = json!(0);
        assert_eq!(launch(true), immediate);
        assert_eq!(launch(false), original);
    }

    fn asked(r: &Record, given: &[&str]) -> String {
        let given: Vec<OsString> = given.iter().map(Into::into).collect();
        let mut known = Known {
            list: Some(
                json!({"windows": [{"id": "a1", "app": "kitty"}, {"id": 77, "app": "gimp"}],
                "cameras": [{"id": "/dev/video4"}]}),
            ),
        };
        options(r, &given, &mut known)
            .map(|all| {
                all.iter()
                    .map(|a| a.to_string_lossy())
                    .collect::<Vec<_>>()
                    .join(" ")
            })
            .unwrap_or_else(|e| format!("{e:#}"))
    }
    #[test]
    fn explicit_replay_target_overrides_saved_camera_and_window() {
        let record = Record {
            source: "window kitty".into(),
            camera: "/dev/video4".into(),
            sound: "apps".into(),
            sound_apps: vec![],
            ..Default::default()
        };
        let defaults = asked(
            &record,
            &["--replay", "60", "--camera", "off", "--window", "77"],
        );
        assert!(!defaults.contains("--camera "), "{defaults}");
        assert!(!defaults.contains("--window"), "{defaults}");
        assert!(defaults.contains("--sound off"), "{defaults}");
    }

    #[test]
    fn choices_become_options() {
        let plain = asked(&Record::default(), &[]);
        for part in [
            "--sound system",
            "--mic off",
            "--format mp4",
            "--quality high",
            "--fps 60",
            "--cursor",
            "--position br --size 24",
        ] {
            assert!(plain.contains(part), "{part} in {plain}");
        }
        assert!(!plain.contains("--screen") && !plain.contains("--no-inhibit"));
        let r = Record {
            source: "region 0,0 420x864".into(),
            sound: "apps".into(),
            sound_apps: vec!["Firefox".into(), "Spotify".into()],
            sound_volume: 150,
            camera: "/dev/video0".into(),
            camera_box: "0.7,0.7,0.2".into(),
            camera_mirror: true,
            cursor: false,
            keep_awake: false,
            hdr: true,
            limit_seconds: 90,
            ..Default::default()
        };
        let all = asked(&r, &[]);
        for part in [
            "--region 0,0 420x864",
            "--sound app:Firefox --sound app:Spotify",
            "--sound-volume 1.5",
            "--camera-box 0.7,0.7,0.2",
            "--mirror",
            "--no-cursor",
            "--no-inhibit",
            "--hdr",
            "--limit 90",
        ] {
            assert!(all.contains(part), "{part} in {all}");
        }
    }
    #[test]
    fn typed_options_win() {
        let r = Record {
            source: "region 0,0 420x864".into(),
            sound: "apps".into(),
            sound_apps: vec!["Firefox".into()],
            ..Default::default()
        };
        let all = asked(
            &r,
            &[
                "--screen",
                "DP-1",
                "--fps=30",
                "--sound",
                "off",
                "--output",
                "a.mkv",
                "--no-cursor",
            ],
        );
        for part in ["--region", "--fps", "--sound app", "--format", "--cursor"] {
            assert!(!all.contains(part), "{part} in {all}");
        }
        let voice = asked(&r, &["--mic-only", "default"]);
        assert!(
            !voice.contains("--camera") && !voice.contains("--mic off"),
            "{voice}"
        );
    }
    #[test]
    fn sources() {
        let of = |source: &str| {
            let r = Record {
                source: source.into(),
                ..Default::default()
            };
            asked(&r, &[])
        };
        assert!(of("screen DP-2").contains("--screen DP-2"));
        assert!(of("window kitty").contains("--window a1"));
        assert!(of("window gimp").contains("--window 77"));
        assert_eq!(
            of("window firefox"),
            "firefox has no open window. Choose what to record"
        );
        let camera = of("camera");
        assert!(camera.contains("--camera-only /dev/video4") && !camera.contains("--cursor"));
        let audio = of("audio");
        assert!(audio.contains("--audio-only") && !audio.contains("--fps"));
    }
    #[test]
    fn input_isolation() {
        let r = Record::default();
        for only in ["--camera-only", "--mic-only"] {
            let call = asked(&r, &[only, "test"]);
            assert!(
                call.contains("--sound off") && !call.contains("--screen"),
                "{call}"
            );
        }
        let armed = asked(&r, &["--arm"]);
        assert!(armed.contains("--mic-standby default") && !armed.contains("--mic off"));
        let active = asked(&r, &["--arm", "--mic", "default"]);
        assert!(!active.contains("--mic ") && !active.contains("--mic-standby"));
    }
    #[test]
    fn times_and_sizes() {
        assert_eq!([clock(61_900), clock(3_661_000)], ["1:01", "1:01:01"]);
        assert_eq!(
            [size(1_400_000), size(2_500_000_000)],
            ["1.4 MB", "2.50 GB"]
        );
    }
    #[cfg(feature = "terminal")]
    #[test]
    fn the_live_line_fits() {
        let s = json!({"state": "recording", "ms": 42_000, "bytes": 3_400_000, "sound": true,
            "soundLevel": 0.5, "mic": true, "muted": true});
        let line = view::plain(&view::shown(&s, 100));
        assert!(
            line.starts_with("● Recording  0:42  3.4 MB  sound ▮"),
            "{line}"
        );
        assert!(line.contains("mic off") && line.contains("q stops"));
        for wide in 1..100 {
            assert!(view::plain(&view::shown(&s, wide)).chars().count() <= wide);
        }
    }
}
