use std::{
    collections::VecDeque,
    ptr::null_mut,
    sync::{
        Arc, Mutex,
        atomic::{AtomicBool, AtomicU32, Ordering},
        mpsc::{Receiver, RecvTimeoutError, Sender, SyncSender, channel},
    },
    thread::{self, JoinHandle},
    time::Duration,
};

use anyhow::{Context as _, Result, anyhow, bail};
use ffmpeg_next::{
    ChannelLayout, Dictionary, Error, Packet, Rational,
    codec::{self, Parameters},
    encoder,
    ffi::*,
    format::sample::{Sample, Type},
    frame::Audio,
};

use log::debug;

use crate::{
    clock::{self, MS, Timeline},
    options::{Container, Listen, Plan, Voice},
    pulse::Ear,
    writer::{Track, Write},
};

pub const RATE: i64 = 48_000;
/// A source that delivers nothing for this long is filled with silence, in samples.
const PATIENCE: i64 = RATE / 2;
/// Sound is mixed this long after it was heard, so late sources still make it.
const HOLD: i64 = RATE / 5;

pub type Stereo = [f32; 2];

pub enum Note {
    Heard(usize, u32, i64, Vec<Stereo>),
    Gone(usize, u32),
    Begin,
    End(i64, Sender<()>),
    Mute(bool, bool, Sender<()>),
}

pub struct Meter {
    recent: Mutex<(i64, f32, f32)>,
    heard: Mutex<i64>,
    listening_since: Mutex<i64>,
    volume: AtomicU32,
    pub muted: AtomicBool,
    pub muted_outside: AtomicBool,
    pub lost: AtomicBool,
}

impl Meter {
    fn new(volume: f32) -> Arc<Self> {
        Arc::new(Self {
            recent: Mutex::default(),
            heard: Mutex::new(clock::now()),
            listening_since: Mutex::new(clock::now()),
            volume: AtomicU32::new(volume.to_bits()),
            muted: AtomicBool::default(),
            muted_outside: AtomicBool::default(),
            lost: AtomicBool::default(),
        })
    }

    pub fn volume(&self) -> f32 {
        f32::from_bits(self.volume.load(Ordering::Acquire))
    }

    pub fn set_volume(&self, volume: f32) {
        self.volume.store(volume.to_bits(), Ordering::Release);
    }

    pub fn hear(&self, samples: &[Stereo]) {
        let peak = samples.iter().flatten().fold(0f32, |a, v| a.max(v.abs()));
        let now = clock::now();
        if peak > 0.001 {
            *self.heard.lock().unwrap() = now;
        }
        let mut r = self.recent.lock().unwrap();
        if now - r.0 > 100 * MS {
            *r = (now, peak, if now - r.0 > 200 * MS { 0. } else { r.1 });
        } else {
            r.1 = r.1.max(peak);
        }
    }

    pub fn level(&self) -> f32 {
        let r = self.recent.lock().unwrap();
        if self.muted.load(Ordering::Acquire) || clock::now() - r.0 > 300 * MS {
            return 0.;
        }
        (r.1.max(r.2) * self.volume()).min(1.)
    }

    pub fn listening(&self) {
        *self.listening_since.lock().unwrap() = clock::now();
    }

    pub fn quiet_for(&self) -> i64 {
        self.silence()
            .min(clock::now() - *self.listening_since.lock().unwrap())
    }

    pub fn silence(&self) -> i64 {
        clock::now() - *self.heard.lock().unwrap()
    }
}

struct Stretcher(*mut SwrContext);

unsafe impl Send for Stretcher {}

impl Stretcher {
    fn new() -> Self {
        unsafe {
            let mut swr = null_mut();
            let mut stereo = std::mem::zeroed::<AVChannelLayout>();
            av_channel_layout_default(&mut stereo, 2);
            let format = AVSampleFormat::AV_SAMPLE_FMT_FLT;
            swr_alloc_set_opts2(
                &mut swr,
                &raw mut stereo,
                format,
                RATE as i32,
                &raw mut stereo,
                format,
                RATE as i32,
                0,
                null_mut(),
            );
            av_opt_set_int(swr.cast(), c"flags".as_ptr(), SWR_FLAG_RESAMPLE as i64, 0);
            swr_init(swr);
            Self(swr)
        }
    }

