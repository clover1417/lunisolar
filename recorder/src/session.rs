use std::{
    ffi::CString,
    fs,
    os::{
        fd::{AsRawFd, FromRawFd, OwnedFd},
        unix::ffi::OsStrExt,
    },
    path::{Path, PathBuf},
    process::ExitCode,
    sync::{
        Arc, Mutex,
        atomic::{AtomicBool, AtomicU64, Ordering},
        mpsc::{Receiver, SyncSender, TryRecvError, channel, sync_channel},
    },
    thread::{self, JoinHandle},
    time::{Duration, Instant},
};

use anyhow::{Result, anyhow, bail};
use log::{info, warn};
use serde_json::{Map, Value, json};

use crate::{
    camera,
    clock::{self, Timeline},
    control::{self, Control},
    desktop,
    options::{Args, Level, Plan, Source, camera_box, volume},
    sound::{self, Sound},
    studio::Studio,
    wayland::{End, Wayland},
    writer::{self, Keep, Write},
    x11::X11,
};

#[derive(Clone, Copy, Debug, PartialEq)]
enum Phase {
    Preparing,
    Ready,
    Recording,
    Paused,
    Saving,
}

impl Phase {
    fn name(self) -> &'static str {
        match self {
            Self::Preparing => "preparing",
            Self::Ready => "ready",
            Self::Recording => "recording",
            Self::Paused => "paused",
            Self::Saving => "saving",
        }
    }
}

enum Outcome {
    Saved,
    Discarded,
    Failed,
}

#[derive(Default)]
struct Shared {
    stop: AtomicBool,
    missing: AtomicBool,
    camera_missing: AtomicBool,
    display: Mutex<String>,
}

#[derive(Default)]
struct Threads {
    capture: Option<JoinHandle<Result<End>>>,
    camera: Option<JoinHandle<Result<()>>>,
    encoder: Option<JoinHandle<Result<()>>>,
    mixer: Option<JoinHandle<Result<()>>>,
    writer: Option<JoinHandle<Result<()>>>,
}

fn joined<T>(thread: &mut Option<JoinHandle<Result<T>>>) -> Option<Result<T>> {
    let result = thread.take()?.join();
    Some(result.unwrap_or_else(|_| Err(anyhow!("Solar's recorder failed"))))
}

fn ended<T>(thread: &mut Option<JoinHandle<Result<T>>>) -> Option<Result<T>> {
    thread
        .as_ref()
        .is_some_and(JoinHandle::is_finished)
        .then(|| joined(thread))
        .flatten()
}

fn joined_soon<T>(thread: &mut Option<JoinHandle<Result<T>>>) -> Option<Result<T>> {
    for _ in 0..20 {
        if thread.as_ref().is_none_or(JoinHandle::is_finished) {
            break;
        }
        thread::sleep(Duration::from_millis(5));
    }
    ended(thread)
}

fn capture(plan: &Plan, studio: &Studio, shared: &Shared) -> Result<End> {
    let screen = Some(plan.display.as_str()).filter(|d| !d.is_empty());
    let set = |name: &str| std::env::var_os(name).is_some_and(|v| !v.is_empty());
    let name = |found: &str| *shared.display.lock().unwrap() = found.to_owned();
    if set("WAYLAND_DISPLAY") || set("WAYLAND_SOCKET") {
        let way = Wayland::connect().map_err(|e| {
            info!("{e:#}");
            anyhow!("No display available")
        })?;
        let direct = match &plan.source {
            Source::Window(id) => id != "pick" && way.captures_windows(),
            _ => way.captures(),
        };
        if direct && !plan.portal {
            let aim = way.aim(&plan.source, screen)?;
            if let crate::wayland::Aim::Output(output, _) = &aim {
                name(output);
            }
            studio.refresh(way.refresh(&aim));
            return way.run(&aim, plan.cursor, studio, &shared.stop, &shared.missing);
        }
        return crate::portal::capture(plan, studio, &shared.stop);
    }
    if !set("DISPLAY") {
        bail!("No display available");
    }
    let x11 = X11::connect().map_err(|e| {
        info!("{e:#}");
        anyhow!("No display available")
    })?;
    let aim = x11.aim(&plan.source, screen)?;
    name(&plan.display);
    studio.refresh(x11.refresh());
    x11.run(&aim, plan.cursor, studio, &shared.stop, &shared.missing)
}

fn free(folder: &Path) -> Option<u64> {
    let mut at = folder;
    while !at.exists() {
        at = at.parent()?;
    }
    let path = CString::new(at.as_os_str().as_bytes()).ok()?;
    unsafe {
        let mut s: libc::statvfs = std::mem::zeroed();
        (libc::statvfs(path.as_ptr(), &mut s) == 0).then(|| s.f_bavail * s.f_frsize)
    }
}

