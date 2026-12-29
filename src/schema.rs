use anyhow::{Result, bail, ensure};
use std::{env, fs, os::unix::fs::MetadataExt, path::Path};

#[derive(Clone, Copy, PartialEq, Eq, Debug, clap::ValueEnum)]
pub enum App {
    Lunar,
    Solar,
}
impl App {
    pub fn here() -> Self {
        let solar = env::args_os()
            .next()
            .is_some_and(|p| Path::new(&p).file_name().is_some_and(|s| s == "solar"));
        if solar { Self::Solar } else { Self::Lunar }
    }
    pub fn name(self) -> &'static str {
        match self {
            Self::Lunar => "lunar",
            Self::Solar => "solar",
        }
    }
    pub fn title(self) -> &'static str {
        match self {
            Self::Lunar => "Lunar",
            Self::Solar => "Solar",
        }
    }
    pub fn other(self) -> Self {
        match self {
            Self::Lunar => Self::Solar,
            Self::Solar => Self::Lunar,
        }
    }
    pub fn installed(self) -> bool {
        self == Self::here()
            || env::current_exe().ok().is_some_and(|exe| {
                let companion = exe.with_file_name(self.name());
                match (fs::metadata(exe), fs::metadata(companion)) {
                    (Ok(a), Ok(b)) => a.dev() == b.dev() && a.ino() == b.ino(),
                    _ => false,
                }
            })
    }
}

#[derive(Clone, Copy)]
pub enum Kind {
    Flag,
    Whole(i64, i64),
    Number(f64, f64),
    Choice(&'static [&'static str]),
    Color,
    Text,
    List,
    Rate,
    Source,
    Place,
}
pub struct Key {
    pub app: App,
    pub name: &'static str,
    pub kind: Kind,
    pub help: &'static str,
}
impl Key {
    pub fn check(&self, value: &toml::Value) -> Result<()> {
        let number = value
            .as_float()
            .or_else(|| value.as_integer().map(|n| n as f64));
        match self.kind {
            Kind::Whole(low, high) => ensure!(
                value
                    .as_integer()
                    .is_some_and(|n| (low..=high).contains(&n)),
                "{} takes a whole number from {low} to {high}",
                self.name
            ),
            Kind::Number(low, high) => ensure!(
                number.is_some_and(|n| (low..=high).contains(&n)),
                "{} takes a number from {low} to {high}",
                self.name
            ),
            Kind::Choice(names) => ensure!(
                value.as_str().is_some_and(|s| names.contains(&s)),
                "{} takes {}",
                self.name,
                names.join(", ")
            ),
            Kind::Color => ensure!(
                value.as_str().is_some_and(|s| s.len() == 7
                    && s.starts_with('#')
                    && s[1..].bytes().all(|b| b.is_ascii_hexdigit())),
                "{} takes a color such as #101116",
                self.name
            ),
            Kind::Flag => ensure!(value.is_bool(), "{} takes true or false", self.name),
            Kind::Text => ensure!(value.is_str(), "{} takes text", self.name),
            Kind::List => ensure!(
                value
                    .as_array()
                    .is_some_and(|a| a.iter().all(|v| v.is_str())),
                "{} takes names with commas between them",
                self.name
            ),
            Kind::Rate => ensure!(
                value
                    .as_str()
                    .is_some_and(|s| matches!(s, "display" | "content")
                        || s.parse().is_ok_and(|n: u32| (1..=240).contains(&n))),
                "{} takes display, content or a number from 1 to 240",
                self.name
            ),
            Kind::Source => ensure!(
                value.as_str().is_some_and(source),
                "{} takes screen [NAME], region X,Y WxH, window APP, camera or audio",
                self.name
            ),
            Kind::Place => ensure!(
                value.as_str().is_some_and(place),
                "{} takes X,Y,WIDTH as parts of the picture, or a corner such as br 24",
                self.name
            ),
        }
        Ok(())
    }
    pub fn describe(&self) -> serde_json::Value {
        use serde_json::json;
        match self.kind {
            Kind::Flag => json!({"type": "flag"}),
            Kind::Whole(low, high) => json!({"type": "whole", "min": low, "max": high}),
            Kind::Number(low, high) => json!({"type": "number", "min": low, "max": high}),
            Kind::Choice(names) => json!({"type": "choice", "choices": names}),
            Kind::Color => json!({"type": "color"}),
            Kind::List => json!({"type": "list"}),
            Kind::Text | Kind::Rate | Kind::Source | Kind::Place => json!({"type": "text"}),
        }
    }
    pub fn read(&self, text: &str) -> Result<toml::Value> {
        let value = match self.kind {
            Kind::Flag => match text {
                "true" | "on" | "yes" => true.into(),
                "false" | "off" | "no" => false.into(),
                _ => bail!("{} takes true or false", self.name),
            },
            Kind::Whole(..) => text
                .parse::<i64>()
                .map_or_else(|_| text.into(), toml::Value::Integer),
            Kind::Number(..) => text
                .parse::<f64>()
                .map_or_else(|_| text.into(), toml::Value::Float),
            Kind::List => text
                .split(',')
                .map(str::trim)
                .filter(|s| !s.is_empty())
                .collect::<Vec<_>>()
                .into(),
            _ => text.into(),
        };
        self.check(&value)?;
        Ok(value)
    }
}