    fn lag(&self) -> i64 {
        unsafe { swr_get_delay(self.0, RATE) }
    }

    fn run(&mut self, input: &[Stereo]) -> Vec<Stereo> {
        let mut out = vec![[0.; 2]; input.len() + 256];
        let mut to = [out.as_mut_ptr().cast::<u8>()];
        let mut from = [input.as_ptr().cast::<u8>()];
        let made = unsafe {
            swr_convert(
                self.0,
                to.as_mut_ptr().cast(),
                out.len() as i32,
                from.as_mut_ptr().cast(),
                input.len() as i32,
            )
        };
        out.truncate(made.max(0) as usize);
        out
    }

    fn compensate(&mut self, samples: i64) {
        unsafe { swr_set_compensation(self.0, samples as i32, RATE as i32) };
    }
}

impl Drop for Stretcher {
    fn drop(&mut self) {
        unsafe { swr_free(&mut self.0) }
    }
}

fn median(mut values: Vec<i64>) -> i64 {
    values.sort_unstable();
    values.get(values.len() / 2).copied().unwrap_or(0)
}

struct Feed {
    id: u32,
    data: VecDeque<Stereo>,
    next: i64,
    arriving: Vec<(i64, Vec<Stereo>)>,
    placed: bool,
    offsets: Vec<i64>,
    stretcher: Stretcher,
    gone: bool,
}

impl Feed {
    fn new(id: u32, next: i64) -> Self {
        Self {
            id,
            data: VecDeque::new(),
            next,
            arriving: Vec::new(),
            placed: false,
            offsets: Vec::new(),
            stretcher: Stretcher::new(),
            gone: false,
        }
    }

    fn unplace(&mut self) {
        self.placed = false;
        self.offsets.clear();
        self.stretcher = Stretcher::new();
    }

    fn hear(&mut self, position: i64, samples: Vec<Stereo>, silent_to: i64) {
        if !self.placed {
            self.arriving.push((position, samples));
            let held: usize = self.arriving.iter().map(|(_, s)| s.len()).sum();
            if held as i64 >= RATE / 8 {
                self.place(silent_to);
            }
            return;
        }
        self.offsets
            .push(position - self.next - self.stretcher.lag());
        let ready = self.stretcher.run(&samples);
        self.append(&ready, silent_to);
        if self.offsets.len() >= 50 {
            // Measure drift against the same statistic that established the initial placement.
            self.offsets.sort_unstable();
            let off = self.offsets[self.offsets.len() / 2];
            self.offsets.clear();
            debug!("sound {} is off by {off} samples", self.id);
            if off.abs() > RATE / 20 {
                self.unplace();
            } else if off.abs() > RATE / 500 {
                self.stretcher.compensate(off.clamp(-48, 48));
            }
        }
    }

    fn place(&mut self, silent_to: i64) {
        let arrived = std::mem::take(&mut self.arriving);
        let mut before = 0;
        let starts = arrived
            .iter()
            .map(|(position, samples)| {
                let start = position - before;
                before += samples.len() as i64;
                start
            })
            .collect::<Vec<_>>();
        debug!("sound {} starts between {starts:?}", self.id);
        let start = median(starts);
        self.pad(start);
        self.placed = true;
        let mut skip = (self.next - start).max(0) as usize;
        for (_, samples) in arrived {
            let from = skip.min(samples.len());
            skip -= from;
            let ready = self.stretcher.run(&samples[from..]);
            self.append(&ready, silent_to);
        }
    }

    fn append(&mut self, samples: &[Stereo], silent_to: i64) {
        for s in samples {
            self.data
                .push_back(if self.next < silent_to { [0.; 2] } else { *s });
            self.next += 1;
        }
    }

    fn pad(&mut self, to: i64) {
        while self.next < to {
            self.data.push_back([0.; 2]);
            self.next += 1;
        }
    }