struct Signals(OwnedFd);

impl Signals {
    fn new() -> Result<Self> {
        unsafe {
            let mut set = std::mem::zeroed();
            libc::sigemptyset(&mut set);
            for signal in [libc::SIGINT, libc::SIGTERM, libc::SIGHUP] {
                libc::sigaddset(&mut set, signal);
            }
            libc::pthread_sigmask(libc::SIG_BLOCK, &set, std::ptr::null_mut());
            let fd = libc::signalfd(-1, &set, libc::SFD_CLOEXEC | libc::SFD_NONBLOCK);
            anyhow::ensure!(fd >= 0, "no signals");
            Ok(Self(OwnedFd::from_raw_fd(fd)))
        }
    }

    fn arrived(&self) -> bool {
        let mut info = [0u8; 128];
        unsafe { libc::read(self.0.as_raw_fd(), info.as_mut_ptr().cast(), info.len()) == 128 }
    }
}

struct Notice {
    code: &'static str,
    text: String,
}

struct Saving {
    client: Option<u64>,
    path: PathBuf,
    replay: bool,
    done: Receiver<Result<()>>,
}

struct Session {
    plan: Plan,
    args_notify: bool,
    timeline: Arc<Timeline>,
    shared: Arc<Shared>,
    studio: Option<Arc<Studio>>,
    sound: Option<Sound>,
    threads: Threads,
    out: Option<SyncSender<Write>>,
    size: Arc<AtomicU64>,
    phase: Phase,
    go: bool,
    closing: Vec<Receiver<()>>,
    settling: bool,
    resume: bool,
    stopping: bool,
    cut: Option<i64>,
    discard: bool,
    file: Option<PathBuf>,
    notice: Option<Notice>,
    warnings: Vec<String>,
    final_counts: Option<(u32, i64, u32)>,
    indicator: Option<desktop::Indicator>,
    began: Option<i64>,
    told: Vec<&'static str>,
    last_notice: Option<Instant>,
    saves: Vec<Saving>,
    aside: Option<(PathBuf, i64)>,
    free: Option<u64>,
    checked: Instant,
    finished: Option<JoinHandle<Result<()>>>,
}

pub fn record(args: &Args) -> ExitCode {
    let refuse = |reason: &str| {
        eprintln!("{reason}");
        if args.interactive && !args.arm && args.notifies() {
            desktop::notify("Could not start recording", reason);
        }
        ExitCode::FAILURE
    };
    let plan = match Plan::new(args) {
        Ok(plan) => plan,
        Err(e) => return refuse(&format!("{e:#}")),
    };
    let Ok(signals) = Signals::new() else {
        return refuse("Solar cannot start here");
    };
    let mut control = match Control::open() {
        Ok(Some(control)) => control,
        Ok(None) => return refuse("A recording is already running"),
        Err(e) => return refuse(&format!("{e:#}")),
    };
    let mut session = match Session::new(plan, args) {
        Ok(session) => session,
        Err(e) => return refuse(&format!("{e:#}")),
    };
    let _inhibitor = session.plan.awake.then(|| thread::spawn(desktop::inhibit));
    let outcome = session.run(&mut control, &signals);
    let last = session.farewell(&outcome);
    control.tell(&last);
    match outcome {
        Outcome::Saved => {
            if let Some(path) = session.file.clone() {
                session.deliver(&path, false);
            }
            ExitCode::SUCCESS
        }
        Outcome::Discarded => ExitCode::SUCCESS,
        Outcome::Failed => {
            let reason = session
                .notice
                .as_ref()
                .map_or("The recording failed", |n| &n.text)
                .to_owned();
            if session.begun() {
                eprintln!("{reason}");
                if session.args_notify {
                    desktop::notify("Recording interrupted", &reason);
                }
                return ExitCode::FAILURE;
            }
            refuse(&reason)
        }
    }
}

