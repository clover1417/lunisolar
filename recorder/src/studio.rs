// Modified for Solar from wl-screenrec 0.3.3 (Apache-2.0, see ../LICENSE).
use std::{
    path::{Path, PathBuf},
    sync::{
        Arc, Mutex, OnceLock,
        atomic::{AtomicBool, AtomicI64, AtomicU32, Ordering},
        mpsc::{
            Receiver, RecvTimeoutError, Sender, SyncSender, TrySendError, channel, sync_channel,
        },
    },
    thread::{self, JoinHandle},
    time::{Duration, Instant},
};

use anyhow::{Result, anyhow, bail};
use drm::buffer::DrmFourcc;
use ffmpeg_next::{Error, Packet, Rational, codec::Parameters, frame::Video};
use log::{info, warn};
use wayland_client::protocol::wl_output::Transform;

use crate::{
    clock::{self, MS, Timeline},
    device::{Device, Kind, Pool, pixel, share},
    options::{Codec, Inset, Plan, Quality, Rate},
    pace::{Grid, Step},
    pipeline::{Goal, Look, Overlay, Pipeline, Route, parameter_sets},
    shape::Rect,
    writer::{MICROSECONDS, Track, Write},
};

const QUEUED: usize = 6;
const POOL: i32 = 14;

enum Job {
    Picture(Video, i64, u32),
    Pipeline(Box<Pipeline>, u32),
    Begin,
    End(i64, Sender<()>),
}

#[derive(Clone, Debug)]
pub struct Offer {
    pub node: PathBuf,
    pub formats: Vec<(DrmFourcc, Vec<u64>)>,
    pub size: (i32, i32),
    pub crop: Rect,
    pub transform: Transform,
}

pub struct Shared {
    pub pool: Arc<Pool>,
    pub fourcc: DrmFourcc,
    pub generation: u32,
}

type Selection = (Route, Look, Option<(Arc<Pool>, DrmFourcc)>);

#[derive(Default)]
struct Choice {
    size: Option<(i32, i32)>,
    codec: Option<Codec>,
    broken: Vec<Route>,
    proven: Vec<(Route, Goal)>,
    current: Option<Selection>,
    failures: u32,
    failed: Option<Instant>,
}

#[derive(Default)]
struct Counters {
    lost: AtomicBool,
    behind: AtomicBool,
    quick: AtomicBool,
    key: AtomicBool,
    seen: AtomicBool,
    generation: AtomicU32,
    pictures: AtomicU32,
    dropped: AtomicU32,
    recoveries: AtomicU32,
    missing: AtomicI64,
}

#[derive(Default)]
struct Stand {
    on: bool,
    inset: Option<Inset>,
    shape: (i32, i32),
    picture: Option<Video>,
    fresh: bool,
}

impl Stand {
    fn overlay(&self, size: (i32, i32)) -> Option<Overlay> {
        let inset = self.inset.filter(|_| self.on && self.picture.is_some())?;
        Some(Overlay {
            place: inset.place(size, self.shape),
            shape: self.shape,
        })
    }
}

#[derive(Clone, Debug)]
pub struct Working {
    pub codec: &'static str,
    pub encoder: String,
    pub size: (i32, i32),
    pub fps: u32,
}

pub struct Studio {
    rate: Rate,
    fps: OnceLock<u32>,
    quality: Quality,
    lines: Option<u32>,
    software: bool,
    camera: Arc<Mutex<Stand>>,
    choice: Mutex<Choice>,
    counters: Arc<Counters>,
    pace: Mutex<Pace>,
    jobs: SyncSender<Job>,
}

struct Pace {
    since: Instant,
    sent: u32,
    skipped: u32,
}

impl Pace {
    fn new() -> Self {
        Self {
            since: Instant::now(),
            sent: 0,
            skipped: 0,
        }
    }

    fn behind(&mut self, skipped: bool) -> bool {
        self.sent += 1;
        self.skipped += u32::from(skipped);
        // A queue's worth of losses at startup can turn into a backlog of
        // repeated frames before the normal two-second sample is ready.
        if self.skipped >= QUEUED as u32 && self.skipped * 4 > self.sent {
            *self = Self::new();
            return true;
        }
        if self.since.elapsed() < Duration::from_secs(2) {
            return false;
        }
        let behind = self.skipped * 20 > self.sent;
        *self = Self::new();
        behind
    }
}

