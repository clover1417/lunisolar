use std::{
    env,
    ffi::CString,
    path::{Path, PathBuf},
};

use anyhow::{Result, bail, ensure};
use clap::Parser;

use crate::shape::Rect;

#[derive(Parser, Debug)]
#[command(
    name = "solar record",
    about = "Record the screen, a window, a region, a camera or sound",
    after_help = "While recording: status, watch, pause, resume, toggle-pause, mute [sound], unmute [sound], \
                  toggle-mute, volume mic|sound 0..2, camera on|off, camera move X Y W, save [SECONDS], \
                  record start, record stop, stop [at MS], discard\nlist [--json] shows everything that can be recorded"
)]
pub struct Args {
    /// Control a running recording
    #[arg(value_name = "COMMAND", num_args = 0.., allow_negative_numbers = true)]
    pub command: Vec<String>,
    /// Screen to record, by its name
    #[arg(long, value_name = "DISPLAY")]
    pub screen: Option<String>,
    /// Logical rectangle, e.g. "20,10 800x600"
    #[arg(long, value_name = "RECT", allow_hyphen_values = true)]
    pub region: Option<String>,
    /// A window from "list", an X11 window ID, or pick
    #[arg(long, value_name = "ID")]
    pub window: Option<String>,
    /// Record a camera on its own
    #[arg(long, value_name = "DEVICE")]
    pub camera_only: Option<String>,
    /// Publish a camera preview in the private runtime directory
    #[arg(long, requires = "camera_only")]
    pub viewfinder: bool,
    /// Record a microphone on its own, default or a source name
    #[arg(long, value_name = "SOURCE")]
    pub mic_only: Option<String>,
    /// Record sound without a picture. Uses --sound and --mic
    #[arg(long)]
    pub audio_only: bool,
    /// Microphone: default, off or a source name
    #[arg(
        long,
        value_name = "SOURCE",
        env = "SOLAR_MIC",
        hide_env = true,
        default_value = "off"
    )]
    pub mic: String,
    /// Reserve a microphone track. Open the device only on unmute
    #[arg(long, value_name = "SOURCE", conflicts_with = "mic_only")]
    pub mic_standby: Option<String>,
    /// system, off, app:NAME or a source name. Can be given several times
    #[arg(
        long,
        value_name = "SOURCE",
        env = "SOLAR_SOUND",
        hide_env = true,
        value_delimiter = '\n'
    )]
    pub sound: Vec<String>,
    /// Microphone volume, 0 to 2
    #[arg(
        long,
        value_name = "VOLUME",
        env = "SOLAR_MIC_VOLUME",
        hide_env = true,
        default_value = "1"
    )]
    pub mic_volume: String,
    /// Volume of the computer's sound, 0 to 2
    #[arg(
        long,
        value_name = "VOLUME",
        env = "SOLAR_SOUND_VOLUME",
        hide_env = true,
        default_value = "1"
    )]
    pub sound_volume: String,
    /// mix, or separate for the mix and one more track per source
    #[arg(
        long,
        value_name = "NAME",
        env = "SOLAR_TRACKS",
        hide_env = true,
        default_value = "separate"
    )]
    pub tracks: String,
    /// auto, aac or opus
    #[arg(
        long,
        value_name = "NAME",
        env = "SOLAR_AUDIO_CODEC",
        hide_env = true,
        default_value = "auto"
    )]
    pub audio_codec: String,
    /// Camera over the picture, off or a device
    #[arg(long, value_name = "DEVICE")]
    pub camera: Option<String>,
    /// Camera corner: tl, tr, bl or br
    #[arg(
        long,
        value_name = "CORNER",
        env = "SOLAR_CAMERA_POSITION",
        hide_env = true,
        default_value = "br"
    )]
    pub position: String,
    /// Camera width in percent
    #[arg(
        long,
        value_name = "PERCENT",
        env = "SOLAR_CAMERA_SIZE",
        hide_env = true,
        default_value = "24"
    )]
    pub size: String,
    /// Camera place as fractions of the picture, e.g. 0.7,0.7,0.25
    #[arg(
        long,
        value_name = "X,Y,W",
        env = "SOLAR_CAMERA_BOX",
        hide_env = true,
        default_value = ""
    )]
    pub camera_box: String,
    /// rounded or round
    #[arg(
        long,
        value_name = "NAME",
        env = "SOLAR_CAMERA_SHAPE",
        hide_env = true,
        default_value = "rounded"
    )]
    pub camera_shape: String,
    /// Show the camera like a mirror
    #[arg(long)]
    pub mirror: bool,
    /// Frames per second, display, or content to follow what changes
    #[arg(
        long,
        value_name = "FPS",
        env = "SOLAR_FPS",
        hide_env = true,
        default_value = "60"
    )]
    pub fps: String,
    /// auto, h264, hevc or av1
    #[arg(
        long,
        value_name = "NAME",
        env = "SOLAR_CODEC",
        hide_env = true,
        default_value = "auto"
    )]
    pub codec: String,
    /// small, high or best
    #[arg(
        long,
        value_name = "NAME",
        env = "SOLAR_QUALITY",
        hide_env = true,
        default_value = "high"
    )]
    pub quality: String,
    /// 420, or 444 for sharp colored text
    #[arg(
        long,
        value_name = "NAME",
        env = "SOLAR_COLOR",
        hide_env = true,
        default_value = "420"
    )]
    pub color: String,
    /// mp4, mkv, mov or webm. The output file's ending decides when it is left out
    #[arg(
        long,
        value_name = "NAME",
        env = "SOLAR_FORMAT",
        hide_env = true,
        default_value = ""
    )]
    pub format: String,
    /// original, 2160, 1440, 1080 or 720
    #[arg(
        long,
        value_name = "LINES",
        env = "SOLAR_SCALE",
        hide_env = true,
        default_value = "original"
    )]
    pub scale: String,
    /// Stop after this many seconds
    #[arg(
        long,
        value_name = "SECONDS",
        env = "SOLAR_LIMIT_SECONDS",
        hide_env = true,
        default_value = "0"
    )]
    pub limit: String,
    /// Stop before the file gets larger than this
    #[arg(
        long,
        value_name = "MB",
        env = "SOLAR_LIMIT_MB",
        hide_env = true,
        default_value = "0"
    )]
    pub limit_size: String,
    /// New output path
    #[arg(long, value_name = "FILE")]
    pub output: Option<PathBuf>,
    /// Keep this many recent seconds instead of saving continuously
    #[arg(
        long,
        value_name = "SECONDS",
        env = "SOLAR_REPLAY",
        hide_env = true,
        default_value = "0"
    )]
    pub replay: String,
    /// Where the recent seconds are kept: memory or disk
    #[arg(
        long,
        value_name = "PLACE",
        env = "SOLAR_REPLAY_STORAGE",
        hide_env = true,
        default_value = "memory"
    )]
    pub replay_storage: String,
    /// Open everything and wait for the go command
    #[arg(long)]
    pub arm: bool,
    /// Encode on the processor
    #[arg(long)]
    pub software: bool,
    /// Show errors as desktop notifications
    #[arg(long)]
    pub interactive: bool,
    /// Suppress notifications
    #[arg(long)]
    pub no_notify: bool,
    /// Show the mouse pointer
    #[arg(long)]
    pub cursor: bool,
    /// Hide the mouse pointer
    #[arg(long)]
    pub no_cursor: bool,
    /// Show the recording indicator
    #[arg(long)]
    pub indicator: bool,
    /// Hide the recording indicator
    #[arg(long)]
    pub no_indicator: bool,
    /// Let the computer sleep and lock while recording
    #[arg(long)]
    pub no_inhibit: bool,
    /// Use the desktop's screen-sharing portal
    #[arg(long)]
    pub portal: bool,
    /// The program in front, for %app in the file name
    #[arg(long, value_name = "NAME")]
    pub app: Option<String>,
    #[arg(long, hide = true)]
    pub hdr: bool,
    /// Machine-readable output for list
    #[arg(long)]
    pub json: bool,
    /// List devices without running an encoder test
    #[arg(long)]
    pub devices_only: bool,
}

