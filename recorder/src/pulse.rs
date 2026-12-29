use std::{
    cell::{Cell, RefCell},
    rc::Rc,
    sync::{
        Arc,
        atomic::{AtomicBool, AtomicU32, Ordering},
        mpsc::Sender,
    },
    thread,
    time::Duration,
};

use anyhow::{Context as _, Result, anyhow, bail, ensure};
use libpulse_binding::{
    callbacks::ListResult,
    context::{self, Context, introspect::SinkInputInfo, subscribe::InterestMaskSet},
    def::BufferAttr,
    mainloop::standard::Mainloop,
    proplist::{Proplist, properties},
    sample::{Format, Spec},
    stream::{self, FlagSet, PeekResult, Stream},
    time::MicroSeconds,
};
use log::{info, warn};

use crate::{
    clock::{self, MS},
    options::Listen,
    sound::{Meter, Note, RATE, Stereo},
};

#[derive(Clone, Debug, PartialEq)]
pub struct Player {
    pub index: u32,
    pub sink: u32,
    pub name: String,
    pub playing: bool,
    process: Option<String>,
    known: Vec<String>,
}

impl Player {
    fn new(i: &SinkInputInfo) -> Self {
        let get = |key: &str| i.proplist.get_str(key).filter(|v| !v.is_empty());
        let known: Vec<_> = [
            properties::APPLICATION_NAME,
            properties::APPLICATION_PROCESS_BINARY,
            properties::APPLICATION_ID,
            "node.name",
        ]
        .into_iter()
        .filter_map(get)
        .collect();
        let title = || i.name.as_ref().map(ToString::to_string).unwrap_or_default();
        Self {
            index: i.index,
            sink: i.sink,
            name: known.first().cloned().unwrap_or_else(title),
            playing: !i.corked,
            process: get(properties::APPLICATION_PROCESS_ID),
            known,
        }
    }

    fn is(&self, name: &str) -> bool {
        self.known.iter().any(|k| k.eq_ignore_ascii_case(name))
    }
}

#[derive(Clone, Debug)]
pub struct Microphone {
    pub id: String,
    pub name: String,
    pub muted: bool,
    pub default: bool,
}

#[derive(Default)]
struct Defaults {
    sink: String,
    source: String,
}

pub struct Server {
    context: Context,
    mainloop: Mainloop,
    changed: Rc<Cell<bool>>,
}

impl Server {
    fn step(&mut self) -> Result<()> {
        self.mainloop.prepare(Some(MicroSeconds(20_000)))?;
        self.mainloop.poll()?;
        self.mainloop.dispatch()?;
        Ok(())
    }

    pub fn connect() -> Result<Self> {
        let mainloop = Mainloop::new().context("out of memory")?;
        let mut about = Proplist::new().context("out of memory")?;
        let _ = about.set_str(properties::APPLICATION_NAME, "Solar");
        let context =
            Context::new_with_proplist(&mainloop, "Solar", &about).context("out of memory")?;
        let mut server = Self {
            context,
            mainloop,
            changed: Rc::default(),
        };
        server
            .context
            .connect(None, context::FlagSet::NOFLAGS, None)?;
        server.wait(|s| match s.context.get_state() {
            context::State::Ready => Ok(true),
            context::State::Failed | context::State::Terminated => bail!("no sound server"),
            _ => Ok(false),
        })?;
        Ok(server)
    }

    fn wait(&mut self, mut done: impl FnMut(&mut Self) -> Result<bool>) -> Result<()> {
        let start = clock::now();
        while !done(self)? {
            ensure!(
                clock::now() - start < 3_000 * MS,
                "the sound server doesn't answer"
            );
            self.step()?;
        }
        Ok(())
    }

    fn follow(&mut self) {
        let changed = self.changed.clone();
        self.context
            .set_subscribe_callback(Some(Box::new(move |_, _, _| changed.set(true))));
        let wanted =
            InterestMaskSet::SINK_INPUT | InterestMaskSet::SERVER | InterestMaskSet::SOURCE;
        self.context.subscribe(wanted, |_| {});
    }