    fn cut(&mut self, end: i64, silent_to: i64) {
        if !self.arriving.is_empty() {
            self.place(silent_to);
        }
        self.pad(end);
        while self.next > end && self.data.pop_back().is_some() {
            self.next -= 1;
        }
        self.next = end;
        self.unplace();
    }
}

struct Source {
    feeds: Vec<Feed>,
    meter: Arc<Meter>,
    mic: bool,
    gain: f32,
    silent_to: i64,
}

struct Mixer {
    timeline: Arc<Timeline>,
    sources: Vec<Source>,
    out: i64,
    running: bool,
    early: VecDeque<(usize, u32, i64, Vec<Stereo>)>,
    row: Vec<Stereo>,
}

type Give<'a> = &'a mut dyn FnMut(&[Stereo]) -> Result<()>;

impl Mixer {
    fn new(timeline: Arc<Timeline>, sources: Vec<(Arc<Meter>, bool)>) -> Self {
        Self {
            timeline,
            sources: sources
                .into_iter()
                .map(|(meter, mic)| Source {
                    feeds: Vec::new(),
                    gain: meter.volume(),
                    meter,
                    mic,
                    silent_to: i64::MIN,
                })
                .collect(),
            out: 0,
            running: false,
            early: VecDeque::new(),
            row: Vec::new(),
        }
    }

    fn hear(&mut self, source: usize, feed: u32, at: i64, samples: Vec<Stereo>) {
        if !self.running {
            while self.early.front().is_some_and(|e| at - e.2 > 1_000 * MS) {
                self.early.pop_front();
            }
            self.early.push_back((source, feed, at, samples));
            return;
        }
        let position = self.timeline.sample(at);
        let s = &mut self.sources[source];
        let place = match s.feeds.iter().position(|f| f.id == feed) {
            Some(place) => place,
            None => {
                s.feeds.push(Feed::new(feed, self.out));
                s.feeds.len() - 1
            }
        };
        s.feeds[place].hear(position, samples, s.silent_to);
    }

    fn begin(&mut self) {
        self.running = true;
        for (source, feed, at, samples) in std::mem::take(&mut self.early) {
            self.hear(source, feed, at, samples);
        }
    }

    fn gone(&mut self, source: usize, feed: u32) {
        for f in &mut self.sources[source].feeds {
            f.gone |= f.id == feed;
        }
    }

    fn mix(&mut self, now: i64, give: Give) -> Result<()> {
        if !self.running {
            return Ok(());
        }
        let latest = self.timeline.sample(now) - PATIENCE;
        let mut ready = self.timeline.sample(now) - HOLD;
        for f in self
            .sources
            .iter()
            .flat_map(|s| &s.feeds)
            .filter(|f| !f.gone)
        {
            ready = ready.min(f.next.max(latest));
        }
        for f in self.sources.iter_mut().flat_map(|s| &mut s.feeds) {
            if f.next < ready {
                f.pad(ready);
                f.unplace();
            }
        }
        self.give(ready, give)
    }

    fn give(&mut self, ready: i64, give: Give) -> Result<()> {
        let volumes: Vec<f32> = self.sources.iter().map(|s| s.meter.volume()).collect();
        while self.out < ready {
            self.row.clear();
            for (s, volume) in self.sources.iter_mut().zip(&volumes) {
                s.gain += (volume - s.gain) * 0.002;
                let mut sum = [0.; 2];
                for v in s.feeds.iter_mut().filter_map(|f| f.data.pop_front()) {
                    sum[0] += v[0];
                    sum[1] += v[1];
                }
                self.row.push(sum.map(|v| v * s.gain));
            }
            give(&self.row)?;
            self.out += 1;
        }
        for s in &mut self.sources {
            s.feeds.retain(|f| !f.gone || !f.data.is_empty());
        }
        Ok(())
    }

    fn mute(&mut self, mic: bool, on: bool, now: i64) {
        let until = self.timeline.sample(now) + RATE / 50;
        for s in self.sources.iter_mut().filter(|s| s.mic == mic) {
            s.silent_to = if on { i64::MAX } else { until };
            if on {
                s.feeds
                    .iter_mut()
                    .flat_map(|f| &mut f.data)
                    .for_each(|v| *v = [0.; 2]);
            }
        }
    }