fn target((w, h): (i32, i32), lines: Option<u32>) -> (i32, i32) {
    let short = w.min(h);
    let lines = lines.map_or(short, |l| short.min(l as i32));
    let scaled = |v: i32| {
        if lines == short {
            (v / 2 * 2).max(2)
        } else {
            ((f64::from(v) * f64::from(lines) / f64::from(short) / 2.).round() as i32 * 2).max(2)
        }
    };
    (scaled(w), scaled(h))
}

fn trimmed(r: Rect) -> Rect {
    let even = |v: i32| if v > 2 { v / 2 * 2 } else { v };
    Rect {
        w: even(r.w),
        h: even(r.h),
        ..r
    }
}

impl Studio {
    pub fn new(
        plan: &Plan,
        timeline: Arc<Timeline>,
        out: SyncSender<Write>,
    ) -> Result<(Arc<Self>, JoinHandle<Result<()>>)> {
        let (jobs, queue) = sync_channel(QUEUED);
        let counters = Arc::new(Counters::default());
        let camera = Arc::new(Mutex::new(Stand {
            on: true,
            inset: plan.lens.as_ref().map(|l| l.inset),
            ..Default::default()
        }));
        let room = Room {
            pipeline: None,
            generation: 0,
            grid: Grid::new(60, true),
            constant: plan.rate != Rate::Content,
            interval: 16_667,
            base: MICROSECONDS,
            timeline,
            counters: counters.clone(),
            camera: camera.clone(),
            newest: None,
            input: None,
            running: false,
            closing: None,
            out,
            header: None,
            prefix: None,
            delivered: None,
            last: None,
            key: 0,
            gap: None,
        };
        let thread = thread::Builder::new()
            .name("encode".into())
            .spawn(move || room.run(&queue))?;
        let studio = Arc::new(Self {
            rate: plan.rate,
            fps: OnceLock::new(),
            quality: plan.quality,
            lines: plan.lines,
            software: plan.software,
            camera,
            choice: Mutex::default(),
            counters,
            pace: Mutex::new(Pace::new()),
            jobs,
        });
        Ok((studio, thread))
    }

    /// How often the source can change, in thousandths of a hertz. The first answer counts.
    pub fn refresh(&self, millihertz: i32) {
        let hertz = ((millihertz + 500) / 1000).clamp(1, 1000) as u32;
        self.fps.get_or_init(|| match self.rate {
            Rate::Fixed(fps) => fps,
            Rate::Display | Rate::Content => hertz,
        });
    }

    pub fn fps(&self) -> u32 {
        *self.fps.get_or_init(|| match self.rate {
            Rate::Fixed(fps) => fps,
            _ => 60,
        })
    }

    pub fn lost(&self) -> bool {
        self.counters.lost.load(Ordering::Acquire)
    }

    pub fn give_up(&self) {
        self.counters.lost.store(true, Ordering::Release);
    }

    pub fn direct(&self) -> bool {
        self.choice
            .lock()
            .unwrap()
            .current
            .as_ref()
            .is_some_and(|(_, _, shared)| shared.is_some())
    }

    pub fn working(&self) -> Option<Working> {
        let choice = self.choice.lock().unwrap();
        let route = &choice.current.as_ref()?.0;
        Some(Working {
            codec: route.codec.name(),
            encoder: route.encoder(),
            size: choice.size?,
            fps: self.fps(),
        })
    }

    pub fn has_picture(&self) -> bool {
        self.counters.seen.load(Ordering::Acquire) && !self.lost()
    }

    pub fn dropped(&self) -> u32 {
        self.counters.dropped.load(Ordering::Acquire)
    }

    pub fn recoveries(&self) -> u32 {
        self.counters.recoveries.load(Ordering::Acquire)
    }

    pub fn missing(&self) -> i64 {
        self.counters.missing.load(Ordering::Acquire)
    }

    pub fn quick(&self) -> bool {
        self.counters.quick.load(Ordering::Acquire)
    }

    fn goal(&self, choice: &mut Choice, crop: &Rect) -> Goal {
        let size = *choice
            .size
            .get_or_insert(target((crop.w, crop.h), self.lines));
        let stand = self.camera.lock().unwrap();
        Goal {
            size,
            fps: self.fps(),
            quality: self.quality,
            camera: stand.overlay(size),
        }
    }

