use anyhow::{Result, bail, ensure};
use clap::{Args, Parser, Subcommand};
use serde::Serialize;
use std::collections::BTreeMap;
use std::ffi::OsString;
use std::path::PathBuf;

use crate::schema::App;

#[derive(Parser)]
#[command(version, disable_help_subcommand = true)]
pub struct Cli {
    #[command(subcommand)]
    pub action: Action,
}

const SHARED: &[&str] = &[
    "ocr",
    "modules",
    "config",
    "completions",
    "run",
    "preferences",
];
const CAPTURING: &[&str] = &["shot", "record", "color", "screen", "camera", "voice"];

pub fn command(here: App, installed: impl Fn(App) -> bool) -> clap::Command {
    use clap::CommandFactory;
    let mut tree = Cli::command().name(here.name()).bin_name(here.name());
    let mut help = String::from(match here {
        App::Lunar => {
            "Play, view and edit pictures, video and sound\n\nUsage: lunar [FILE, FOLDER or URL]\n       lunar COMMAND [OPTIONS]\n"
        }
        App::Solar => {
            "Take screenshots and record the screen, camera and sound\n\n\
             Usage: solar           select an area and draw on it\n       solar COMMAND [OPTIONS]\n\n\
             Recording\n  start        Start recording with the last choices\n  stop         Stop and save\n  \
             pause        Pause the recording\n  resume       Go on after a pause\n"
        }
    });
    let group = |name: &str| match name {
        _ if SHARED.contains(&name) => None,
        _ if CAPTURING.contains(&name) => Some(App::Solar),
        _ => Some(App::Lunar),
    };
    for (title, app) in [
        (here.title(), Some(here)),
        (here.other().title(), Some(here.other())),
        ("Both", None),
    ] {
        if app.is_some_and(|app| !installed(app)) {
            continue;
        }
        help += &format!("\n{title}\n");
        for sub in tree.get_subcommands().filter(|s| !s.is_hide_set()) {
            if group(sub.get_name()) == app {
                let about = sub.get_about().map(ToString::to_string);
                help += &format!("  {:<12} {}\n", sub.get_name(), about.unwrap_or_default());
            }
        }
    }
    help += &format!(
        "\nAdd --help to any command for its options, for example: {} ",
        here.name()
    );
    help += match here {
        App::Lunar => "export --help",
        App::Solar => "record --help",
    };
    let missing: Vec<String> = tree
        .get_subcommands()
        .map(|s| s.get_name().to_owned())
        .filter(|name| group(name).is_some_and(|app| !installed(app)))
        .collect();
    for name in missing {
        tree = tree.mut_subcommand(name, |s| s.hide(true));
    }
    tree.override_help(help)
}

#[derive(Subcommand)]
pub enum Action {
    /// Open images and play media in the graphical viewer
    Open(View),
    /// Start the graphical player
    Play(View),
    /// Open with editing tools visible
    Edit(View),
    /// Compare files using a movable divider
    Compare { left: String, right: String },
    /// Interactive terminal viewer and folder browser
    #[cfg(feature = "terminal")]
    Tui(View),
    /// Take a screenshot of the screen, a window or an area
    #[command(disable_help_flag = true, alias = "capture")]
    Shot {
        #[arg(trailing_var_arg = true, allow_hyphen_values = true)]
        args: Vec<OsString>,
    },
    /// Record the screen, a window, an area, the camera or a microphone
    #[command(disable_help_flag = true)]
    Record {
        #[arg(trailing_var_arg = true, allow_hyphen_values = true)]
        args: Vec<OsString>,
    },
    /// Choose the screen, window or region to record
    Screen,
    /// Open the voice recorder
    Voice,
    /// Open the camera
    Camera,
    /// Change app preferences
    Preferences,
    /// Pick a color from the screen
    Color,
    /// Inspect codec, duration, dimensions and metadata
    Info {
        file: String,
        #[arg(long)]
        json: bool,
    },
    /// Extract text from a file, selected region or video timestamp
    Ocr {
        file: String,
        #[arg(long, hide = true)]
        live: bool,
        #[arg(long)]
        json: bool,
        #[arg(long)]
        at: Option<String>,
        #[arg(long)]
        page: Option<u32>,
        #[arg(long)]
        region: Option<String>,
        #[arg(long)]
        model: Option<String>,
    },
    /// Run the configured speech-to-text extension
    Transcribe { file: String },
    /// Export a new file without changing the source
    #[cfg(feature = "export")]
    Export(crate::export::Export),
    /// Invoke an extension by its configured name
    Run {
        name: String,
        #[arg(last = true)]
        args: Vec<String>,
    },
    /// Invoke the extensions registered for an event
    #[command(hide = true)]
    Hook {
        event: String,
        #[arg(required = true)]
        args: Vec<String>,
    },
    /// Show or change optional components
    Modules {
        #[command(subcommand)]
        op: Option<Modules>,
    },
    /// Print shell completions
    Completions { shell: clap_complete::Shell },
    /// See and change the settings of both apps
    Config {
        #[command(subcommand)]
        op: Option<Config>,
    },
}