    fn reached(&self, end: i64) -> bool {
        let end = self.timeline.sample(end);
        self.sources
            .iter()
            .flat_map(|s| &s.feeds)
            .all(|f| f.gone || f.next >= end)
    }

    fn end(&mut self, end: i64, give: Give) -> Result<()> {
        let end = self.timeline.sample(end).max(self.out);
        for s in &mut self.sources {
            s.feeds.iter_mut().for_each(|f| f.cut(end, s.silent_to));
        }
        self.running = false;
        self.give(end, give)
    }
}

const AHEAD: usize = 240;
const CEILING: f32 = 0.97;

struct Limiter {
    waiting: VecDeque<Stereo>,
    lowest: VecDeque<(usize, f32)>,
    count: usize,
    release: f32,
    recent: VecDeque<f32>,
    sum: f64,
}

impl Limiter {
    fn new() -> Self {
        Self {
            waiting: VecDeque::new(),
            lowest: VecDeque::new(),
            count: 0,
            release: 1.,
            recent: VecDeque::new(),
            sum: 0.,
        }
    }

    fn push(&mut self, s: Stereo) -> Option<Stereo> {
        let peak = s[0].abs().max(s[1].abs());
        let gain = if peak > CEILING { CEILING / peak } else { 1. };
        while self.lowest.back().is_some_and(|(_, g)| *g >= gain) {
            self.lowest.pop_back();
        }
        self.lowest.push_back((self.count, gain));
        self.waiting.push_back(s);
        self.count += 1;
        if self.waiting.len() <= AHEAD {
            return None;
        }
        while self
            .lowest
            .front()
            .is_some_and(|(at, _)| at + AHEAD + 1 < self.count)
        {
            self.lowest.pop_front();
        }
        let wanted = self.lowest.front().map_or(1., |(_, g)| *g);
        self.release = wanted.min(self.release + (1. - self.release) * 0.000_2);
        if self.recent.is_empty() {
            self.recent.extend([self.release; AHEAD + 1]);
            self.sum = self.recent.iter().map(|g| f64::from(*g)).sum();
        } else {
            self.recent.push_back(self.release);
            self.sum += f64::from(self.release);
            self.sum -= self.recent.pop_front().map_or(0., f64::from);
        }
        let gain = (self.sum / (AHEAD + 1) as f64) as f32;
        self.waiting
            .pop_front()
            .map(|s| s.map(|v| (v * gain).clamp(-CEILING, CEILING)))
    }
}

struct Channel {
    index: usize,
    encoder: encoder::audio::Encoder,
    limiter: Limiter,
    waiting: VecDeque<Stereo>,
    block: usize,
    sent: i64,
    out: SyncSender<Write>,
}

impl Channel {
    fn new(
        index: usize,
        title: Option<String>,
        opus: bool,
        out: SyncSender<Write>,
    ) -> Result<Self> {
        let codec = if opus {
            encoder::find_by_name("libopus")
        } else {
            encoder::find(codec::Id::AAC)
        };
        let codec = codec.with_context(|| {
            format!(
                "FFmpeg has no {} encoder",
                if opus { "Opus" } else { "AAC" }
            )
        })?;
        let mut enc = codec::Context::new_with_codec(codec).encoder().audio()?;
        enc.set_rate(RATE as i32);
        enc.set_channel_layout(ChannelLayout::STEREO);
        enc.set_format(Sample::F32(if opus { Type::Packed } else { Type::Planar }));
        enc.set_bit_rate(192_000);
        enc.set_time_base(Rational(1, RATE as i32));
        enc.set_flags(codec::Flags::GLOBAL_HEADER);
        let encoder = enc
            .open_with(Dictionary::new())
            .context("The sound encoder did not open")?;
        let track = Track {
            parameters: Parameters::from(&encoder),
            time_base: Rational(1, RATE as i32),
            title,
            fps: None,
        };
        out.send(Write::Track(index, track))
            .map_err(|_| anyhow!("the file writer stopped"))?;
        Ok(Self {
            index,
            block: encoder.frame_size() as usize,
            encoder,
            limiter: Limiter::new(),
            waiting: VecDeque::new(),
            sent: 0,
            out,
        })
    }