    pub fn players(&mut self) -> Result<Vec<Player>> {
        let found = Rc::new(RefCell::new((Vec::new(), false)));
        let into = found.clone();
        let _asked = self
            .context
            .introspect()
            .get_sink_input_info_list(move |r| match r {
                ListResult::Item(i) => into.borrow_mut().0.push(Player::new(i)),
                _ => into.borrow_mut().1 = true,
            });
        self.wait(|_| Ok(found.borrow().1))?;
        Ok(found.take().0)
    }

    fn monitor(&mut self, sink: u32) -> Result<String> {
        let found = Rc::new(RefCell::new((None, false)));
        let into = found.clone();
        let _asked = self
            .context
            .introspect()
            .get_sink_info_by_index(sink, move |r| match r {
                ListResult::Item(i) => {
                    into.borrow_mut().0 = i.monitor_source_name.as_ref().map(ToString::to_string);
                }
                _ => into.borrow_mut().1 = true,
            });
        self.wait(|_| Ok(found.borrow().1))?;
        found.take().0.context("the program's sound device is gone")
    }

    fn defaults(&mut self) -> Result<Defaults> {
        let found = Rc::new(RefCell::new(None));
        let into = found.clone();
        let _asked = self.context.introspect().get_server_info(move |s| {
            let text = |v: &Option<std::borrow::Cow<str>>| {
                v.as_ref().map(ToString::to_string).unwrap_or_default()
            };
            *into.borrow_mut() = Some(Defaults {
                sink: text(&s.default_sink_name),
                source: text(&s.default_source_name),
            });
        });
        self.wait(|_| Ok(found.borrow().is_some()))?;
        Ok(found.take().unwrap_or_default())
    }

    pub fn microphones(&mut self) -> Result<Vec<Microphone>> {
        let default = self.defaults()?.source;
        let found = Rc::new(RefCell::new((Vec::new(), false)));
        let into = found.clone();
        let _asked = self
            .context
            .introspect()
            .get_source_info_list(move |r| match r {
                ListResult::Item(i) if i.monitor_of_sink.is_none() => {
                    let id = i.name.as_ref().map(ToString::to_string).unwrap_or_default();
                    into.borrow_mut().0.push(Microphone {
                        name: i
                            .description
                            .as_ref()
                            .map_or_else(|| id.clone(), ToString::to_string),
                        muted: i.mute || i.volume.max().0 == 0,
                        default: id == default,
                        id,
                    });
                }
                ListResult::Item(_) => {}
                _ => into.borrow_mut().1 = true,
            });
        self.wait(|_| Ok(found.borrow().1))?;
        Ok(found.take().0)
    }
}

impl Drop for Server {
    fn drop(&mut self) {
        self.context.set_subscribe_callback(None);
        self.context.disconnect();
    }
}

struct Open {
    feed: u32,
    player: Option<u32>,
    stream: Stream,
}

fn open(server: &mut Server, title: &str, device: &str, player: Option<u32>) -> Result<Open> {
    static FEEDS: AtomicU32 = AtomicU32::new(0);
    let spec = Spec {
        format: Format::FLOAT32NE,
        rate: RATE as u32,
        channels: 2,
    };
    let mut stream =
        Stream::new(&mut server.context, title, &spec, None).context("out of memory")?;
    if let Some(index) = player {
        stream.set_monitor_stream(index)?;
    }
    let buffers = BufferAttr {
        maxlength: u32::MAX,
        tlength: u32::MAX,
        prebuf: u32::MAX,
        minreq: u32::MAX,
        fragsize: (RATE / 50) as u32 * 8,
    };
    let flags = FlagSet::ADJUST_LATENCY | FlagSet::AUTO_TIMING_UPDATE;
    stream.connect_record(Some(device), Some(&buffers), flags)?;
    server.wait(|_| match stream.get_state() {
        stream::State::Ready => Ok(true),
        stream::State::Failed | stream::State::Terminated => bail!("the source was refused"),
        _ => Ok(false),
    })?;
    Ok(Open {
        feed: FEEDS.fetch_add(1, Ordering::Relaxed),
        player,
        stream,
    })
}