    fn codecs(&self, choice: &Choice, size: (i32, i32)) -> Vec<Codec> {
        if let Some(codec) = choice.codec.or(self.quality.codec) {
            return vec![codec];
        }
        if self.quality.sharp {
            return vec![Codec::Hevc, Codec::H264];
        }
        if size.0.max(size.1) > 4096 {
            return vec![Codec::Hevc, Codec::Av1, Codec::H264];
        }
        vec![Codec::H264, Codec::Hevc, Codec::Av1]
    }

    fn note_failure(&self, choice: &mut Choice) {
        if !self.lost() {
            return;
        }
        if choice
            .failed
            .is_none_or(|t| t.elapsed() > Duration::from_secs(30))
        {
            choice.failures = 0;
        }
        choice.failed = Some(Instant::now());
        choice.failures += 1;
        if let Some((route, ..)) = choice.current.take()
            && choice.failures > 4
        {
            warn!(
                "giving up on {}, it failed {} times",
                route.encoder(),
                choice.failures
            );
            choice.broken.push(route);
            choice.failures = 0;
        }
    }

    fn try_route(
        &self,
        choice: &mut Choice,
        route: &Route,
        look: &Look,
        goal: &Goal,
        modifiers: Option<&[u64]>,
    ) -> Result<Option<Arc<Pool>>> {
        let known = choice
            .proven
            .iter()
            .any(|(r, g)| r == route && g.size == goal.size);
        let mut tries = if known { 20 } else { 1 };
        loop {
            tries -= 1;
            match prepare(route, look, goal, modifiers) {
                Ok((pipeline, pool)) => {
                    if !known {
                        choice.proven.push((route.clone(), goal.clone()));
                    }
                    choice.codec = Some(route.codec);
                    let generation = self.counters.generation.fetch_add(1, Ordering::AcqRel) + 1;
                    self.jobs
                        .send(Job::Pipeline(Box::new(pipeline), generation))
                        .map_err(|_| anyhow!("the encoder thread stopped"))?;
                    self.counters.lost.store(false, Ordering::Release);
                    return Ok(pool);
                }
                Err(e) if tries == 0 => return Err(e),
                Err(_) => thread::sleep(Duration::from_millis(250)),
            }
        }
    }

    pub fn share(&self, offer: &Offer) -> Result<Shared> {
        if self.software {
            bail!("the processor does the encoding");
        }
        let crop = trimmed(offer.crop);
        let mut choice = self.choice.lock().unwrap();
        let choice = &mut *choice;
        let goal = self.goal(choice, &crop);
        if !self.lost()
            && let Some((_, look, Some((pool, fourcc)))) = &choice.current
            && look.size == offer.size
            && look.crop == crop
            && look.transform == offer.transform
        {
            return Ok(Shared {
                pool: pool.clone(),
                fourcc: *fourcc,
                generation: self.counters.generation.load(Ordering::Acquire),
            });
        }
        self.note_failure(choice);
        let preferred = [
            DrmFourcc::Xrgb8888,
            DrmFourcc::Xbgr8888,
            DrmFourcc::Xrgb2101010,
            DrmFourcc::Xbgr2101010,
        ];
        let mut reasons = Vec::new();
        for route in self
            .codecs(choice, goal.size)
            .into_iter()
            .flat_map(|c| Route::shared(&offer.node, c))
        {
            if choice.broken.contains(&route) {
                continue;
            }
            for wanted in preferred {
                let Some((fourcc, modifiers)) = offer.formats.iter().find(|f| f.0 == wanted) else {
                    continue;
                };
                let look = Look {
                    format: pixel(*fourcc).ok_or_else(|| anyhow!("unknown picture format"))?,
                    size: offer.size,
                    crop,
                    transform: offer.transform,
                };
                match self.try_route(choice, &route, &look, &goal, Some(modifiers)) {
                    Ok(Some(pool)) => {
                        info!(
                            "{} on {} takes {fourcc} straight from the screen",
                            route.encoder(),
                            offer.node.display()
                        );
                        choice.current = Some((route, look, Some((pool.clone(), *fourcc))));
                        return Ok(Shared {
                            pool,
                            fourcc: *fourcc,
                            generation: self.counters.generation.load(Ordering::Acquire),
                        });
                    }
                    Ok(None) => {}
                    Err(e) => reasons.push(format!("{} {fourcc}: {e:#}", route.encoder())),
                }
            }
        }
        bail!("{}", reasons.join("\n"))
    }