impl Session {
    fn new(plan: Plan, args: &Args) -> Result<Self> {
        let timeline = Arc::new(Timeline::default());
        let shared = Arc::new(Shared::default());
        let size = Arc::new(AtomicU64::new(0));
        let (out, inbox) = sync_channel(512);
        let picture = !matches!(plan.source, Source::Microphone | Source::Audio);
        let expected = usize::from(picture) + sound::tracks(&plan);
        let mut file = None;
        let keep = if plan.replay > 0 {
            let folder = plan.names.pick()?;
            fs::create_dir_all(folder.parent().unwrap_or(Path::new("/")))
                .map_err(|e| anyhow!("Cannot create {}: {e}", plan.names.folder().display()))?;
            Keep::Recent(
                plan.replay,
                plan.replay_on_disk.then(|| plan.names.folder().to_owned()),
            )
        } else {
            let path = plan.names.pick()?;
            let made = writer::create(&path)?;
            file = Some(path.clone());
            Keep::File(path, made)
        };
        let mut session = Self {
            args_notify: args.notifies(),
            timeline: timeline.clone(),
            shared: shared.clone(),
            studio: None,
            sound: None,
            threads: Threads::default(),
            out: Some(out.clone()),
            size: size.clone(),
            phase: Phase::Preparing,
            go: !plan.arm,
            closing: Vec::new(),
            settling: false,
            resume: false,
            stopping: false,
            cut: None,
            discard: false,
            file,
            notice: None,
            warnings: Vec::new(),
            final_counts: None,
            indicator: None,
            began: None,
            told: Vec::new(),
            last_notice: None,
            saves: Vec::new(),
            aside: None,
            free: None,
            checked: Instant::now(),
            finished: None,
            plan,
        };
        session.free = free(session.folder());
        let container = session.plan.container;
        session.threads.writer = Some(
            thread::Builder::new()
                .name("write".into())
                .spawn(move || writer::run(&inbox, expected, keep, container, size))?,
        );
        if sound::tracks(&session.plan) > 0 {
            let (sound, mixer) = Sound::open(
                &session.plan,
                usize::from(picture),
                timeline.clone(),
                out.clone(),
            )?;
            session.sound = Some(sound);
            session.threads.mixer = Some(mixer);
        }
        if picture {
            let (studio, encoder) = Studio::new(&session.plan, timeline, out)?;
            session.threads.encoder = Some(encoder);
            let alone = session.plan.source == Source::Camera;
            if let Some(lens) = session.plan.lens.clone() {
                let (studio, shared) = (studio.clone(), shared.clone());
                let run = move || {
                    camera::run(&lens, !alone, &studio, &shared.stop, &shared.camera_missing)
                };
                session.threads.camera =
                    Some(thread::Builder::new().name("camera".into()).spawn(run)?);
            }
            if !alone {
                let (studio, plan) = (studio.clone(), session.plan.clone());
                let run = move || capture(&plan, &studio, &shared);
                session.threads.capture =
                    Some(thread::Builder::new().name("capture".into()).spawn(run)?);
            }
            session.studio = Some(studio);
        }
        Ok(session)
    }

    fn folder(&self) -> &Path {
        self.file
            .as_deref()
            .and_then(Path::parent)
            .unwrap_or_else(|| self.plan.names.folder())
    }

    fn begun(&self) -> bool {
        self.timeline.length() > 0
    }

    fn run(&mut self, control: &mut Control, signals: &Signals) -> Outcome {
        let mut told = Instant::now();
        let mut shown = self.phase;
        loop {
            let hurry = self.settling || matches!(self.phase, Phase::Preparing | Phase::Saving);
            let wait = if hurry { 10 } else { 100 };
            let mut polls: Vec<libc::pollfd> = std::iter::once(signals.0.as_raw_fd())
                .chain(control.handles())
                .map(|fd| libc::pollfd {
                    fd,
                    events: libc::POLLIN,
                    revents: 0,
                })
                .collect();
            let left = Duration::from_millis(100)
                .saturating_sub(told.elapsed())
                .as_millis() as i32
                + 1;
            let wait = if control.watched() {
                wait.min(left)
            } else {
                wait
            };
            unsafe { libc::poll(polls.as_mut_ptr(), polls.len() as libc::nfds_t, wait) };
            if signals.arrived() {
                self.stop(None);
            }
            for (client, line) in control.take() {
                self.obey(control, client, &line);
            }
            self.collect_saves(control);
            if let Some(outcome) = self.tick() {
                return outcome;
            }
            if control.watched()
                && (shown != self.phase || told.elapsed() >= Duration::from_millis(100))
            {
                told = Instant::now();
                shown = self.phase;
                control.tell(&self.status(self.phase.name()));
            }
        }
    }

    fn obey(&mut self, control: &mut Control, client: u64, line: &str) {
        let words: Vec<&str> = line.split_whitespace().collect();
        if words == ["watch"] {
            control.watch(client);
            return control.answer(client, &self.status(self.phase.name()));
        }
        let answer = match self.act(&words, client) {
            Ok(Some(text)) => text,
            Ok(None) => return,
            Err(e) => {
                info!("{line}: {e:#}");
                "error".into()
            }
        };
        if control.watches(client) && answer != "error" {
            return control.answer(client, &self.status(self.phase.name()));
        }
        control.answer(client, &answer);
    }