/// Takes everything that arrived and stamps it with the moment it was heard. The server's own idea of
/// that moment wanders by a whole period, while arrivals are only ever late, never early.
fn collect(stream: &mut Stream, heard: &mut dyn FnMut(i64, Vec<Stereo>)) -> Result<()> {
    let limit = |us: MicroSeconds| us.0.min(2_000_000) as i64 * 1000;
    // A monitor hears sound before the speakers play it
    let device = stream
        .get_timing_info()
        .map_or(0, |t| limit(t.sink_usec) - limit(t.source_usec));
    loop {
        let waiting = stream.readable_size().unwrap_or(0) as i64 / 8;
        let at = clock::now() + device - waiting * 1000 * MS / RATE;
        let samples: Vec<Stereo> = match stream.peek()? {
            PeekResult::Empty => return Ok(()),
            PeekResult::Hole(_) => vec![],
            PeekResult::Data(bytes) => {
                let value = |b: &[u8]| {
                    let v = f32::from_ne_bytes([b[0], b[1], b[2], b[3]]);
                    if v.is_finite() { v } else { 0. }
                };
                bytes
                    .as_chunks::<8>()
                    .0
                    .iter()
                    .map(|b| [value(&b[..4]), value(&b[4..])])
                    .collect()
            }
        };
        stream.discard()?;
        if !samples.is_empty() {
            heard(at, samples);
        }
    }
}

pub struct Ear {
    pub what: Listen,
    pub source: usize,
    pub title: &'static str,
    pub mic: bool,
    pub notes: Sender<Note>,
    pub meter: Arc<Meter>,
    pub stop: Arc<AtomicBool>,
}

impl Ear {
    pub fn run(self, opened: Sender<Result<()>>) {
        let mut player = None;
        let mut first = true;
        while !self.stop.load(Ordering::Acquire) {
            if self.mic && self.meter.muted.load(Ordering::Acquire) {
                if first {
                    let _ = opened.send(Ok(()));
                    first = false;
                }
                thread::sleep(Duration::from_millis(20));
                continue;
            }
            let mut reached = false;
            let result = self.attend(&mut player, &mut || {
                reached = true;
                self.meter.listening();
                if self.meter.lost.swap(false, Ordering::AcqRel) {
                    info!("{} is back", self.title);
                }
                let _ = opened.send(Ok(()));
            });
            let Err(e) = result else { continue };
            if first && !reached {
                let _ = opened.send(Err(anyhow!("{e:#}")));
            }
            if !self.meter.lost.swap(true, Ordering::AcqRel) {
                warn!("{}: {e:#}", self.title);
            }
            first = false;
            for _ in 0..10 {
                if self.stop.load(Ordering::Acquire) {
                    return;
                }
                thread::sleep(Duration::from_millis(50));
            }
        }
    }