    pub fn copy(&self, look: &Look, near: Option<&Path>) -> Result<u32> {
        let look = &Look {
            crop: trimmed(look.crop),
            ..look.clone()
        };
        let mut choice = self.choice.lock().unwrap();
        let choice = &mut *choice;
        let goal = self.goal(choice, &look.crop);
        if !self.lost()
            && let Some((_, current, None)) = &choice.current
            && current == look
        {
            return Ok(self.counters.generation.load(Ordering::Acquire));
        }
        self.note_failure(choice);
        let codecs = self.codecs(choice, goal.size);
        let mut routes = Vec::new();
        if !self.software {
            routes.extend(codecs.iter().flat_map(|c| Route::copied(near, *c)));
        }
        routes.extend(codecs.iter().flat_map(|c| Route::processor(*c)));
        let mut reasons = Vec::new();
        for route in routes {
            if choice.broken.contains(&route) {
                continue;
            }
            match self.try_route(choice, &route, look, &goal, None) {
                Ok(_) => {
                    info!("{} takes {:?} from memory", route.encoder(), look.format);
                    choice.current = Some((route, look.clone(), None));
                    return Ok(self.counters.generation.load(Ordering::Acquire));
                }
                Err(e) => reasons.push(format!("{}: {e:#}", route.encoder())),
            }
        }
        for reason in &reasons {
            warn!("{reason}");
        }
        match (self.quality.codec, self.quality.sharp) {
            (_, true) => bail!(
                "This computer cannot encode sharp colored text (4:4:4). Turn it off and try again."
            ),
            (Some(Codec::H264), _) => {
                bail!("No working H.264 encoder. Check FFmpeg and the installed codecs.")
            }
            (Some(Codec::Hevc), _) => {
                bail!("This computer cannot encode HEVC. Choose the automatic codec.")
            }
            (Some(Codec::Av1), _) => {
                bail!("This computer cannot encode AV1. Choose the automatic codec.")
            }
            (None, _) => bail!("No working video encoder. Check FFmpeg and the installed codecs."),
        }
    }

    pub fn push(&self, picture: Video, at: i64, generation: u32) {
        let skipped = match self.jobs.try_send(Job::Picture(picture, at, generation)) {
            Ok(()) => false,
            Err(TrySendError::Full(_)) => true,
            Err(TrySendError::Disconnected(_)) => return,
        };
        self.counters
            .dropped
            .fetch_add(u32::from(skipped), Ordering::AcqRel);
        if self.pace.lock().unwrap().behind(skipped) {
            self.counters.behind.store(true, Ordering::Release);
        }
    }

    pub fn show_camera(&self, picture: Video) {
        let mut stand = self.camera.lock().unwrap();
        stand.shape = (picture.width() as i32, picture.height() as i32);
        stand.picture = Some(picture);
        stand.fresh = true;
    }

    pub fn turn_camera(&self, on: bool) {
        self.camera.lock().unwrap().on = on;
    }

    pub fn camera_on(&self) -> bool {
        self.camera.lock().unwrap().on
    }

    pub fn move_camera(&self, inset: Inset) {
        let mut stand = self.camera.lock().unwrap();
        stand.inset = Some(inset);
        stand.fresh = true;
    }

    pub fn camera_box(&self) -> Option<[f64; 4]> {
        let (w, h) = self.choice.lock().unwrap().size?;
        let stand = self.camera.lock().unwrap();
        stand.picture.as_ref()?;
        let r = stand.inset?.place((w, h), stand.shape);
        let part = |v: i32, all: i32| f64::from(v) / f64::from(all);
        Some([part(r.x, w), part(r.y, h), part(r.w, w), part(r.h, h)])
    }

    pub fn begin(&self) {
        let _ = self.jobs.send(Job::Begin);
    }

    pub fn end(&self, at: i64) -> Receiver<()> {
        let (done, wait) = channel();
        let _ = self.jobs.send(Job::End(at, done));
        wait
    }

    pub fn whole_picture(&self) {
        self.counters.key.store(true, Ordering::Release);
    }
}