#[derive(Subcommand)]
pub enum Config {
    /// Every setting with its value and meaning
    List {
        #[arg(long)]
        json: bool,
    },
    /// Print one setting
    Get { key: String },
    /// Change settings, for example: config set record.fps 120
    Set {
        #[arg(num_args = 2.., required = true, value_names = ["KEY", "VALUE"], allow_hyphen_values = true)]
        pairs: Vec<String>,
    },
    /// Restore defaults, optionally applying other changes in the same save
    Unset {
        #[arg(num_args = 1.., required = true, value_name = "KEY")]
        keys: Vec<String>,
        #[arg(long = "set", num_args = 2.., value_names = ["KEY", "VALUE"], allow_hyphen_values = true)]
        pairs: Vec<String>,
    },
    /// Open the settings file in your editor
    Edit { app: Option<App> },
    /// Look for mistakes in the settings files
    Check,
    /// Print where the settings file is
    Path { app: Option<App> },
    /// Create a settings file that explains every option
    Init { app: Option<App> },
    /// Print the settings in effect as TOML
    Show,
}
#[derive(Subcommand)]
pub enum Modules {
    Enable {
        names: Vec<String>,
    },
    Disable {
        names: Vec<String>,
    },
    List {
        #[arg(long)]
        json: bool,
    },
}

#[derive(Args, Default, Clone, Debug, Serialize)]
pub struct View {
    /// Files, a directory or a URL
    pub files: Vec<String>,
    /// Initial position in seconds, MM:SS or HH:MM:SS
    #[arg(long)]
    pub start: Option<String>,
    #[arg(long, conflicts_with = "length")]
    pub end: Option<String>,
    #[arg(long)]
    pub length: Option<String>,
    /// Playback rate (0.01 to 100)
    #[arg(long)]
    pub speed: Option<f64>,
    /// Volume in percent
    #[arg(long)]
    pub volume: Option<f64>,
    /// Loop a source interval, e.g. 2s:8s or 01:10..01:30
    #[arg(long = "loop")]
    pub repeat: Option<String>,
    #[arg(long)]
    pub repeat_file: bool,
    #[arg(long)]
    pub reverse: bool,
    #[arg(long)]
    pub pause: bool,
    #[arg(long)]
    pub mute: bool,
    #[arg(long)]
    pub fullscreen: bool,
    /// Initial viewing area, e.g. 1280x720
    #[arg(long)]
    pub fit: Option<String>,
    /// Stream height limit for compatible yt-dlp sources, e.g. 1080p
    #[arg(long)]
    pub quality: Option<String>,
    /// HLS bitrate preference in bits per second
    #[arg(long)]
    pub bitrate: Option<u32>,
    #[arg(long)]
    pub audio_track: Option<u32>,
    #[arg(long)]
    pub sub_track: Option<u32>,
    #[arg(long)]
    pub subtitle: Option<PathBuf>,
    #[arg(long)]
    pub no_audio: bool,
    #[arg(long)]
    pub no_video: bool,
    #[arg(long)]
    pub profile: Option<String>,
    /// Extra mpv options, e.g. --mpv audio-delay=0.15
    #[arg(long)]
    pub mpv: Vec<String>,
}

pub fn seconds(s: &str) -> Result<f64> {
    let s = s.trim().strip_suffix('s').unwrap_or(s.trim());
    let parts: Vec<_> = s.split(':').collect();
    ensure!(
        (1..=3).contains(&parts.len()),
        "expected seconds, MM:SS or HH:MM:SS"
    );
    let mut secs = 0.;
    for (i, v) in parts.iter().enumerate() {
        let n: f64 = v.parse()?;
        ensure!(
            n.is_finite()
                && n >= 0.
                && (i == 0 || n < 60.)
                && (i + 1 == parts.len() || n.fract() == 0.),
            "invalid time: {s}"
        );
        secs = secs * 60. + n;
    }
    ensure!(secs.is_finite(), "time too large");
    Ok(secs)
}

pub fn size(s: &str) -> Result<(u32, u32)> {
    let Some((x, y)) = s.split_once('x') else {
        bail!("expected WIDTHxHEIGHT")
    };
    let (w, h) = (x.parse()?, y.parse()?);
    ensure!(
        (1..=65535).contains(&w) && (1..=65535).contains(&h),
        "size out of range"
    );
    Ok((w, h))
}