    fn push(&mut self, s: Stereo) -> Result<()> {
        self.waiting.extend(self.limiter.push(s));
        if self.waiting.len() == self.block {
            self.encode()
        } else {
            Ok(())
        }
    }

    fn encode(&mut self) -> Result<()> {
        let count = self.waiting.len();
        let format = self.encoder.format();
        let mut frame = Audio::new(format, count, ChannelLayout::STEREO);
        frame.set_rate(RATE as u32);
        frame.set_pts(Some(self.sent));
        if format.is_planar() {
            for side in 0..2 {
                for (to, from) in frame.plane_mut::<f32>(side).iter_mut().zip(&self.waiting) {
                    *to = from[side];
                }
            }
        } else {
            for (to, from) in frame
                .plane_mut::<(f32, f32)>(0)
                .iter_mut()
                .zip(&self.waiting)
            {
                *to = (from[0], from[1]);
            }
        }
        self.waiting.clear();
        self.sent += count as i64;
        self.encoder.send_frame(&frame)?;
        self.drain()
    }

    fn drain(&mut self) -> Result<()> {
        loop {
            let mut packet = Packet::empty();
            match self.encoder.receive_packet(&mut packet) {
                Ok(()) => self
                    .out
                    .send(Write::Packet(self.index, packet))
                    .map_err(|_| anyhow!("the file writer stopped"))?,
                Err(
                    Error::Eof
                    | Error::Other {
                        errno: libc::EAGAIN,
                    },
                ) => return Ok(()),
                Err(e) => return Err(e.into()),
            }
        }
    }

    fn finish(&mut self) -> Result<()> {
        if self.limiter.count > 0 {
            for _ in 0..AHEAD {
                self.push([0.; 2])?;
            }
        }
        if !self.waiting.is_empty() {
            self.encode()?;
        }
        if self.sent > 0 {
            self.encoder.send_eof()?;
            self.drain()?;
        }
        Ok(())
    }
}

struct Desk(Vec<Channel>);

impl Desk {
    fn give(&mut self, row: &[Stereo]) -> Result<()> {
        let mix = row.iter().fold([0.; 2], |a, s| [a[0] + s[0], a[1] + s[1]]);
        self.0[0].push(mix)?;
        self.0[1..]
            .iter_mut()
            .zip(row)
            .try_for_each(|(channel, s)| channel.push(*s))
    }
}

fn run(mut mixer: Mixer, mut desk: Desk, notes: &Receiver<Note>) -> Result<()> {
    let mut closing: Option<(i64, Sender<()>)> = None;
    loop {
        match notes.recv_timeout(Duration::from_millis(20)) {
            Ok(Note::Heard(source, feed, at, samples)) => mixer.hear(source, feed, at, samples),
            Ok(Note::Gone(source, feed)) => mixer.gone(source, feed),
            Ok(Note::Begin) => mixer.begin(),
            Ok(Note::End(end, done)) => closing = Some((end, done)),
            Ok(Note::Mute(mic, on, done)) => {
                mixer.mute(mic, on, clock::now());
                let _ = done.send(());
            }
            Err(RecvTimeoutError::Timeout) => {}
            Err(RecvTimeoutError::Disconnected) => break,
        }
        let now = clock::now();
        match closing.take() {
            Some((end, done)) if mixer.reached(end) || now > end + PATIENCE * 1000 * MS / RATE => {
                mixer.end(end, &mut |row| desk.give(row))?;
                let _ = done.send(());
            }
            Some(waiting) => closing = Some(waiting),
            None => mixer.mix(now, &mut |row| desk.give(row))?,
        }
    }
    desk.0.iter_mut().try_for_each(Channel::finish)
}

pub struct Sound {
    pub mic: Option<Arc<Meter>>,
    pub sound: Option<Arc<Meter>>,
    notes: Option<Sender<Note>>,
    stop: Arc<AtomicBool>,
    ears: Vec<JoinHandle<()>>,
    opening: Vec<(Receiver<Result<()>>, Listen, bool)>,
}