    fn attend(&self, player: &mut Option<Player>, opened: &mut dyn FnMut()) -> Result<()> {
        let mut server = Server::connect()?;
        server.follow();
        let mut streams: Vec<Open> = Vec::new();
        match &self.what {
            Listen::Device(name) => {
                if self.mic && name == "@DEFAULT_SOURCE@" {
                    ensure!(
                        server.microphones()?.iter().any(|m| m.default),
                        "No default microphone"
                    );
                }
                streams.push(open(&mut server, self.title, name, None)?);
            }
            Listen::App(name) => {
                if let Ok(index) = name.parse::<u32>()
                    && player.is_none()
                {
                    let found = server.players()?.into_iter().find(|p| p.index == index);
                    *player = Some(found.context("Application is no longer playing audio")?);
                }
            }
        }
        opened();
        self.look(&mut server, &mut streams, player.as_ref())?;
        let mut again = None;
        while !self.stop.load(Ordering::Acquire) {
            if self.mic && self.meter.muted.load(Ordering::Acquire) {
                break;
            }
            if server.changed.take() {
                again = Some(clock::now() + 300 * MS);
                self.look(&mut server, &mut streams, player.as_ref())?;
            }
            if again.is_some_and(|t| clock::now() > t) {
                again = None;
                self.look(&mut server, &mut streams, player.as_ref())?;
                self.check_default(&mut server, &streams)?;
            }
            for open in &mut streams {
                let feed = open.feed;
                collect(&mut open.stream, &mut |at, samples| {
                    self.meter.hear(&samples);
                    let _ = self.notes.send(Note::Heard(self.source, feed, at, samples));
                })?;
            }
            let gone = |o: &Open| o.stream.get_state() != stream::State::Ready;
            if streams.iter().any(gone) {
                for open in streams.extract_if(.., |o| gone(o)) {
                    let _ = self.notes.send(Note::Gone(self.source, open.feed));
                }
                if matches!(self.what, Listen::Device(_)) {
                    bail!("the source went away");
                }
                server.changed.set(true);
            }
            if server.context.get_state() != context::State::Ready {
                for open in &streams {
                    let _ = self.notes.send(Note::Gone(self.source, open.feed));
                }
                bail!("the sound server went away");
            }
            server.step()?;
        }
        for open in &mut streams {
            let _ = self.notes.send(Note::Gone(self.source, open.feed));
            let _ = open.stream.disconnect();
        }
        Ok(())
    }

    fn look(
        &self,
        server: &mut Server,
        streams: &mut Vec<Open>,
        player: Option<&Player>,
    ) -> Result<()> {
        match &self.what {
            Listen::Device(name) if self.mic => {
                let devices = server.microphones()?;
                let selected = devices
                    .iter()
                    .find(|m| m.id == *name || (m.default && name == "@DEFAULT_SOURCE@"));
                if name == "@DEFAULT_SOURCE@" {
                    ensure!(selected.is_some(), "No default microphone");
                }
                self.meter
                    .muted_outside
                    .store(selected.is_some_and(|m| m.muted), Ordering::Release);
            }
            Listen::Device(_) => {}
            Listen::App(name) => {
                for p in server.players()? {
                    let follows = match player {
                        Some(known) => {
                            p.index == known.index
                                || (p.process.is_some() && p.process == known.process)
                                || p.is(&known.name)
                        }
                        None => p.is(name),
                    };
                    if !follows || streams.iter().any(|o| o.player == Some(p.index)) {
                        continue;
                    }
                    let opened = server
                        .monitor(p.sink)
                        .and_then(|device| open(server, self.title, &device, Some(p.index)));
                    match opened {
                        Ok(open) => streams.push(open),
                        Err(e) => info!("{} from {}: {e:#}", self.title, p.name),
                    }
                }
            }
        }
        Ok(())
    }

    fn check_default(&self, server: &mut Server, streams: &[Open]) -> Result<()> {
        let Listen::Device(name) = &self.what else {
            return Ok(());
        };
        let defaults = server.defaults()?;
        let wanted = match name.as_str() {
            "@DEFAULT_MONITOR@" if !defaults.sink.is_empty() => {
                format!("{}.monitor", defaults.sink)
            }
            "@DEFAULT_SOURCE@" if !defaults.source.is_empty() => defaults.source,
            _ => return Ok(()),
        };
        for open in streams {
            let current = open
                .stream
                .get_device_name()
                .map(|n| n.to_string())
                .unwrap_or_default();
            // PipeWire names a monitor stream's device after the sink itself
            if current != wanted && format!("{current}.monitor") != wanted {
                let _ = self.notes.send(Note::Gone(self.source, open.feed));
                bail!("the default device is now {wanted}");
            }
        }
        Ok(())
    }
}