fn source(text: &str) -> bool {
    let (kind, rest) = text.split_once(' ').unwrap_or((text, ""));
    match kind {
        "screen" => true,
        "window" => !rest.is_empty(),
        "camera" | "audio" => rest.is_empty(),
        "region" => rest.split_once(' ').is_some_and(|(at, size)| {
            let side = |t: &str| t.parse().is_ok_and(|n: u32| n > 0);
            at.split_once(',')
                .is_some_and(|(x, y)| x.parse::<i32>().is_ok() && y.parse::<i32>().is_ok())
                && size
                    .split_once('x')
                    .is_some_and(|(w, h)| side(w) && side(h))
        }),
        _ => false,
    }
}
fn place(text: &str) -> bool {
    if let Some((corner, percent)) = text.split_once(' ') {
        return matches!(corner, "tl" | "tr" | "bl" | "br")
            && percent.parse().is_ok_and(|n: u32| (10..=50).contains(&n));
    }
    let parts: Vec<f64> = text.split(',').filter_map(|p| p.parse().ok()).collect();
    text.split(',').count() == 3
        && parts.len() == 3
        && parts.iter().all(|p| (0. ..=1.).contains(p))
        && parts[2] >= 0.02
}

macro_rules! keys {
    ($($app:ident $name:literal $kind:expr, $help:literal;)*) => {
        &[$(Key { app: App::$app, name: $name, kind: $kind, help: $help }),*]
    };
}
use Kind::*;
pub const KEYS: &[Key] = keys! {
    Lunar "viewer.animation" Flag, "Animate the interface";
    Lunar "viewer.background" Color, "Color behind pictures";
    Lunar "viewer.slideshow_seconds" Number(0.1, 86400.), "Seconds each picture stays in a slideshow";
    Lunar "viewer.image_cache_mib" Whole(0, 8192), "Memory for pictures kept ready, in MiB";
    Lunar "playback.volume" Number(0., 1000.), "Starting volume in percent";
    Lunar "playback.speed" Number(0.01, 100.), "Starting speed";
    Lunar "playback.repeat" Flag, "Start again when a file ends";
    Lunar "playback.subtitles" Flag, "Show subtitles when a file has them";
    Lunar "playback.subtitle_language" Text, "Preferred subtitle languages in order, for example vi,en";
    Lunar "playback.audio_language" Text, "Preferred sound languages in order, for example ja,en";
    Lunar "playback.stream_height" Whole(0, 4320), "Highest web video height, 0 for the best available";
    Lunar "playback.hardware_decoding" Text, "Decoder choice, as in mpv --hwdec";
    Solar "capture.directory" Text, "Folder for screenshots";
    Solar "capture.filename" Text, "Screenshot file name, with strftime fields";
    Solar "capture.on_click" Text, "Clicking the notification: open, edit, reveal or a program path";
    Solar "capture.hold_ms" Whole(50, 5000), "How long to hold Print before it counts as a hold, in ms";
    Solar "capture.clipboard" Flag, "Copy each screenshot";
    Solar "capture.notification" Flag, "Show a notification when something is saved";
    Solar "capture.cursor" Flag, "Include the mouse pointer in screenshots";
    Solar "capture.animation" Flag, "Animate the selection screen";
    Solar "record.directory" Text, "Folder for recordings";
    Solar "record.filename" Text, "Recording file name, with strftime fields and %app for the program in front";
    Solar "record.app_folders" Flag, "Give each program a folder of its own";
    Solar "record.source" Source, "What to record: screen [NAME], region X,Y WxH, window APP, camera or audio";
    Solar "record.quality" Choice(&["small", "high", "best"]), "Small files, high quality, or best for editing";
    Solar "record.color" Choice(&["420", "444"]), "420 plays everywhere, 444 keeps colored text sharp";
    Solar "record.format" Choice(&["mp4", "mkv", "mov", "webm"]), "File format";
    Solar "record.codec" Choice(&["auto", "h264", "hevc", "av1"]), "Video codec, auto picks one that plays everywhere";
    Solar "record.encoder" Choice(&["auto", "software"]), "auto uses the graphics card when it can";
    Solar "record.hdr" Flag, "Require HDR output (currently unsupported)";
    Solar "record.fps" Rate, "Frames per second, display, or content to follow what changes";
    Solar "record.scale" Choice(&["original", "2160", "1440", "1080", "720"]), "Height of the video";
    Solar "record.countdown" Whole(0, 60), "Seconds to count down before recording, 0 for none";
    Solar "record.limit_seconds" Whole(0, 604800), "Stop after this many seconds, 0 for never";
    Solar "record.limit_mb" Whole(0, 16000000), "Stop at this file size in MB, 0 for never";
    Solar "record.sound" Text, "Computer sound: system, apps, off or a PipeWire source name";
    Solar "record.sound_apps" List, "Programs to hear when sound is apps, with commas between them";
    Solar "record.sound_volume" Whole(0, 200), "Volume of the computer's sound in percent";
    Solar "record.microphone" Text, "Microphone: off, default or a PipeWire source name";
    Solar "record.microphone_volume" Whole(0, 200), "Volume of the microphone in percent";
    Solar "record.tracks" Choice(&["separate", "mix"]), "separate adds a track for each source after the mix";
    Solar "record.audio_codec" Choice(&["auto", "aac", "opus"]), "Sound codec";
    Solar "record.camera" Text, "Camera over the picture: off or a device such as /dev/video0";
    Solar "record.camera_box" Place, "Camera place: X,Y,WIDTH as parts of the picture, or a corner such as br 24";
    Solar "record.camera_shape" Choice(&["rounded", "round"]), "Shape of the camera picture";
    Solar "record.camera_mirror" Flag, "Show the camera like a mirror";
    Solar "record.cursor" Flag, "Include the mouse pointer in recordings";
    Solar "record.controls" Choice(&["auto", "always", "never"]), "When the controls are on screen while recording";
    Solar "record.frame" Flag, "Outline the recorded screen or mark the corners of a region";
    Solar "record.keep_awake" Flag, "Keep the screen on and unlocked while recording";
    Solar "record.replay_seconds" Whole(15, 1800), "How much instant replay keeps, in seconds";
    Solar "record.replay_storage" Choice(&["memory", "disk"]), "Where instant replay keeps it";
    Solar "record.replay_autostart" Flag, "Start instant replay when the desktop starts";
    Solar "record.replay_on_battery" Flag, "Allow instant replay to start on battery power";
};