pub fn tracks(plan: &Plan) -> usize {
    match plan.sounds.len() + usize::from(plan.mic.is_some()) {
        n @ 0..=1 => n,
        n if plan.separate => n + 1,
        _ => 1,
    }
}

fn title(what: &Listen, mic: bool) -> String {
    match what {
        _ if mic => "Microphone".into(),
        Listen::Device(name) if name == "@DEFAULT_MONITOR@" => "System".into(),
        Listen::Device(name) | Listen::App(name) => name.clone(),
    }
}

impl Sound {
    pub fn open(
        plan: &Plan,
        first: usize,
        timeline: Arc<Timeline>,
        out: SyncSender<Write>,
    ) -> Result<(Self, JoinHandle<Result<()>>)> {
        let sound = (!plan.sounds.is_empty()).then(|| Meter::new(plan.sound_volume));
        let mic = plan.mic.as_ref().map(|_| {
            let meter = Meter::new(plan.mic_volume);
            meter.muted.store(plan.mic_standby, Ordering::Release);
            meter
        });
        let mut sources: Vec<(Listen, Arc<Meter>, bool)> = Vec::new();
        for (list, meter, is_mic) in [
            (plan.sounds.as_slice(), &sound, false),
            (plan.mic.as_slice(), &mic, true),
        ] {
            sources.extend(
                list.iter()
                    .filter_map(|l| Some((l.clone(), meter.clone()?, is_mic))),
            );
        }
        let opus = match plan.voice {
            Voice::Auto => plan.container == Container::Webm,
            voice => voice == Voice::Opus,
        };
        let titles: Vec<_> = match tracks(plan) {
            1 => vec![None],
            _ => std::iter::once("Mix".to_string())
                .chain(sources.iter().map(|(what, _, mic)| title(what, *mic)))
                .map(Some)
                .collect(),
        };
        let desk = Desk(
            titles
                .into_iter()
                .enumerate()
                .map(|(i, title)| Channel::new(first + i, title, opus, out.clone()))
                .collect::<Result<_>>()?,
        );
        drop(out);
        let (notes, inbox) = channel();
        let mixer = Mixer::new(
            timeline,
            sources
                .iter()
                .map(|(_, m, mic)| (m.clone(), *mic))
                .collect(),
        );
        let thread = thread::Builder::new()
            .name("sound".into())
            .spawn(move || run(mixer, desk, &inbox))?;
        let stop = Arc::new(AtomicBool::new(false));
        let mut ears = Vec::new();
        let mut opening = Vec::new();
        for (source, (what, meter, mic)) in sources.into_iter().enumerate() {
            let (send, opened) = channel();
            if !(mic && plan.mic_standby) {
                opening.push((opened, what.clone(), mic));
            }
            let ear = Ear {
                title: match &what {
                    _ if mic => "Solar microphone",
                    Listen::App(_) => "Solar application",
                    Listen::Device(_) => "Solar output",
                },
                what,
                source,
                mic,
                notes: notes.clone(),
                meter,
                stop: stop.clone(),
            };
            ears.push(
                thread::Builder::new()
                    .name("listen".into())
                    .spawn(move || ear.run(send))?,
            );
        }
        let sound = Self {
            mic,
            sound,
            notes: Some(notes),
            stop,
            ears,
            opening,
        };
        Ok((sound, thread))
    }

    pub fn opened(&mut self) -> Result<bool> {
        let mut failed = None;
        self.opening
            .retain(|(answer, what, mic)| match answer.try_recv() {
                Ok(Ok(())) => false,
                Ok(Err(e)) => {
                    failed = Some(match what {
                        _ if *mic => "Microphone unavailable".to_string(),
                        Listen::App(_) => format!("{e:#}"),
                        Listen::Device(_) => "Cannot record the computer's sound".into(),
                    });
                    false
                }
                Err(_) => true,
            });
        match failed {
            Some(reason) => bail!(reason),
            None => Ok(self.opening.is_empty()),
        }
    }

    fn note(&self, note: Note) {
        if let Some(notes) = &self.notes {
            let _ = notes.send(note);
        }
    }

    pub fn begin(&self) {
        for meter in [&self.sound, &self.mic].into_iter().flatten() {
            meter.listening();
        }
        self.note(Note::Begin);
    }