pub fn prepare(
    route: &Route,
    look: &Look,
    goal: &Goal,
    modifiers: Option<&[u64]>,
) -> Result<(Pipeline, Option<Arc<Pool>>)> {
    let device = match (&route.node, route.memory()) {
        (Some(node), Some(kind)) if route.converts_on_card || kind != Kind::Vulkan => {
            Some(Arc::new(Device::open(kind, node)?))
        }
        _ => None,
    };
    let pool = match (modifiers, &device) {
        (Some(list), Some(device)) => Some(Arc::new(Pool::new(
            device,
            look.format,
            look.size,
            POOL,
            list,
        )?)),
        (Some(_), None) => bail!("no graphics card"),
        _ => None,
    };
    let mut pipeline = Pipeline::open(route, look, goal, device, pool.clone(), false)?;
    pipeline.prove()?;
    Ok((pipeline, pool))
}

struct Room {
    pipeline: Option<Pipeline>,
    generation: u32,
    grid: Grid<Video>,
    constant: bool,
    interval: i64,
    base: Rational,
    timeline: Arc<Timeline>,
    counters: Arc<Counters>,
    camera: Arc<Mutex<Stand>>,
    newest: Option<Video>,
    input: Option<Video>,
    running: bool,
    closing: Option<(i64, Sender<()>)>,
    out: SyncSender<Write>,
    header: Option<Vec<u8>>,
    prefix: Option<Vec<u8>>,
    delivered: Option<i64>,
    last: Option<i64>,
    key: i64,
    gap: Option<i64>,
}

impl Room {
    fn run(mut self, queue: &Receiver<Job>) -> Result<()> {
        loop {
            let wait = Duration::from_micros(self.interval.clamp(4_000, 40_000) as u64);
            match queue.recv_timeout(wait) {
                Ok(Job::Picture(picture, at, generation)) => {
                    if generation == self.generation && !self.counters.lost.load(Ordering::Acquire)
                    {
                        self.picture(picture, at)?;
                        // Only fill idle slots after the input queue has been quiet. Catching up
                        // to wall time here can displace the real pictures still in the queue.
                        if self.constant && self.closing.is_none() {
                            continue;
                        }
                    }
                }
                Ok(Job::Pipeline(pipeline, generation)) => self.install(*pipeline, generation)?,
                Ok(Job::Begin) => self.begin()?,
                Ok(Job::End(end, done)) => self.closing = Some((end, done)),
                Err(RecvTimeoutError::Timeout) => {}
                Err(RecvTimeoutError::Disconnected) => break,
            }
            self.tick()?;
        }
        self.close()?;
        self.drain()
    }

    fn install(&mut self, pipeline: Pipeline, generation: u32) -> Result<()> {
        if self.gap.is_none() {
            self.drain()?;
        }
        (self.input, self.newest) = (None, None);
        let header = pipeline.header();
        match &self.header {
            None => {
                let fps = pipeline.goal.fps;
                self.grid = Grid::new(fps, self.constant);
                self.interval = 1_000_000 / i64::from(fps);
                self.base = if self.constant {
                    Rational(1, fps as i32)
                } else {
                    Rational(1, 90_000)
                };
                let track = Track {
                    parameters: Parameters::from(pipeline.encoder()),
                    time_base: self.base,
                    title: None,
                    fps: Some(fps),
                };
                self.send(Write::Track(0, track))?;
                self.header = Some(header);
            }
            Some(_) => self.set_prefix(&pipeline.route, header),
        }
        self.pipeline = Some(pipeline);
        self.generation = generation;
        Ok(())
    }

    fn set_prefix(&mut self, route: &Route, header: Vec<u8>) {
        let first = self.header.as_deref().unwrap_or_default();
        let same = route.codec == Codec::Av1 || parameter_sets(first) == parameter_sets(&header);
        self.prefix = (!same).then_some(header);
    }

    fn send(&self, message: Write) -> Result<()> {
        self.out
            .send(message)
            .map_err(|_| anyhow!("the file writer stopped"))
    }

    fn drain(&mut self) -> Result<()> {
        self.with(|p, _, out| p.finish(out))
    }

    fn lose(&mut self) {
        self.pipeline = None;
        // A reset drops submitted surfaces still waiting inside the encoder.
        self.last = self.delivered.or(self.last);
        self.gap = self.gap.or(self.last);
        self.counters.lost.store(true, Ordering::Release);
    }