impl View {
    pub fn playback(&self, mut kv: BTreeMap<String, String>) -> Result<BTreeMap<String, String>> {
        let mut set = |k: &str, v: String| {
            kv.insert(k.into(), v);
        };
        let start = self.start.as_deref().map(seconds).transpose()?;
        let low = start.unwrap_or_default();
        let high = if let Some(s) = &self.end {
            let end = seconds(s)?;
            ensure!(end > low, "end must follow start");
            Some(end)
        } else if let Some(s) = &self.length {
            let length = seconds(s)?;
            ensure!(length > 0. && (low + length).is_finite(), "invalid length");
            Some(low + length)
        } else {
            None
        };
        if self.reverse {
            if let Some(n) = high {
                set("start", n.to_string());
            }
            if start.is_some() || high.is_some() {
                set("end", low.to_string());
            }
        } else {
            if let Some(a) = start {
                set("start", a.to_string());
            }
            if let Some(n) = high {
                if let Some(raw) = &self.length {
                    set("length", seconds(raw)?.to_string());
                } else {
                    set("end", n.to_string());
                }
            }
        }
        if let Some(n) = self.speed {
            ensure!((0.01..=100.).contains(&n), "invalid speed");
            set("speed", n.to_string());
        }
        if let Some(n) = self.volume {
            ensure!((0.0..=1000.).contains(&n), "invalid volume");
            set("volume", n.to_string());
        }
        if let Some(s) = &self.repeat {
            let Some((a, b)) = s.split_once("..").or_else(|| s.split_once(':')) else {
                bail!("expected --loop START:END")
            };
            let (a, b) = (seconds(a)?, seconds(b)?);
            ensure!(b > a, "loop end must follow start");
            set("ab-loop-a", a.to_string());
            set("ab-loop-b", b.to_string());
            if start.is_none() && !(self.reverse && high.is_some()) {
                set("start", if self.reverse { b } else { a }.to_string());
            }
        }
        if self.repeat_file {
            set("loop-file", "inf".into());
        }
        if self.reverse {
            set("play-direction", "backward".into());
        }
        if self.pause {
            set("pause", "yes".into());
        }
        if self.mute {
            set("mute", "yes".into());
        }
        if self.no_video {
            set("vid", "no".into());
        }
        if self.no_audio {
            set("aid", "no".into());
        }
        if let Some(id) = self.audio_track {
            set("aid", id.to_string());
        }
        if let Some(id) = self.sub_track {
            set("sid", id.to_string());
        }
        if let Some(p) = &self.subtitle {
            set("sub-files-append", p.canonicalize()?.display().to_string());
        }
        if let Some(q) = &self.quality {
            let h: u32 = q.trim_end_matches('p').parse()?;
            ensure!(h > 0, "invalid quality");
            set("ytdl-format", crate::config::stream_format(h));
        }
        if let Some(b) = self.bitrate {
            ensure!(b <= i32::MAX as u32, "bitrate too large");
            set("hls-bitrate", b.to_string());
        }
        if let Some(s) = &self.fit {
            size(s)?;
        }
        for m in &self.mpv {
            let Some((k, v)) = m.split_once('=') else {
                bail!("expected --mpv NAME=VALUE")
            };
            ensure!(
                k.starts_with(|c: char| c.is_ascii_alphabetic())
                    && k.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'-'),
                "invalid mpv option name"
            );
            ensure!(
                !matches!(
                    k,
                    "vo" | "wid"
                        | "input-ipc-server"
                        | "terminal"
                        | "idle"
                        | "input-terminal"
                        | "input-default-bindings"
                        | "force-window"
                ),
                "option {k} controlled by Lunar"
            );
            set(k, v.into());
        }
        if let Some(volume) = kv.get("volume").and_then(|v| v.parse::<f64>().ok())
            && volume > 130.
        {
            kv.entry("volume-max".to_string())
                .or_insert_with(|| volume.to_string());
        }
        Ok(kv)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn timecodes() {
        assert_eq!(seconds("01:04:02.5").unwrap(), 3842.5);
        assert_eq!(seconds("65s").unwrap(), 65.);
        for v in ["1:67", "NaN", "-1", "3::", "inf", "2.1:12", ""] {
            assert!(seconds(v).is_err());
        }
    }
    #[test]
    fn command_tree() {
        for app in [App::Lunar, App::Solar] {
            command(app, |_| true).debug_assert();
            let help = |both: bool| command(app, |a| both || a == app).render_help().to_string();
            let together = help(true);
            let alone = help(false);
            assert!(together.contains("\n  shot "));
            for (name, built) in [
                ("open", true),
                ("export", cfg!(feature = "export")),
                ("tui", cfg!(feature = "terminal")),
            ] {
                let entry = format!("\n  {name} ");
                assert_eq!(together.contains(&entry), built);
                assert_eq!(alone.contains(&entry), built && app == App::Lunar);
            }
            assert_eq!(alone.contains("\n  record "), app == App::Solar);
        }
    }
    #[test]
    fn reversed_range() {
        let view = View {
            start: Some("0.4".into()),
            length: Some("1.2".into()),
            reverse: true,
            ..Default::default()
        };
        let controls = view.playback(BTreeMap::new()).unwrap();
        assert_eq!(controls["start"], "1.6");
        assert_eq!(controls["end"], "0.4");
    }
    #[test]
    fn ranges() {
        let view = View {
            reverse: true,
            repeat: Some("02:00..02:03".into()),
            ..Default::default()
        };
        let p = view.playback(BTreeMap::new()).unwrap();
        assert_eq!(p["start"], "123");
        assert_eq!(p["ab-loop-a"], "120");
        assert!(
            View {
                repeat: Some("20:1".into()),
                ..Default::default()
            }
            .playback(BTreeMap::new())
            .is_err()
        );
        assert!(size("0x300").is_err());
    }
}