    pub fn end(&self, at: i64) -> Receiver<()> {
        let (done, wait) = channel();
        self.note(Note::End(at, done));
        wait
    }

    pub fn mute(&self, mic: bool, on: bool) {
        let Some(meter) = (if mic { &self.mic } else { &self.sound }) else {
            return;
        };
        if !on {
            meter.listening();
        }
        meter.muted.store(on, Ordering::Release);
        let (done, wait) = channel();
        self.note(Note::Mute(mic, on, done));
        let _ = wait.recv_timeout(Duration::from_secs(1));
    }

    pub fn close(&mut self) {
        self.stop.store(true, Ordering::Release);
        self.notes = None;
        for ear in self.ears.drain(..) {
            let _ = ear.join();
        }
    }
}

#[cfg(test)]
mod test {
    use super::*;

    const START: i64 = 5_000 * MS;

    #[test]
    fn waiting_muted_does_not_trigger_a_silence_warning_on_unmute() {
        let meter = Meter::new(1.);
        *meter.heard.lock().unwrap() -= 20_000 * MS;
        meter.listening();
        assert!(meter.silence() >= 20_000 * MS);
        assert!(meter.quiet_for() < 10_000 * MS);
    }

    fn at(sample: i64) -> i64 {
        START + sample * 1000 * MS / RATE
    }

    fn mixer(sources: &[bool]) -> Mixer {
        let timeline = Arc::new(Timeline::default());
        timeline.begin(START);
        let mut m = Mixer::new(
            timeline,
            sources.iter().map(|mic| (Meter::new(1.), *mic)).collect(),
        );
        m.begin();
        m
    }

    fn tone(from: i64, count: i64) -> Vec<Stereo> {
        (from..from + count)
            .map(|i| [(i as f32 * 0.05).sin() * 0.5; 2])
            .collect()
    }

    fn mix(m: &mut Mixer, now: i64, into: &mut Vec<Vec<Stereo>>) {
        m.mix(now, &mut |row| {
            into.push(row.to_vec());
            Ok(())
        })
        .unwrap();
    }

    fn end(m: &mut Mixer, now: i64, into: &mut Vec<Vec<Stereo>>) {
        m.timeline.end(now);
        m.end(now, &mut |row| {
            into.push(row.to_vec());
            Ok(())
        })
        .unwrap();
        m.timeline.close();
    }

    #[test]
    fn jittery_sound_lands_where_it_was_heard() {
        let mut m = mixer(&[false]);
        let mut out = Vec::new();
        for i in 0..200i64 {
            let from = 4_800 + i * 960;
            let wobble = [0, 3, -2, 5, -4][i as usize % 5] * MS;
            m.hear(0, 0, at(from) + wobble, tone(from, 960));
            mix(&mut m, at(from + 960), &mut out);
        }
        assert!(out[..4_700].iter().all(|s| s[0] == [0.; 2]));
        for i in (5_000..180_000).step_by(997) {
            let wanted = (i as f32 * 0.05).sin() * 0.5;
            assert!(
                (out[i][0][0] - wanted).abs() < 0.02,
                "{i}: {} {wanted}",
                out[i][0][0]
            );
        }
    }

    #[test]
    fn a_fast_sound_card_is_followed() {
        let mut m = mixer(&[false]);
        let mut out = Vec::new();
        let count = 48_024;
        for i in 0..60 * 50i64 {
            let samples = vec![[0.25; 2]; ((i + 1) * count / 50 - i * count / 50) as usize];
            m.hear(0, 0, START + i * 20 * MS, samples);
            mix(&mut m, START + (i + 1) * 20 * MS, &mut out);
        }
        let end = m.timeline.sample(START + 60_000 * MS);
        let next = m.sources[0].feeds[0].next;
        assert!((next - end).abs() < 240, "{next} {end}");
    }