    fn act(&mut self, words: &[&str], client: u64) -> Result<Option<String>> {
        let active = matches!(self.phase, Phase::Recording | Phase::Paused);
        let mic = |s: &Self| s.sound.as_ref().and_then(|s| s.mic.clone());
        let muted = |s: &Self| mic(s).is_some_and(|m| m.muted.load(Ordering::Acquire));
        match words {
            ["status"] => {}
            ["stop"] => {
                self.stop(None);
                return Ok(Some("stopping".into()));
            }
            ["stop", "at", ms] => {
                let at: i64 = ms.parse()?;
                self.stop(Some(at.max(1_000)));
                return Ok(Some("stopping".into()));
            }
            ["discard"] => {
                self.discard = true;
                self.stop(None);
                return Ok(Some("discarding".into()));
            }
            ["controls"] => {
                desktop::launch("solar-capture", &["--indicator", "--controls"]);
            }
            _ if self.phase == Phase::Saving => bail!("the recording is over"),
            ["go"] => {
                anyhow::ensure!(self.phase == Phase::Ready, "not ready yet");
                self.begin();
            }
            ["pause"] if active => self.pause(),
            ["resume"] if active => self.go_on(),
            ["toggle-pause"] if active => {
                if self.phase == Phase::Paused {
                    self.go_on()
                } else {
                    self.pause()
                }
            }
            ["mute" | "unmute"] => self.mute(true, words[0] == "mute")?,
            ["toggle-mute"] => self.mute(true, !muted(self))?,
            ["mute" | "unmute", "sound"] => self.mute(false, words[0] == "mute")?,
            ["volume", which @ ("mic" | "sound"), value] => {
                let value = volume(value).ok_or_else(|| anyhow!("a volume goes from 0 to 2"))?;
                let sound = self.sound.as_ref().ok_or_else(|| anyhow!("no sound"))?;
                let meter = if *which == "mic" {
                    &sound.mic
                } else {
                    &sound.sound
                };
                meter
                    .as_ref()
                    .ok_or_else(|| anyhow!("no such sound"))?
                    .set_volume(value);
            }
            ["camera", on @ ("on" | "off")] => self.lens()?.turn_camera(*on == "on"),
            ["camera", "move", x, y, w] => {
                let inset = camera_box(x, y, w)
                    .ok_or_else(|| anyhow!("a camera box needs three fractions"))?;
                self.lens()?.move_camera(inset);
            }
            ["save", rest @ ..] if active && self.plan.replay > 0 => {
                let seconds = match rest {
                    [] => None,
                    [seconds] => Some(seconds.parse()?),
                    _ => bail!("save takes one number"),
                };
                let path = self.plan.names.another()?;
                let (reply, done) = channel();
                self.send(Write::Save(path.clone(), seconds, reply))?;
                self.saves.push(Saving {
                    client: Some(client),
                    path,
                    replay: true,
                    done,
                });
                return Ok(None);
            }
            ["record", "start"] if self.phase == Phase::Recording && self.plan.replay > 0 => {
                anyhow::ensure!(
                    self.aside.is_none() && self.saves.iter().all(|save| save.replay),
                    "already recording"
                );
                let path = self.plan.names.another()?;
                let file = writer::create(&path)?;
                self.send(Write::Start(path.clone(), file))?;
                if let Some(studio) = &self.studio {
                    studio.whole_picture();
                }
                self.aside = Some((path, self.timeline.length()));
                self.announce_start();
            }
            ["record", "stop"] => {
                anyhow::ensure!(self.aside.is_some(), "not recording");
                self.end_aside(Some(client))?;
                return Ok(None);
            }
            _ => bail!("unknown or not possible now"),
        }
        Ok(Some(self.status(self.phase.name())))
    }

    fn lens(&self) -> Result<&Studio> {
        anyhow::ensure!(
            self.plan.lens.is_some() && self.plan.source != Source::Camera,
            "no camera in a corner"
        );
        self.studio.as_deref().ok_or_else(|| anyhow!("no picture"))
    }

    fn send(&self, message: Write) -> Result<()> {
        let out = self
            .out
            .as_ref()
            .ok_or_else(|| anyhow!("the recording is over"))?;
        out.send(message)
            .map_err(|_| anyhow!("the file writer stopped"))
    }

    fn mute(&self, mic: bool, on: bool) -> Result<()> {
        let sound = self.sound.as_ref().ok_or_else(|| anyhow!("no sound"))?;
        anyhow::ensure!(
            if mic { &sound.mic } else { &sound.sound }.is_some(),
            "no such sound"
        );
        sound.mute(mic, on);
        Ok(())
    }

    fn end_aside(&mut self, client: Option<u64>) -> Result<()> {
        let Some((path, _)) = self.aside.take() else {
            return Ok(());
        };
        let (reply, done) = channel();
        self.send(Write::Stop(self.timeline.length(), reply))?;
        self.saves.push(Saving {
            client,
            path,
            replay: false,
            done,
        });
        Ok(())
    }