pub const MODULES: &[(&str, Option<App>)] = &[
    ("gui", Some(App::Lunar)),
    ("terminal", Some(App::Lunar)),
    ("image", Some(App::Lunar)),
    ("playback", Some(App::Lunar)),
    ("streaming", Some(App::Lunar)),
    ("comparison", Some(App::Lunar)),
    ("metadata", Some(App::Lunar)),
    ("export", Some(App::Lunar)),
    ("transcribe", Some(App::Lunar)),
    ("capture", Some(App::Solar)),
    ("record", Some(App::Solar)),
    ("color", Some(App::Solar)),
    ("annotation", None),
    ("text", None),
    ("visual_search", None),
    ("extensions", None),
];
pub const PROVIDERS: &[&str] = &[
    "ocr",
    "transcribe",
    "visual_search",
    "playback",
    "export",
    "capture",
    "record",
    "metadata",
    "streaming",
    "color",
    "open",
    "edit",
    "terminal",
    "comparison",
];
pub const HOOKS: &[&str] = &[
    "after_capture",
    "after_record",
    "after_export",
    "on_image_open",
    "on_media_open",
];

pub fn key(name: &str) -> Option<&'static Key> {
    KEYS.iter().find(|k| k.name == name)
}
pub fn owner(section: &str, name: &str) -> Option<App> {
    match (section, name) {
        ("viewer" | "playback" | "bindings" | "profiles", _) => Some(App::Lunar),
        ("capture" | "record", _) => Some(App::Solar),
        ("providers", "capture" | "record" | "color") => Some(App::Solar),
        ("hooks", "after_capture" | "after_record") => Some(App::Solar),
        ("modules", _) => MODULES.iter().find(|m| m.0 == name).and_then(|m| m.1),
        ("extensions", _) | ("providers", "ocr" | "visual_search") => None,
        _ => Some(App::Lunar),
    }
}