    #[test]
    fn a_quiet_source_does_not_hold_up_the_others() {
        let mut m = mixer(&[false, true]);
        let mut out = Vec::new();
        for i in 0..100i64 {
            m.hear(0, 0, at(i * 960), tone(i * 960, 960));
            if !(20..70).contains(&i) {
                m.hear(1, 1, at(i * 960), tone(i * 960, 960));
            }
            mix(&mut m, at((i + 1) * 960), &mut out);
        }
        end(&mut m, at(96_000), &mut out);
        assert_eq!(out.len(), 96_000);
        for i in [10_000, 95_000] {
            assert!((out[i][1][0] - (i as f32 * 0.05).sin() * 0.5).abs() < 0.02);
        }
        assert_eq!(out[45_000][1], [0.; 2]);
    }

    #[test]
    fn two_streams_of_one_program_are_added() {
        let mut m = mixer(&[false]);
        let mut out = Vec::new();
        for i in 0..100i64 {
            m.hear(0, 0, at(i * 960), vec![[0.25; 2]; 960]);
            if i == 50 {
                m.gone(0, 1);
            }
            if (20..50).contains(&i) {
                m.hear(0, 1, at(i * 960), vec![[0.5; 2]; 960]);
            }
            mix(&mut m, at((i + 1) * 960), &mut out);
        }
        assert!((out[10_000][0][0] - 0.25).abs() < 0.01);
        assert!(
            (out[21_000][0][0] - 0.75).abs() < 0.01,
            "{:?}",
            out[21_000][0]
        );
        assert!((out[60_000][0][0] - 0.25).abs() < 0.01);
        assert_eq!(m.sources[0].feeds.len(), 1);
    }

    #[test]
    fn muting_reaches_back_and_unmuting_does_not() {
        let mut m = mixer(&[true]);
        let mut out = Vec::new();
        for i in 0..10i64 {
            m.hear(0, 0, at(i * 960), vec![[0.5; 2]; 960]);
        }
        m.mute(true, true, at(9_600));
        for i in 10..20i64 {
            m.hear(0, 0, at(i * 960), vec![[0.5; 2]; 960]);
        }
        m.mute(true, false, at(19_200 + 960));
        for i in 20..40i64 {
            m.hear(0, 0, at(i * 960), vec![[0.5; 2]; 960]);
        }
        mix(&mut m, at(48_000), &mut out);
        assert!(out[..19_200 + 1_920].iter().all(|s| s[0] == [0.; 2]));
        assert!(out[23_000..38_000].iter().all(|s| s[0][0] > 0.49));
    }

    #[test]
    fn stretches_follow_each_other() {
        let mut m = mixer(&[false]);
        let mut out = Vec::new();
        for i in 0..50i64 {
            m.hear(0, 0, at(i * 960), vec![[0.5; 2]; 960]);
        }
        end(&mut m, at(40_000), &mut out);
        let again = START + 90_000 * MS;
        m.hear(0, 0, again - 100 * MS, vec![[0.9; 2]; 960]);
        m.timeline.begin(again);
        m.begin();
        for i in 0..50i64 {
            m.hear(0, 0, again + i * 20 * MS, vec![[0.2; 2]; 960]);
        }
        end(&mut m, again + 1_000 * MS, &mut out);
        assert!((out.len() as i64 - 88_000).abs() <= 1);
        assert!((out[39_900][0][0] - 0.5).abs() < 0.01 && (out[60_000][0][0] - 0.2).abs() < 0.01);
        assert!(out.iter().all(|s| s[0][0] < 0.6));
    }

    #[test]
    fn the_mix_never_clips() {
        let mut l = Limiter::new();
        let input: Vec<Stereo> = (0..48_000)
            .map(|i| {
                let loud = if (10_000..20_000).contains(&i) {
                    1.8
                } else {
                    0.4
                };
                [(i as f32 * 0.03).sin() * loud; 2]
            })
            .collect();
        let quiet = std::iter::repeat_n([0.; 2], AHEAD);
        let out: Vec<_> = input
            .iter()
            .copied()
            .chain(quiet)
            .filter_map(|s| l.push(s))
            .collect();
        assert_eq!(out.len(), input.len());
        assert!(out.iter().all(|s| s[0].abs() <= CEILING));
        assert!((out[5_000][0] - input[5_000][0]).abs() < 1e-4);
        assert!(out[12_000..18_000].iter().any(|s| s[0].abs() > 0.9));
    }
}