    fn begin(&mut self) {
        let first = self.began.is_none();
        let now = clock::now();
        self.began.get_or_insert(now);
        self.timeline.begin(now);
        if let Some(studio) = &self.studio {
            studio.begin();
        }
        if let Some(sound) = &self.sound {
            sound.begin();
        }
        self.phase = Phase::Recording;
        if first {
            self.announce_start();
        }
    }

    fn announce_start(&self) {
        if !self.args_notify {
            return;
        }
        if self.plan.replay > 0 && self.aside.is_none() {
            desktop::launch("solar-capture", &["--recording-started", "--replay"]);
        } else {
            desktop::launch("solar-capture", &["--recording-started"]);
        }
    }

    fn end_stretch(&mut self, at: i64) {
        self.timeline.end(at);
        self.closing.extend(self.studio.as_ref().map(|s| s.end(at)));
        self.closing.extend(self.sound.as_ref().map(|s| s.end(at)));
        self.settling = true;
    }

    fn pause(&mut self) {
        self.resume = false;
        if self.phase == Phase::Recording {
            self.phase = Phase::Paused;
            if !self.settling {
                self.end_stretch(clock::now());
            }
        }
    }

    fn go_on(&mut self) {
        if self.phase != Phase::Paused {
            return;
        }
        if self.settling {
            self.resume = true;
        } else {
            self.begin();
        }
    }

    fn stop(&mut self, at: Option<i64>) {
        if self.phase == Phase::Saving {
            return;
        }
        if !self.begun() {
            self.discard = true;
        }
        let length = self.timeline.length() / 1000;
        self.cut = at.filter(|at| *at < length - 50 && self.plan.replay == 0);
        if self.phase == Phase::Recording && !self.settling {
            self.end_stretch(clock::now());
        }
        self.phase = Phase::Saving;
        self.stopping = true;
    }

    fn interrupted(&mut self, code: &'static str, text: String) {
        warn!("{text}");
        if self.begun() {
            self.warnings.push(text.clone());
        }
        self.notice = Some(Notice { code, text });
        self.stop(None);
    }

    fn tick(&mut self) -> Option<Outcome> {
        if self.saves.is_empty() && self.finished.as_ref().is_some_and(JoinHandle::is_finished) {
            let result = joined(&mut self.finished)?;
            return Some(self.conclude(result));
        }
        if self.finished.is_some() {
            return None;
        }
        if self.settling {
            self.closing
                .retain(|done| matches!(done.try_recv(), Err(TryRecvError::Empty)));
            if self.closing.is_empty() {
                self.timeline.close();
                self.settling = false;
                if std::mem::take(&mut self.resume) && self.phase == Phase::Paused {
                    self.begin();
                }
            }
        }
        if self.stopping && !self.settling {
            self.finish();
            return None;
        }
        self.look_after_threads();
        if self.phase == Phase::Preparing {
            self.prepare();
        }
        if self.checked.elapsed() >= Duration::from_secs(1) {
            self.checked = Instant::now();
            self.free = free(self.folder());
        }
        if self.phase == Phase::Recording || self.phase == Phase::Paused {
            if let Some(indicator) = &mut self.indicator {
                indicator.poll();
            } else if !self.plan.arm && self.plan.indicator {
                self.indicator = Some(desktop::Indicator::start());
            }
            self.check_inputs();
        }
        self.keep_limits();
        None
    }

    fn prepare(&mut self) {
        let heard = match self.sound.as_mut().map(Sound::opened) {
            Some(Err(e)) => return self.interrupted("sound", format!("{e:#}")),
            Some(Ok(heard)) => heard,
            None => true,
        };
        if heard && self.studio.as_ref().is_none_or(|s| s.has_picture()) {
            self.phase = Phase::Ready;
            if self.go {
                self.begin();
            }
        }
    }

    fn look_after_threads(&mut self) {
        if self.stopping {
            return;
        }
        if let Some(result) = ended(&mut self.threads.writer) {
            let why = result
                .err()
                .map_or("The recording could not be written".into(), |e| {
                    format!("{e:#}")
                });
            return self.interrupted("write", why);
        }
        let encoder = ended(&mut self.threads.encoder).or_else(|| ended(&mut self.threads.mixer));
        if let Some(result) = encoder {
            // The encoders stop when the file cannot be written. Then its reason is the one to tell
            let written = joined_soon(&mut self.threads.writer).and_then(Result::err);
            let why = written
                .or(result.err())
                .map_or("The encoder stopped".into(), |e| format!("{e:#}"));
            return self.interrupted("encoder", why);
        }
        if let Some(result) = ended(&mut self.threads.capture) {
            match result {
                Ok(End::WindowClosed) => {
                    self.interrupted("window-closed", "The recorded window was closed".into())
                }
                Ok(End::Asked) => {}
                Err(e) => self.interrupted("capture", format!("{e:#}")),
            }
            return;
        }
        if let Some(Err(e)) = ended(&mut self.threads.camera)
            && self.plan.source == Source::Camera
        {
            self.interrupted("camera", format!("{e:#}"));
        }
    }