    fn with(
        &mut self,
        step: impl FnOnce(&mut Pipeline, bool, &mut dyn FnMut(Packet)) -> Result<(), Error>,
    ) -> Result<()> {
        let Some(pipeline) = &mut self.pipeline else {
            return Ok(());
        };
        let mut packets = Vec::new();
        let asked = self.counters.key.swap(false, Ordering::AcqRel);
        let due = asked || self.last.is_none_or(|last| last - self.key > 2_000_000);
        let result = step(pipeline, due, &mut |p| packets.push(p));
        for mut packet in packets {
            if packet.is_key() {
                self.key = packet.pts().unwrap_or(self.key);
                if let Some(prefix) = &self.prefix {
                    packet = with_prefix(prefix, &packet);
                }
            }
            self.delivered = packet.pts().or(self.delivered);
            packet.rescale_ts(MICROSECONDS, self.base);
            packet.set_duration(i64::from(self.constant));
            self.send(Write::Packet(0, packet))?;
        }
        if let Err(e) = result {
            warn!("the encoder failed: {e}");
            self.lose();
        }
        Ok(())
    }

    fn begin(&mut self) -> Result<()> {
        self.running = true;
        let start = self.timeline.start();
        match self.newest.take() {
            Some(picture) => {
                let steps = self.grid.arrive(picture, start);
                self.play(steps)
            }
            None => Ok(()),
        }
    }

    fn picture(&mut self, picture: Video, at: i64) -> Result<()> {
        if !self.running {
            self.newest = Some(picture);
            self.counters.seen.store(true, Ordering::Release);
            return Ok(());
        }
        if self.closing.as_ref().is_some_and(|(end, _)| at >= *end) {
            self.newest = Some(picture);
            return self.close();
        }
        let place = self
            .timeline
            .place(at)
            .unwrap_or_else(|| self.timeline.start());
        let steps = self.grid.arrive(picture, place);
        self.play(steps)
    }

    fn play(&mut self, steps: Vec<Step<Video>>) -> Result<()> {
        for step in steps {
            match step {
                Step::Show(picture, at) => self.encode(&picture, at)?,
                Step::Repeat(at) => self.repeat(at)?,
            }
        }
        Ok(())
    }

    fn fresh_camera(&self) -> bool {
        let stand = self.camera.lock().unwrap();
        let shown = self
            .pipeline
            .as_ref()
            .is_some_and(|p| p.goal.camera.is_some());
        (stand.fresh && stand.on && stand.inset.is_some()) || (shown && !stand.on)
    }

    fn repeat(&mut self, at: i64) -> Result<()> {
        // Repeating pictures that are long overdue would only put the encoder further behind
        if self.closing.is_none() && self.timeline.length() - at > 500_000 {
            self.counters.dropped.fetch_add(1, Ordering::AcqRel);
            return Ok(());
        }
        if self.fresh_camera()
            && let Some(input) = self.input.take()
        {
            return self.encode(&input, at);
        }
        self.with(|p, key, out| p.repeat(at, key, out))?;
        if self.pipeline.is_some() {
            self.last = Some(at);
        }
        Ok(())
    }

    fn place_camera(&mut self) {
        let Some(pipeline) = &mut self.pipeline else {
            return;
        };
        let mut stand = self.camera.lock().unwrap();
        let overlay = stand.overlay(pipeline.goal.size);
        let placed = match pipeline.put_camera(overlay) {
            Ok(()) => stand
                .picture
                .as_ref()
                .filter(|_| overlay.is_some() && (stand.fresh || !pipeline.has_camera_picture())),
            Err(e) => {
                warn!("the camera cannot be shown here: {e:#}");
                stand.on = false;
                None
            }
        };
        if let Some(picture) = placed
            && let Err(e) = pipeline.show_camera(picture)
        {
            warn!("a camera picture was skipped: {e}");
        }
        stand.fresh = false;
    }

    fn encode(&mut self, picture: &Video, place: i64) -> Result<()> {
        if self.counters.behind.swap(false, Ordering::AcqRel) {
            self.quicken()?;
        }
        #[cfg(feature = "fault-injection")]
        if self.fault() {
            return Ok(());
        }
        let place = self.last.map_or(place, |last| place.max(last + 1));
        self.place_camera();
        self.with(|p, key, out| p.encode(picture, place, key, out))?;
        if self.pipeline.is_some() {
            self.counters.pictures.fetch_add(1, Ordering::AcqRel);
            if let Some(gap) = self.gap.take() {
                self.counters
                    .missing
                    .fetch_add((place - gap - self.interval).max(0), Ordering::AcqRel);
                self.counters.recoveries.fetch_add(1, Ordering::AcqRel);
            }
            self.last = Some(place);
            self.input = Some(share(picture));
        }
        Ok(())
    }