fn on(setting: &str) -> bool {
    env::var(setting).as_deref() != Ok("0")
}

fn shown(yes: bool, no: bool, setting: &str) -> bool {
    yes || (!no && on(setting))
}

impl Args {
    pub fn notifies(&self) -> bool {
        !self.no_notify && on("SOLAR_NOTIFY")
    }
}

#[derive(Clone, Debug, PartialEq)]
pub enum Source {
    Screen(Option<String>),
    Region(Rect),
    Window(String),
    Camera,
    Microphone,
    Audio,
}

impl Source {
    pub fn name(&self) -> &'static str {
        match self {
            Self::Screen(_) => "screen",
            Self::Region(_) => "region",
            Self::Window(_) => "window",
            Self::Camera => "camera",
            Self::Microphone => "mic",
            Self::Audio => "audio",
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Codec {
    H264,
    Hevc,
    Av1,
}

impl Codec {
    pub fn name(self) -> &'static str {
        match self {
            Self::H264 => "h264",
            Self::Hevc => "hevc",
            Self::Av1 => "av1",
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Level {
    Small,
    High,
    Best,
}

/// How the picture is encoded, whatever encoder ends up doing it.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Quality {
    pub codec: Option<Codec>,
    pub level: Level,
    /// Full color resolution, for sharp colored text.
    pub sharp: bool,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Container {
    Mp4,
    Mov,
    Mkv,
    Webm,
    Mka,
    M4a,
}

impl Container {
    pub fn ending(self) -> &'static str {
        match self {
            Self::Mp4 => "mp4",
            Self::Mov => "mov",
            Self::Mkv => "mkv",
            Self::Webm => "webm",
            Self::Mka => "mka",
            Self::M4a => "m4a",
        }
    }

    fn from(name: &str) -> Option<Self> {
        [
            Self::Mp4,
            Self::Mov,
            Self::Mkv,
            Self::Webm,
            Self::Mka,
            Self::M4a,
        ]
        .into_iter()
        .find(|c| c.ending().eq_ignore_ascii_case(name))
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Rate {
    Fixed(u32),
    Display,
    /// Follows what changes on the screen, up to the display's own rate.
    Content,
}

#[derive(Clone, Debug, PartialEq)]
pub enum Listen {
    Device(String),
    /// Every stream of this program, also ones that start later.
    App(String),
}

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Inset {
    Corner {
        right: bool,
        bottom: bool,
        percent: i32,
    },
    /// Left, top and width as fractions of the picture.
    Free(f64, f64, f64),
}

impl Inset {
    /// Where a camera picture of this shape goes. Everything is even, as 4:2:0 video needs.
    pub fn place(&self, (w, h): (i32, i32), (cam_w, cam_h): (i32, i32)) -> Rect {
        let even = |v: i32| v / 2 * 2;
        let wanted = match self {
            Self::Corner { percent, .. } => w * percent / 100,
            Self::Free(_, _, wide) => (f64::from(w) * wide).round() as i32,
        };
        let mut wide = even(wanted.min(w)).max(2);
        let mut high = even((i64::from(wide) * i64::from(cam_h) / i64::from(cam_w)) as i32).max(2);
        if high > h {
            high = even(h).max(2);
            wide = even((i64::from(high) * i64::from(cam_w) / i64::from(cam_h)) as i32).max(2);
        }
        let (x, y) = match self {
            Self::Corner { right, bottom, .. } => {
                let margin = |room: i32| even(24.min(room / 2));
                let (x, y) = (margin(w - wide), margin(h - high));
                (
                    if *right { even(w - wide - x) } else { x },
                    if *bottom { even(h - high - y) } else { y },
                )
            }
            Self::Free(x, y, _) => {
                let at = |v: f64, all: i32, own: i32| {
                    even(((f64::from(all) * v).round() as i32).clamp(0, (all - own).max(0)))
                };
                (at(*x, w, wide), at(*y, h, high))
            }
        };
        Rect {
            x,
            y,
            w: wide,
            h: high,
        }
    }
}

#[derive(Clone, Debug)]
pub struct Lens {
    pub device: String,
    pub inset: Inset,
    pub round: bool,
    pub mirror: bool,
    pub viewfinder: bool,
}

/// Names new files in the user's folder and never picks one that exists.
#[derive(Clone, Debug)]
pub struct Namer {
    explicit: Option<PathBuf>,
    folder: PathBuf,
    pattern: String,
    ending: &'static str,
}

fn dated(pattern: &str, ending: &str) -> Option<String> {
    let pattern = CString::new(pattern).ok()?;
    let mut text = [0u8; 1024];
    let length = unsafe {
        let seconds = libc::time(std::ptr::null_mut());
        let mut calendar = std::mem::zeroed();
        if libc::localtime_r(&seconds, &mut calendar).is_null() {
            return None;
        }
        libc::strftime(
            text.as_mut_ptr().cast(),
            text.len(),
            pattern.as_ptr(),
            &calendar,
        )
    };
    let name = String::from_utf8_lossy(&text[..length]).into_owned();
    if name.is_empty() || name.contains('/') || name == "." || name == ".." {
        return None;
    }
    let stem = name
        .rsplit_once('.')
        .filter(|(_, ext)| Container::from(ext).is_some())
        .map_or(name.as_str(), |(stem, _)| stem);
    Some(format!("{stem}.{ending}"))
}

fn safe_name(name: &str) -> String {
    let clean: String = name
        .chars()
        .map(|c| {
            if c.is_control() || matches!(c, '/' | '\\') {
                '_'
            } else {
                c
            }
        })
        .take(40)
        .collect();
    let clean = clean.trim_matches(|c: char| c == '.' || c.is_whitespace());
    if clean.is_empty() {
        "Solar".into()
    } else {
        clean.to_owned()
    }
}

impl Namer {
    fn numbered(path: &Path) -> PathBuf {
        let ending = path
            .extension()
            .and_then(|e| e.to_str())
            .unwrap_or_default();
        let stem = path
            .file_stem()
            .and_then(|s| s.to_str())
            .unwrap_or_default();
        std::iter::once(path.to_owned())
            .chain((1..).map(|n| path.with_file_name(format!("{stem}-{n}.{ending}"))))
            .find(|p| !exists(p))
            .unwrap()
    }

    pub fn folder(&self) -> &Path {
        self.explicit
            .as_deref()
            .and_then(Path::parent)
            .unwrap_or(&self.folder)
    }

    /// The asked file, or the next free name in the folder.
    pub fn pick(&self) -> Result<PathBuf> {
        if let Some(path) = &self.explicit {
            return Ok(path.clone());
        }
        let Some(name) = dated(&self.pattern, self.ending) else {
            bail!("The recording file name must be a single file name");
        };
        Ok(Self::numbered(&self.folder.join(name)))
    }

    /// Several files can come out of one session. Each gets a name of its own.
    pub fn another(&self) -> Result<PathBuf> {
        Ok(Self::numbered(&self.pick()?))
    }
}

pub fn exists(path: &Path) -> bool {
    path.symlink_metadata().is_ok()
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Voice {
    Auto,
    Aac,
    Opus,
}

#[derive(Clone, Debug)]
pub struct Plan {
    pub source: Source,
    pub region: String,
    pub display: String,
    pub lens: Option<Lens>,
    pub sounds: Vec<Listen>,
    pub mic: Option<Listen>,
    pub mic_standby: bool,
    pub mic_volume: f32,
    pub sound_volume: f32,
    pub separate: bool,
    pub voice: Voice,
    pub rate: Rate,
    pub quality: Quality,
    pub container: Container,
    pub lines: Option<u32>,
    pub limit: Option<u32>,
    pub limit_mb: Option<u32>,
    pub software: bool,
    pub portal: bool,
    pub cursor: bool,
    pub indicator: bool,
    pub awake: bool,
    pub arm: bool,
    pub replay: u32,
    pub replay_on_disk: bool,
    pub names: Namer,
}

fn number(text: &str, from: u32, to: u32) -> Option<u32> {
    text.parse().ok().filter(|n| (from..=to).contains(n))
}

pub fn volume(text: &str) -> Option<f32> {
    text.parse().ok().filter(|v| (0. ..=2.).contains(v))
}

fn region(text: &str) -> Option<Rect> {
    let (at, size) = text.split_once(' ')?;
    let (x, y) = at.split_once(',')?;
    let (w, h) = size.split_once('x')?;
    let rect = Rect {
        x: x.parse().ok()?,
        y: y.parse().ok()?,
        w: w.parse().ok()?,
        h: h.parse().ok()?,
    };
    rect.x.checked_add(rect.w)?;
    rect.y.checked_add(rect.h)?;
    (rect.w > 0 && rect.h > 0).then_some(rect)
}

pub fn camera_box(x: &str, y: &str, w: &str) -> Option<Inset> {
    let part = |t: &str| {
        t.trim()
            .parse()
            .ok()
            .filter(|v: &f64| (0. ..=1.).contains(v))
    };
    Some(Inset::Free(
        part(x)?,
        part(y)?,
        part(w).filter(|w| *w >= 0.02)?,
    ))
}

fn device(name: &str, default: &str, alias: &str) -> Option<Listen> {
    match name {
        "" | "off" => None,
        name if name == alias => Some(Listen::Device(default.into())),
        name => Some(match name.strip_prefix("app:") {
            Some(app) => Listen::App(app.into()),
            None => Listen::Device(name.into()),
        }),
    }
}

fn quality(a: &Args) -> Result<Quality> {
    let mut codec = match a.codec.as_str() {
        "auto" | "" => None,
        "h264" => Some(Codec::H264),
        "hevc" => Some(Codec::Hevc),
        "av1" => Some(Codec::Av1),
        _ => bail!("Use auto, h264, hevc or av1"),
    };
    let mut sharp = match a.color.as_str() {
        "420" | "" => false,
        "444" => true,
        _ => bail!("Use 420 or 444"),
    };
    let level = match a.quality.as_str() {
        "small" => Level::Small,
        "high" | "" => Level::High,
        "best" => Level::Best,
        "h264" => {
            codec = codec.or(Some(Codec::H264));
            Level::High
        }
        "hevc444" => {
            codec = Some(Codec::Hevc);
            sharp = true;
            Level::High
        }
        _ => bail!("Use small, high or best"),
    };
    Ok(Quality {
        codec,
        level,
        sharp,
    })
}

fn container(a: &Args, microphone: bool, ending: Option<&str>) -> Result<Container> {
    let asked = match a.format.as_str() {
        "" => None,
        name => Some(match Container::from(name) {
            Some(Container::Mka | Container::M4a) | None => bail!("Use mp4, mkv, mov or webm"),
            Some(c) => c,
        }),
    };
    let sound_only = |c| match c {
        Container::Mkv | Container::Webm => Container::Mka,
        _ => Container::M4a,
    };
    if let Some(ending) = ending {
        let named = Container::from(ending)
            .filter(|c| microphone || !matches!(c, Container::Mka | Container::M4a));
        let Some(named) = named else {
            bail!("Choose a new file that ends in mp4, mkv, mov or webm");
        };
        return Ok(named);
    }
    let picked = asked.unwrap_or(Container::Mp4);
    Ok(if microphone {
        sound_only(picked)
    } else {
        picked
    })
}

impl Plan {
    pub fn new(a: &Args) -> Result<Self> {
        let rate = match a.fps.as_str() {
            "display" => Some(Rate::Display),
            "content" => Some(Rate::Content),
            text => number(text, 1, 240).map(Rate::Fixed),
        };
        let (Some(rate), Some(replay)) = (rate, number(&a.replay, 0, 1800)) else {
            bail!("Expected 1 to 240 fps and 0 to 1800 replay seconds");
        };
        ensure!(
            !a.hdr,
            "HDR recording is unavailable with these capture sources"
        );
        let mut quality = quality(a)?;
        let chosen = [&a.region, &a.window, &a.camera_only, &a.mic_only];
        let count = chosen.iter().filter(|c| c.is_some()).count() + usize::from(a.audio_only);
        ensure!(
            count < 2 && (count == 0 || a.region.is_some() || a.screen.is_none()),
            "Select one source"
        );
        let source = if let Some(text) = &a.region {
            let Some(rect) = region(text) else {
                bail!("Expected x,y WxH");
            };
            Source::Region(rect)
        } else if let Some(id) = &a.window {
            Source::Window(id.clone())
        } else if a.camera_only.is_some() {
            Source::Camera
        } else if a.mic_only.is_some() {
            Source::Microphone
        } else if a.audio_only {
            Source::Audio
        } else {
            Source::Screen(a.screen.clone().filter(|name| !name.is_empty()))
        };
        let microphone = source == Source::Microphone;
        let audio = microphone || source == Source::Audio;
        let camera = match (&a.camera_only, &a.camera) {
            (Some(device), _) | (None, Some(device)) => device.clone(),
            _ if audio => String::new(),
            _ => env::var("SOLAR_CAMERA").unwrap_or_default(),
        };
        let camera = Some(camera).filter(|c| !c.is_empty() && c != "off");
        let mic_name = a
            .mic_only
            .as_ref()
            .or(a.mic_standby.as_ref())
            .unwrap_or(&a.mic);
        let mic = device(mic_name, "@DEFAULT_SOURCE@", "default");
        let mic_standby = a.mic_standby.is_some();
        ensure!(
            !mic_standby || matches!(mic, Some(Listen::Device(_))),
            "Choose a standby microphone"
        );
        let mut sounds: Vec<_> = if microphone {
            vec![]
        } else if a.sound.is_empty() && source != Source::Camera {
            vec![Listen::Device("@DEFAULT_MONITOR@".into())]
        } else {
            a.sound
                .iter()
                .filter_map(|s| device(s, "@DEFAULT_MONITOR@", "system"))
                .collect()
        };
        let mut i = 0;
        while i < sounds.len() {
            if sounds[..i].contains(&sounds[i]) {
                drop(sounds.remove(i))
            } else {
                i += 1
            }
        }
        ensure!(sounds.len() <= 16, "Choose up to 16 sound sources");
        ensure!(
            !microphone || matches!(mic, Some(Listen::Device(_))),
            "Choose a microphone"
        );
        ensure!(
            !audio || camera.is_none(),
            "Choose either audio or camera recording"
        );
        ensure!(
            !audio || mic.is_some() || !sounds.is_empty(),
            "Choose a sound source"
        );
        if let Some(path) = &camera {
            let number = path.strip_prefix("/dev/video").unwrap_or_default();
            ensure!(
                (!number.is_empty() && number.bytes().all(|b| b.is_ascii_digit()))
                    || (cfg!(feature = "fault-injection") && path.starts_with("lavfi:")),
                "Use a V4L2 camera path"
            );
        }
        ensure!(
            source != Source::Camera || camera.is_some(),
            "Use a V4L2 camera path"
        );
        let percent = number(&a.size, 10, 50);
        let (Some(percent), "tl" | "tr" | "bl" | "br") = (percent, a.position.as_str()) else {
            bail!("Choose tl, tr, bl or br and size 10 to 50 percent");
        };
        let inset = if a.camera_box.is_empty() {
            Inset::Corner {
                right: a.position.ends_with('r'),
                bottom: a.position.starts_with('b'),
                percent: percent as i32,
            }
        } else {
            let mut parts = a.camera_box.split(',');
            let mut next = || parts.next().unwrap_or_default();
            let Some(inset) = camera_box(next(), next(), next()).filter(|_| parts.next().is_none())
            else {
                bail!("Expected the camera box as X,Y,W between 0 and 1");
            };
            inset
        };
        ensure!(
            matches!(a.camera_shape.as_str(), "rounded" | "round"),
            "Use rounded or round"
        );
        let explicit = a.output.as_ref().map(std::path::absolute).transpose()?;
        let ending = explicit
            .as_ref()
            .map(|p| p.extension().and_then(|e| e.to_str()).unwrap_or_default());
        let container = container(a, audio, ending)?;
        if let Some(path) = &explicit {
            ensure!(
                !exists(path),
                "Choose a new output path. This file exists already"
            );
        }
        if container == Container::Webm {
            ensure!(
                quality.codec.is_none_or(|c| c == Codec::Av1),
                "WebM needs AV1. Choose MP4, MKV or MOV"
            );
            quality.codec = Some(Codec::Av1);
        }
        let voice = match a.audio_codec.as_str() {
            "auto" | "" => Voice::Auto,
            "aac" => Voice::Aac,
            "opus" => Voice::Opus,
            _ => bail!("Use auto, aac or opus"),
        };
        ensure!(
            voice != Voice::Aac || container != Container::Webm,
            "WebM needs Opus sound"
        );
        ensure!(
            voice != Voice::Opus || container != Container::Mov,
            "MOV needs AAC sound"
        );
        let lines = match a.scale.as_str() {
            "original" | "" => None,
            "2160" | "1440" | "1080" | "720" => a.scale.parse().ok(),
            _ => bail!("Use original, 2160, 1440, 1080 or 720"),
        };
        let (Some(limit), Some(limit_mb)) = (
            number(&a.limit, 0, 604_800),
            number(&a.limit_size, 0, 16_000_000),
        ) else {
            bail!("Expected a limit in whole seconds and megabytes");
        };
        let (Some(mic_volume), Some(sound_volume)) =
            (volume(&a.mic_volume), volume(&a.sound_volume))
        else {
            bail!("Expected a volume from 0 to 2");
        };
        ensure!(
            matches!(a.tracks.as_str(), "mix" | "separate"),
            "Use mix or separate"
        );
        ensure!(
            matches!(a.replay_storage.as_str(), "memory" | "disk"),
            "Use memory or disk"
        );
        let mut folder = env::var_os("SOLAR_DIR").map_or_else(
            || PathBuf::from(env::var_os("HOME").unwrap_or_default()).join("Videos/Solar"),
            PathBuf::from,
        );
        let mut pattern = env::var("SOLAR_FILENAME").unwrap_or("%Y-%m-%d_%H-%M-%S".into());
        let folders = env::var("SOLAR_APP_FOLDERS").as_deref() == Ok("1");
        if explicit.is_none() && (folders || pattern.contains("%app")) {
            let active = || crate::inventory::app(&source);
            let name = a.app.clone().filter(|s| !s.is_empty()).or_else(active);
            let safe = safe_name(name.as_deref().unwrap_or(source.name()));
            if folders {
                folder.push(&safe);
            }
            pattern = pattern.replace("%app", &safe.replace('%', "%%"));
        }
        Ok(Self {
            region: a.region.clone().unwrap_or_default(),
            display: a.screen.clone().unwrap_or_default(),
            lens: camera.map(|device| Lens {
                device,
                viewfinder: a.viewfinder,
                inset,
                round: a.camera_shape == "round",
                mirror: a.mirror || env::var("SOLAR_CAMERA_MIRROR").as_deref() == Ok("1"),
            }),
            sounds,
            mic,
            mic_standby,
            mic_volume,
            sound_volume,
            separate: a.tracks == "separate",
            voice,
            rate,
            quality,
            container,
            lines,
            limit: Some(limit).filter(|n| *n > 0),
            limit_mb: Some(limit_mb).filter(|n| *n > 0),
            software: a.software || env::var("SOLAR_ENCODER").as_deref() == Ok("software"),
            portal: a.portal,
            cursor: shown(a.cursor, a.no_cursor, "SOLAR_CURSOR"),
            indicator: shown(a.indicator, a.no_indicator, "SOLAR_INDICATOR"),
            awake: shown(false, a.no_inhibit, "SOLAR_KEEP_AWAKE"),
            arm: a.arm,
            replay,
            replay_on_disk: a.replay_storage == "disk",
            names: Namer {
                explicit,
                folder,
                pattern,
                ending: container.ending(),
            },
            source,
        })
    }
}

#[cfg(test)]
mod test {
    use super::*;

    fn plan(args: &[&str]) -> Result<Plan> {
        Plan::new(&Args::try_parse_from([&["record"], args].concat())?)
    }

    #[test]
    fn choices_are_checked() {
        assert!(plan(&["--audio-only", "--sound", "off"]).is_err());
        let sound = plan(&["--audio-only", "--sound", "system", "--mic", "default"]).unwrap();
        assert!(sound.source == Source::Audio && sound.mic.is_some() && sound.sounds.len() == 1);
        assert_eq!(sound.container, Container::M4a);
        assert_eq!(safe_name("../foo"), "_foo");
        assert_eq!(safe_name(".."), "Solar");
        let plain = plan(&[]).unwrap();
        assert_eq!(plain.source, Source::Screen(None));
        assert_eq!(plain.sounds, [Listen::Device("@DEFAULT_MONITOR@".into())]);
        assert!(plain.mic.is_none() && plain.lens.is_none() && plain.cursor);
        assert_eq!(
            (plain.container, plain.names.ending),
            (Container::Mp4, "mp4")
        );
        let region = plan(&[
            "--region",
            "-20,10 800x600",
            "--sound",
            "app:7",
            "--sound",
            "app:Firefox",
        ])
        .unwrap();
        assert_eq!(
            region.source,
            Source::Region(Rect {
                x: -20,
                y: 10,
                w: 800,
                h: 600
            })
        );
        assert_eq!(
            region.sounds,
            [Listen::App("7".into()), Listen::App("Firefox".into())]
        );
        let voice = plan(&["--mic-only", "default", "--format", "mkv"]).unwrap();
        assert!(voice.sounds.is_empty() && voice.names.ending == "mka");
        assert_eq!(
            plan(&["--output", "/nowhere/a.mkv"]).unwrap().container,
            Container::Mkv
        );
        for wrong in [
            &["--fps", "0"][..],
            &["--fps", "241"],
            &["--replay", "9999"],
            &["--region", "bad"],
            &["--region", "0,0 0x10"],
            &["--region", "0,0 9x9", "--window", "pick"],
            &["--quality", "good"],
            &["--color", "422"],
            &["--mic-only", "off"],
            &["--mic-only", "default", "--camera", "/dev/video0"],
            &["--camera", "/etc/passwd"],
            &["--camera-only", "off"],
            &["--camera-box", "0.5,0.5"],
            &["--camera-box", "0.5,0.5,1.5"],
            &["--position", "middle"],
            &["--size", "51"],
            &["--output", "clip.avi"],
            &["--output", "clip.mka"],
            &["--format", "webm", "--codec", "h264"],
            &["--mic-volume", "2.1"],
            &["--scale", "999"],
            &["--tracks", "all"],
        ] {
            assert!(plan(wrong).is_err(), "{wrong:?}");
        }
    }

    #[test]
    fn camera_and_voice_are_independent_of_desktop_sources() {
        let camera = plan(&["--camera-only", "/dev/video2", "--viewfinder"]).unwrap();
        assert!(camera.sounds.is_empty() && camera.lens.unwrap().viewfinder);
        let mic = plan(&["--mic-only", "default", "--sound", "system"]).unwrap();
        assert!(mic.sounds.is_empty() && mic.lens.is_none());
        let screen = plan(&["--mic-standby", "default"]).unwrap();
        assert!(screen.mic_standby && screen.mic.is_some());
        assert!(plan(&["--viewfinder"]).is_err());
        assert!(plan(&["--mic-only", "app:player"]).is_err());
        assert!(plan(&["--mic-standby", "off"]).is_err());
        assert!(plan(&["--region", "2147483647,0 20x10"]).is_err());
        assert!(plan(&["--camera-box", "0.4,0.4,0.2,0.1"]).is_err());
    }

    #[test]
    fn earlier_quality_names_still_load() {
        let q = |args: &[&str]| plan(args).unwrap().quality;
        let high = |codec, sharp| Quality {
            codec,
            level: Level::High,
            sharp,
        };
        assert_eq!(q(&["--quality", "h264"]), high(Some(Codec::H264), false));
        assert_eq!(q(&["--quality", "hevc444"]), high(Some(Codec::Hevc), true));
        assert_eq!(
            q(&["--quality", "h264", "--codec", "av1"]),
            high(Some(Codec::Av1), false)
        );
        assert_eq!(q(&[]), high(None, false));
    }

    #[test]
    fn names_follow_the_format() {
        assert_eq!(dated("take", "mp4").unwrap(), "take.mp4");
        assert_eq!(dated("take.mkv", "mp4").unwrap(), "take.mp4");
        assert_eq!(dated("İ.MOV", "mp4").unwrap(), "İ.mp4");
        assert!(dated("a/b", "mp4").is_none());
    }

    #[test]
    fn the_camera_stays_inside() {
        let corner = |side, percent| Inset::Corner {
            right: side,
            bottom: side,
            percent,
        };
        for inset in [
            corner(false, 24),
            corner(true, 50),
            Inset::Free(0.95, 0.99, 0.3),
            Inset::Free(0., 0.4, 1.),
        ] {
            for frame in [(1920, 1080), (300, 40), (64, 900)] {
                for shape in [(1280, 720), (640, 480), (480, 640), (1, 1)] {
                    let r = inset.place(frame, shape);
                    assert!(r.x >= 0 && r.y >= 0, "{r:?}");
                    assert!(
                        r.x + r.w <= frame.0 && r.y + r.h <= frame.1,
                        "{r:?} in {frame:?}"
                    );
                    assert_eq!((r.x | r.y | r.w | r.h) & 1, 0, "{r:?}");
                }
            }
        }
    }
}