    fn check_inputs(&mut self) {
        if self.phase != Phase::Recording || self.stopping {
            return;
        }
        if self.free.is_some_and(|n| n < 16 * 1024 * 1024)
            && (self.plan.replay == 0 || self.aside.is_some() || self.plan.replay_on_disk)
        {
            return self.interrupted(
                "disk",
                "The disk is nearly full. Solar stopped to save the recording.".into(),
            );
        }
        let mut messages = Vec::new();
        let elapsed = self.timeline.length();
        let bytes = self.size.load(Ordering::Acquire);
        if self.plan.replay == 0
            && self
                .free
                .is_some_and(|n| (n as f64) < self.rate(bytes, elapsed / 1000) * 120.)
        {
            messages.push(("low-disk", "Less than two minutes of disk space left."));
        }
        if self.shared.camera_missing.load(Ordering::Acquire) {
            messages.push(("camera", "Camera disconnected. Waiting for it to return."));
        }
        if let Some(sound) = &self.sound {
            for (meter, mic) in [(&sound.mic, true), (&sound.sound, false)] {
                let Some(m) = meter else { continue };
                if m.muted.load(Ordering::Acquire) {
                    continue;
                }
                if m.lost.load(Ordering::Acquire) {
                    messages.push(if mic {
                        ("mic-lost", "Microphone disconnected.")
                    } else {
                        ("sound-lost", "Sound device disconnected.")
                    });
                } else if m.muted_outside.load(Ordering::Acquire) {
                    messages.push(("system-mute", "Microphone muted in system settings."));
                } else if elapsed >= 10_000_000 && m.quiet_for() >= 10_000 * clock::MS {
                    messages.push(if mic {
                        ("mic-silent", "No microphone sound for ten seconds.")
                    } else {
                        ("sound-silent", "No computer sound for ten seconds.")
                    });
                }
            }
        }
        if self
            .studio
            .as_ref()
            .is_some_and(|studio| studio.dropped() > 0)
        {
            messages.push(("skipped", "Frames skipped. A lower frame rate may help."));
        }
        self.told
            .retain(|code| messages.iter().any(|(active, _)| active == code));
        if self
            .notice
            .as_ref()
            .is_some_and(|n| self.told.contains(&n.code) || n.code == "save")
            && self
                .last_notice
                .is_some_and(|t| t.elapsed() < Duration::from_secs(5))
        {
            return;
        }
        self.notice = None;
        if let Some((code, text)) = messages
            .into_iter()
            .find(|(code, _)| !self.told.contains(code))
        {
            self.told.push(code);
            self.last_notice = Some(Instant::now());
            self.notice = Some(Notice {
                code,
                text: text.to_owned(),
            });
        }
    }

    fn keep_limits(&mut self) {
        if self.phase != Phase::Recording || self.plan.replay > 0 {
            return;
        }
        if let Some(seconds) = self.plan.limit {
            let end = i64::from(seconds) * 1_000_000;
            if self.timeline.length() >= end
                && !self.settling
                && let Some(moment) = self.timeline.moment(end)
            {
                self.end_stretch(moment);
                return self.stop(None);
            }
        }
        if let Some(most) = self.size_limit()
            && self.size.load(Ordering::Acquire) * 100 >= most * 99
        {
            self.stop(None);
        }
    }

    fn size_limit(&self) -> Option<u64> {
        self.plan.limit_mb.map(|mb| u64::from(mb) * 1_000_000)
    }