    fn quicken(&mut self) -> Result<()> {
        if self.pipeline.as_ref().is_none_or(|p| p.quick) {
            return Ok(());
        }
        self.drain()?;
        let Some(mut pipeline) = self.pipeline.take() else {
            return Ok(());
        };
        match pipeline.quicken() {
            Ok(()) => {
                info!("the encoder fell behind, using its faster mode");
                self.counters.quick.store(true, Ordering::Release);
                self.set_prefix(&pipeline.route, pipeline.header());
                self.pipeline = Some(pipeline);
            }
            Err(e) => {
                warn!("the encoder could not be reopened: {e:#}");
                self.lose();
            }
        }
        Ok(())
    }

    fn tick(&mut self) -> Result<()> {
        if let Some((end, _)) = &self.closing
            && (!self.running || clock::now() > end + 120 * MS)
        {
            return self.close();
        }
        if !self.running || self.closing.is_some() || self.pipeline.is_none() {
            return Ok(());
        }
        let now = self.timeline.length();
        let late = (self.interval * 2).clamp(30_000, 100_000);
        let steps = self.grid.settle(now - late);
        self.play(steps)?;
        if self.constant {
            return Ok(());
        }
        let quiet = self.last.map_or(0, |last| now - last);
        if quiet >= self.interval
            && self.fresh_camera()
            && let Some(input) = self.input.take()
        {
            return self.encode(&input, now);
        }
        if quiet > 1_000_000 {
            self.repeat(now)
        } else {
            Ok(())
        }
    }

    fn close(&mut self) -> Result<()> {
        if self.running {
            let end = self.timeline.length();
            let steps = self.grid.settle(end);
            self.play(steps)?;
            let last = end - self.interval;
            if !self.constant && self.last.is_some_and(|l| last - l > self.interval / 2) {
                self.repeat(last)?;
            }
            self.newest = self.newest.take().or_else(|| self.input.take());
        }
        self.running = false;
        if let Some((_, done)) = self.closing.take() {
            let _ = done.send(());
        }
        Ok(())
    }

    #[cfg(feature = "fault-injection")]
    fn fault(&mut self) -> bool {
        let count = self.counters.pictures.load(Ordering::Acquire);
        match std::env::var("SOLAR_FAULT").as_deref() {
            Ok("lost") if count % 120 == 119 => {
                self.counters.pictures.fetch_add(1, Ordering::AcqRel);
                self.lose();
                true
            }
            Ok("slow") if self.pipeline.as_ref().is_some_and(|p| !p.quick) => {
                thread::sleep(Duration::from_millis(25));
                false
            }
            Ok("crash") if count == 120 => {
                unsafe { libc::raise(libc::SIGSEGV) };
                false
            }
            _ => false,
        }
    }
}

fn with_prefix(prefix: &[u8], packet: &Packet) -> Packet {
    let mut whole = prefix.to_vec();
    whole.extend_from_slice(packet.data().unwrap_or_default());
    let mut out = Packet::copy(&whole);
    out.set_pts(packet.pts());
    out.set_dts(packet.dts());
    out.set_duration(packet.duration());
    out.set_flags(packet.flags());
    out
}

#[cfg(test)]
mod test {
    use super::*;

    #[test]
    fn sustained_startup_overload_switches_before_the_first_sample() {
        let mut pace = Pace::new();
        for _ in 0..QUEUED {
            assert!(!pace.behind(false));
        }
        for _ in 1..QUEUED {
            assert!(!pace.behind(true));
        }
        assert!(pace.behind(true));
        assert!(!pace.behind(false));
    }

    #[test]
    fn brief_pressure_keeps_the_current_encoder() {
        let mut pace = Pace::new();
        for _ in 0..5 * QUEUED {
            assert!(!pace.behind(false));
        }
        for _ in 0..QUEUED {
            assert!(!pace.behind(true));
        }
    }

    #[test]
    fn sizes_are_even_and_never_grow() {
        assert_eq!(target((1921, 1081), None), (1920, 1080));
        assert_eq!(target((3840, 2160), Some(1080)), (1920, 1080));
        assert_eq!(target((1080, 1920), Some(720)), (720, 1280));
        assert_eq!(target((420, 864), Some(1080)), (420, 864));
        assert_eq!(target((2560, 1080), Some(720)), (1706, 720));
        assert_eq!(target((1, 1), None), (2, 2));
    }
}