    fn finish(&mut self) {
        self.shared.stop.store(true, Ordering::Release);
        let mut threads = std::mem::take(&mut self.threads);
        if let Some(sound) = &self.sound
            && let Some(began) = self.began
        {
            let duration = clock::now() - began;
            for (meter, text) in [
                (&sound.sound, "The computer sound track is silent"),
                (&sound.mic, "The microphone track is silent"),
            ] {
                if meter.as_ref().is_some_and(|m| {
                    !m.muted.load(Ordering::Acquire)
                        && duration > 1_000 * clock::MS
                        && m.silence() >= duration
                }) {
                    self.warnings.push(text.into());
                }
            }
        }
        if !self.discard
            && let Some(studio) = &self.studio
        {
            let lost = studio.missing();
            self.final_counts = Some((studio.recoveries(), lost / 1000, studio.dropped()));
            if lost > 0 {
                let warning = format!(
                    "Recording resumed. About {:.2} s of video missing",
                    lost as f64 / 1_000_000.
                );
                eprintln!("{warning}.");
                self.warnings.push(warning);
            }
        }
        let (studio, sound, out) = (self.studio.take(), self.sound.take(), self.out.take());
        let cut = self.cut.filter(|_| !self.discard).zip(self.file.clone());
        let container = self.plan.container;
        let work = move || {
            let _ = joined(&mut threads.capture);
            let _ = joined(&mut threads.camera);
            drop(studio);
            let encoded = joined(&mut threads.encoder);
            if let Some(mut sound) = sound {
                sound.close();
            }
            let mixed = joined(&mut threads.mixer);
            drop(out);
            joined(&mut threads.writer).unwrap_or(Ok(()))?;
            encoded.unwrap_or(Ok(()))?;
            mixed.unwrap_or(Ok(()))?;
            if let Some((ms, path)) = cut
                && let Err(e) = writer::cut(&path, container, ms * 1000)
            {
                warn!("the end was not cut off: {e:#}");
            }
            Ok(())
        };
        match thread::Builder::new().name("finish".into()).spawn(work) {
            Ok(thread) => self.finished = Some(thread),
            Err(e) => self.interrupted("finish", e.to_string()),
        }
    }

    fn conclude(&mut self, result: Result<()>) -> Outcome {
        let interrupted = self
            .notice
            .as_ref()
            .is_some_and(|n| !self.told.contains(&n.code));
        if self.discard {
            let discard = if self.plan.replay > 0 {
                self.aside.take().map(|(path, _)| path)
            } else {
                self.file.take()
            };
            if let Some(path) = discard {
                let _ = fs::remove_file(path);
            }
            return if interrupted {
                Outcome::Failed
            } else {
                Outcome::Discarded
            };
        }
        if self.plan.replay > 0 {
            if let Some((path, _)) = self.aside.take() {
                self.file = Some(path);
            } else {
                return if interrupted {
                    Outcome::Failed
                } else {
                    Outcome::Discarded
                };
            }
        }
        match result {
            Ok(()) => Outcome::Saved,
            Err(e) => {
                let folder = self.folder().display().to_string();
                self.notice = Some(Notice {
                    code: "write",
                    text: format!("{e:#}. What was recorded is in {folder}"),
                });
                Outcome::Failed
            }
        }
    }

    fn collect_saves(&mut self, control: &mut Control) {
        let mut waiting = Vec::new();
        for save in std::mem::take(&mut self.saves) {
            let result = match save.done.try_recv() {
                Err(TryRecvError::Empty) => {
                    waiting.push(save);
                    continue;
                }
                Ok(result) => result,
                Err(TryRecvError::Disconnected) => Err(anyhow!("the file writer stopped")),
            };
            match result {
                Ok(()) => {
                    self.file = Some(save.path.clone());
                    self.deliver(&save.path, save.replay);
                    if let Some(client) = save.client {
                        control.answer(client, &self.status(self.phase.name()));
                    }
                }
                Err(e) => {
                    warn!("nothing was saved: {e:#}");
                    self.last_notice = Some(Instant::now());
                    self.notice = Some(Notice {
                        code: "save",
                        text: format!("{e:#}"),
                    });
                    if let Some(client) = save.client {
                        control.answer(client, "error");
                    }
                }
            }
        }
        self.saves = waiting;
    }

    fn deliver(&self, path: &Path, replay: bool) {
        println!("{}", path.display());
        let Some(path) = path.to_str() else {
            return;
        };
        if std::env::var("SOLAR_HOOK").as_deref() == Ok("1") {
            let kind = if replay { "replay" } else { "regular" };
            desktop::launch("solar", &["hook", "after_record", path, kind]);
        }
        if !self.args_notify {
            return;
        }
        let click = std::env::var("SOLAR_CLICK").unwrap_or("open".into());
        let mut args = vec!["--recorded", path, "--on-click", &click];
        let warning = self.warnings.join(". ");
        if !warning.is_empty() && !replay {
            args.extend(["--recording-warning", &warning]);
        }
        if replay {
            args.push("--replay");
        }
        desktop::launch("solar-capture", &args);
    }

    fn farewell(&self, outcome: &Outcome) -> String {
        self.status(match outcome {
            Outcome::Saved => "saved",
            Outcome::Discarded => "discarded",
            Outcome::Failed => "failed",
        })
    }

    fn rate(&self, bytes: u64, ms: i64) -> f64 {
        if ms > 10_000 && bytes > 0 {
            return bytes as f64 * 1000. / ms as f64;
        }
        let sound = sound::tracks(&self.plan) as f64 * 24_000.;
        let Some(working) = self.studio.as_ref().and_then(|s| s.working()) else {
            return sound.max(24_000.);
        };
        let per_pixel = match self.plan.quality.level {
            Level::Small => 0.03,
            Level::High => 0.08,
            Level::Best => 0.15,
        };
        let less = if working.codec == "h264" { 1. } else { 0.7 };
        let pixels = f64::from(working.size.0) * f64::from(working.size.1) * f64::from(working.fps);
        pixels * per_pixel * less / 8. + sound
    }

    fn status(&self, state: &str) -> String {
        let load = |flag: &AtomicBool| flag.load(Ordering::Acquire);
        let ms = self.timeline.length() / 1000;
        let working = self.studio.as_ref().and_then(|s| s.working());
        let mic = self.sound.as_ref().and_then(|s| s.mic.as_ref());
        let sound = self.sound.as_ref().and_then(|s| s.sound.as_ref());
        let saved = self
            .file
            .as_ref()
            .filter(|_| state == "saved")
            .and_then(|f| fs::metadata(f).ok());
        let bytes = saved.map_or_else(|| self.size.load(Ordering::Acquire), |m| m.len());
        let left = self
            .free
            .map(|free| (free as f64 / self.rate(bytes, ms) / 60. * 10.).floor() / 10.);
        let studio = self.studio.as_deref();
        let lens = self.plan.lens.is_some() && self.plan.source != Source::Camera;
        let mut s = Map::new();
        let mut put = |key: &str, value: Value| drop(s.insert(key.into(), value));
        put("state", json!(state));
        put("paused", json!(self.phase == Phase::Paused));
        put("mic", json!(self.plan.mic.is_some()));
        put("muted", json!(mic.is_some_and(|m| load(&m.muted))));
        put("sound", json!(!self.plan.sounds.is_empty()));
        put("soundMuted", json!(sound.is_some_and(|m| load(&m.muted))));
        put("micLevel", json!(mic.map_or(0., |m| m.level())));
        put("soundLevel", json!(sound.map_or(0., |m| m.level())));
        put("replay", json!(self.plan.replay > 0));
        put(
            "recording",
            json!(self.plan.replay == 0 || self.aside.is_some()),
        );
        put("source", json!(self.plan.source.name()));
        put("region", json!(self.plan.region));
        put("display", json!(*self.shared.display.lock().unwrap()));
        put("direct", json!(studio.is_some_and(Studio::direct)));
        put("quick", json!(studio.is_some_and(Studio::quick)));
        put(
            "recovering",
            json!(self.begun() && (load(&self.shared.missing) || studio.is_some_and(Studio::lost))),
        );
        put("recoveries", json!(studio.map_or(0, Studio::recoveries)));
        put("missingMs", json!(studio.map_or(0, |s| s.missing() / 1000)));
        put("ms", json!(ms));
        put("file", json!(self.file));
        put("bytes", json!(bytes));
        put("freeBytes", json!(self.free));
        put("minutesLeft", json!(left));
        put(
            "limitMs",
            json!(self.plan.limit.map(|s| u64::from(s) * 1000)),
        );
        put("limitBytes", json!(self.size_limit()));
        put("camera", json!(lens));
        put(
            "cameraOn",
            json!(lens && studio.is_some_and(Studio::camera_on)),
        );
        put(
            "cameraBox",
            json!(studio.filter(|_| lens).and_then(Studio::camera_box)),
        );
        put("codec", json!(working.as_ref().map(|w| w.codec)));
        put("encoder", json!(working.as_ref().map(|w| &w.encoder)));
        put("container", json!(self.plan.container.ending()));
        put("width", json!(working.as_ref().map(|w| w.size.0)));
        put("height", json!(working.as_ref().map(|w| w.size.1)));
        put("fps", json!(working.as_ref().map(|w| w.fps)));
        put("dropped", json!(studio.map_or(0, Studio::dropped)));
        put(
            "notice",
            self.notice
                .as_ref()
                .map_or(Value::Null, |n| json!({"code": n.code, "text": n.text})),
        );
        // The writer must release the encoder before it can send the final status.
        if let Some((recoveries, missing, dropped)) = self.final_counts {
            put("recoveries", json!(recoveries));
            put("missingMs", json!(missing));
            put("dropped", json!(dropped));
        }
        Value::Object(s).to_string()
    }
}

pub fn already_running() -> bool {
    let Some(status) = control::ask("status").and_then(|s| serde_json::from_str::<Value>(&s).ok())
    else {
        return false;
    };
    let seconds = status["ms"].as_i64().unwrap_or(0) / 1000;
    println!("Already recording for {}:{:02}", seconds / 60, seconds % 60);
    true
}
