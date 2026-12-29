use std::{
    collections::VecDeque,
    fs::{self, File, OpenOptions},
    io::{self, BufWriter, Seek, SeekFrom},
    os::unix::fs::{FileExt, OpenOptionsExt},
    path::{Path, PathBuf},
    sync::{
        Arc,
        atomic::{AtomicU64, Ordering},
        mpsc::{Receiver, Sender, SyncSender, sync_channel},
    },
    thread::{self, JoinHandle},
    time::{Duration, Instant},
};

use anyhow::{Context, Result, anyhow, ensure};
use ffmpeg_next::{
    Dictionary, Error, Packet, Rational,
    codec::{self, Parameters},
    ffi::*,
    format::{self, context::StreamIo},
};

use crate::{device::check, options::Container};

pub const MICROSECONDS: Rational = Rational(1, 1_000_000);

#[derive(Clone)]
pub struct Track {
    pub parameters: Parameters,
    pub time_base: Rational,
    pub title: Option<String>,
    pub fps: Option<u32>,
}

unsafe impl Send for Track {}

pub enum Write {
    Track(usize, Track),
    Packet(usize, Packet),
    Save(PathBuf, Option<u32>, Sender<Result<()>>),
    Start(PathBuf, File),
    Stop(i64, Sender<Result<()>>),
}

struct Shelf {
    file: BufWriter<File>,
    at: u64,
    size: Arc<AtomicU64>,
}

impl io::Write for Shelf {
    fn write(&mut self, data: &[u8]) -> io::Result<usize> {
        let count = self.file.write(data)?;
        self.at += count as u64;
        self.size.fetch_max(self.at, Ordering::AcqRel);
        Ok(count)
    }
    fn flush(&mut self) -> io::Result<()> {
        self.file.flush()
    }
}

impl Seek for Shelf {
    fn seek(&mut self, to: SeekFrom) -> io::Result<u64> {
        self.at = self.file.seek(to)?;
        Ok(self.at)
    }
}

pub fn create(path: &Path) -> Result<File> {
    if let Some(folder) = path.parent() {
        fs::create_dir_all(folder)
            .with_context(|| format!("Cannot create {}", folder.display()))?;
    }
    OpenOptions::new()
        .read(true)
        .write(true)
        .create_new(true)
        .mode(0o600)
        .open(path)
        .with_context(|| format!("Cannot write {}", path.display()))
}

struct Reel {
    out: format::context::Output,
    bases: Vec<Rational>,
}

const fn tag(name: [u8; 4]) -> u32 {
    u32::from_le_bytes(name)
}

impl Reel {
    fn new(
        file: File,
        tracks: &[Track],
        container: Container,
        size: Arc<AtomicU64>,
    ) -> Result<Self> {
        let shelf = Shelf {
            file: BufWriter::new(file),
            at: 0,
            size,
        };
        let io = StreamIo::from_write_seek_with_capacity(shelf, 1 << 18)?;
        let apple = matches!(container, Container::Mp4 | Container::Mov | Container::M4a);
        let muxer = match container {
            Container::Mp4 => "mp4",
            Container::Mov => "mov",
            Container::M4a => "ipod",
            Container::Webm => "webm",
            Container::Mkv | Container::Mka => "matroska",
        };
        let mut out = format::output_to_stream(io, None, Some(muxer))?;
        for (i, track) in tracks.iter().enumerate() {
            let mut stream = out.add_stream(ffmpeg_next::encoder::find(codec::Id::None))?;
            stream.set_parameters(track.parameters.clone());
            stream.set_time_base(track.time_base);
            if let Some(fps) = track.fps {
                stream.set_avg_frame_rate(Rational(fps as i32, 1));
            }
            let mut notes = Dictionary::new();
            if let Some(title) = &track.title {
                notes.set(if apple { "handler_name" } else { "title" }, title);
            }
            stream.set_metadata(notes);
            unsafe {
                let s = &mut *stream.as_mut_ptr();
                let hevc = (*s.codecpar).codec_id == AVCodecID::AV_CODEC_ID_HEVC;
                // Apple's players only know HEVC by this name
                (*s.codecpar).codec_tag = if apple && hevc { tag(*b"hvc1") } else { 0 };
                let first_sound =
                    track.fps.is_none() && tracks[..i].iter().all(|earlier| earlier.fps.is_some());
                if track.fps.is_some() || first_sound {
                    s.disposition = AV_DISPOSITION_DEFAULT;
                }
            }
        }
        let mut options = Dictionary::new();
        if apple {
            let flags = if cfg!(ffmpeg_7_1) {
                // With delay_moov, FFmpeg 8.0.1 adds samples to the first chunk
                // again at close, so the index points into the next fragment header.
                "hybrid_fragmented"
            } else {
                "frag_keyframe+delay_moov"
            };
            options.set("movflags", flags);
            options.set("frag_duration", "500000");
        } else {
            options.set("cluster_time_limit", "500");
        }
        options.set("flush_packets", "1");
        out.write_header_with(options)?;
        let bases = out.streams().map(|s| s.time_base()).collect();
        Ok(Self { out, bases })
    }

    fn write(&mut self, track: usize, base: Rational, mut packet: Packet) -> Result<(), Error> {
        packet.set_stream(track);
        packet.rescale_ts(base, self.bases[track]);
        packet.write_interleaved(&mut self.out)
    }

    fn finish(mut self) -> Result<(), Error> {
        self.out.write_trailer()?;
        let io = unsafe { (*self.out.as_mut_ptr()).pb };
        unsafe {
            avio_flush(io);
            check((*io).error)
        }
    }
}

struct Syncer {
    wake: Option<SyncSender<()>>,
    thread: Option<JoinHandle<io::Result<()>>>,
    due: Instant,
}

fn settle(file: &File, path: &Path) -> io::Result<()> {
    file.sync_data()?;
    let folder = File::open(path.parent().unwrap_or(Path::new("/")))?;
    match folder.sync_all() {
        Err(e) if !matches!(e.raw_os_error(), Some(libc::EINVAL | libc::EOPNOTSUPP)) => Err(e),
        _ => Ok(()),
    }
}

impl Syncer {
    fn new(file: File, path: PathBuf) -> Self {
        let (wake, asked) = sync_channel::<()>(1);
        let thread = thread::spawn(move || {
            let mut result = Ok(());
            for () in asked {
                result = settle(&file, &path);
                if result.is_err() {
                    break;
                }
            }
            result
        });
        Self {
            wake: Some(wake),
            thread: Some(thread),
            due: Instant::now() + Duration::from_secs(1),
        }
    }

    fn tick(&mut self) -> Result<()> {
        if Instant::now() < self.due {
            return Ok(());
        }
        self.due = Instant::now() + Duration::from_secs(1);
        if self.thread.as_ref().is_some_and(JoinHandle::is_finished) {
            return self.close();
        }
        if let Some(wake) = &self.wake {
            let _ = wake.try_send(());
        }
        Ok(())
    }

    fn close(&mut self) -> Result<()> {
        self.wake = None;
        match self.thread.take().map(JoinHandle::join) {
            Some(Ok(result)) => result.context("The disk did not accept the recording"),
            Some(Err(_)) => Err(anyhow!("The disk writer crashed")),
            None => Ok(()),
        }
    }
}

struct Take {
    reel: Reel,
    syncer: Syncer,
    from: Option<i64>,
    ending: Option<(i64, Instant, Sender<Result<()>>)>,
    reached: Vec<i64>,
}

fn micros(value: i64, base: Rational) -> i64 {
    unsafe { av_rescale_q(value, base.into(), MICROSECONDS.into()) }
}

impl Take {
    fn new(path: PathBuf, file: File, desk: &Desk, from: Option<i64>) -> Result<Self> {
        desk.size.store(0, Ordering::Release);
        let syncer = Syncer::new(file.try_clone()?, path);
        let reel = Reel::new(file, &desk.tracks, desk.container, desk.size.clone())?;
        Ok(Self {
            reel,
            syncer,
            from,
            ending: None,
            reached: vec![0; desk.tracks.len()],
        })
    }

    fn put(&mut self, tracks: &[Track], index: usize, mut packet: Packet) -> Result<()> {
        let base = tracks[index].time_base;
        let at = micros(packet.pts().unwrap_or(0), base);
        self.reached[index] = at;
        let from = match self.from {
            Some(from) => from,
            None if tracks[index].fps.is_none() && tracks.iter().any(|t| t.fps.is_some()) => {
                return Ok(());
            }
            None if !packet.is_key() => return Ok(()),
            None => *self.from.insert(at),
        };
        if self.ending.as_ref().is_some_and(|(end, ..)| at >= *end) || (from > 0 && at < from) {
            return Ok(());
        }
        let shift = unsafe { av_rescale_q(from, MICROSECONDS.into(), base.into()) };
        packet.set_pts(packet.pts().map(|t| t - shift));
        packet.set_dts(packet.dts().map(|t| t - shift));
        self.reel
            .write(index, base, packet)
            .map_err(|e| anyhow!("The recording could not be written: {e}"))?;
        self.syncer.tick()
    }

    fn done(&self) -> bool {
        self.ending.as_ref().is_some_and(|(end, asked, _)| {
            self.reached.iter().all(|at| at >= end) || asked.elapsed() > Duration::from_secs(1)
        })
    }

    fn finish(self) -> Result<()> {
        let Self {
            reel, mut syncer, ..
        } = self;
        reel.finish()
            .context("The recording could not be finished")?;
        if let Some(wake) = &syncer.wake {
            let _ = wake.send(());
        }
        syncer.close()
    }
}

struct Block {
    file: Arc<File>,
    offset: u64,
    length: usize,
}

struct Spool {
    folder: PathBuf,
    current: Option<Arc<File>>,
    offset: u64,
    rotate: i64,
}

impl Spool {
    fn new(folder: PathBuf) -> Self {
        Self {
            folder,
            current: None,
            offset: 0,
            rotate: 0,
        }
    }

    fn segment(&self) -> Result<File> {
        let anonymous = OpenOptions::new()
            .read(true)
            .write(true)
            .mode(0o600)
            .custom_flags(libc::O_TMPFILE)
            .open(&self.folder);
        if let Ok(file) = anonymous {
            return Ok(file);
        }
        let name = format!(
            ".solar-replay-{}-{}",
            std::process::id(),
            crate::clock::now()
        );
        let path = self.folder.join(name);
        let file = create(&path)?;
        fs::remove_file(path)?;
        Ok(file)
    }

    fn store(&mut self, at: i64, data: &[u8]) -> Result<Block> {
        if self.current.is_none() || at >= self.rotate {
            self.current = Some(Arc::new(self.segment()?));
            self.offset = 0;
            self.rotate = at + 15_000_000;
        }
        let file = self
            .current
            .as_ref()
            .context("Replay storage unavailable")?
            .clone();
        let offset = self.offset;
        file.write_all_at(data, offset)?;
        self.offset += data.len() as u64;
        Ok(Block {
            file,
            offset,
            length: data.len(),
        })
    }
}

struct Kept {
    at: i64,
    packet: Packet,
    block: Option<Block>,
}

impl Kept {
    fn props(from: &Packet, to: &mut Packet) -> Result<()> {
        use ffmpeg_next::packet::{Mut, Ref};
        check(unsafe { av_packet_copy_props(to.as_mut_ptr(), from.as_ptr()) })?;
        Ok(())
    }

    fn new(at: i64, packet: Packet, spool: Option<&mut Spool>) -> Result<Self> {
        if let (Some(spool), Some(data)) = (spool, packet.data()) {
            let block = spool.store(at, data)?;
            let mut properties = Packet::empty();
            Self::props(&packet, &mut properties)?;
            Ok(Self {
                at,
                packet: properties,
                block: Some(block),
            })
        } else {
            Ok(Self {
                at,
                packet,
                block: None,
            })
        }
    }

    fn read(&self) -> Result<Packet> {
        let Some(block) = &self.block else {
            return Ok(share(&self.packet));
        };
        let mut packet = Packet::new(block.length);
        block.file.read_exact_at(
            packet.data_mut().context("Cannot allocate replay packet")?,
            block.offset,
        )?;
        Self::props(&self.packet, &mut packet)?;
        Ok(packet)
    }
}

type Snapshot = Vec<(usize, i64, Arc<Kept>)>;

fn share(packet: &Packet) -> Packet {
    let mut other = Packet::empty();
    use ffmpeg_next::packet::{Mut, Ref};
    unsafe { av_packet_ref(other.as_mut_ptr(), packet.as_ptr()) };
    other
}

struct Ring {
    seconds: u32,
    lanes: Vec<VecDeque<Arc<Kept>>>,
    keyframes: VecDeque<i64>,
    spool: Option<Spool>,
    video: Option<usize>,
    checked: Instant,
}

/// Free memory and all of it, in kilobytes.
fn memory() -> Option<(u64, u64)> {
    let text = fs::read_to_string("/proc/meminfo").ok()?;
    let field = |name: &str| {
        text.lines()
            .find_map(|l| l.strip_prefix(name))
            .and_then(|l| l.split_whitespace().next()?.parse().ok())
    };
    Some((field("MemAvailable:")?, field("MemTotal:")?))
}

impl Ring {
    fn new(seconds: u32, tracks: &[Track], folder: Option<PathBuf>) -> Self {
        Self {
            seconds,
            keyframes: VecDeque::new(),
            spool: folder.map(Spool::new),
            lanes: tracks.iter().map(|_| VecDeque::new()).collect(),
            video: tracks.iter().position(|t| t.fps.is_some()),
            checked: Instant::now(),
        }
    }

    fn push(&mut self, track: usize, base: Rational, packet: Packet) -> Result<()> {
        let at = micros(packet.pts().unwrap_or(0), base);
        if self.video == Some(track) && packet.is_key() {
            self.keyframes.push_back(at);
        }
        let kept = Kept::new(at, packet, self.spool.as_mut())?;
        self.lanes[track].push_back(Arc::new(kept));
        self.trim(at - i64::from(self.seconds) * 1_000_000);
        if self.spool.is_none() && self.checked.elapsed() > Duration::from_secs(1) {
            self.checked = Instant::now();
            if memory().is_some_and(|(free, all)| free < (all / 20).max(262_144)) {
                let next = self
                    .keyframes
                    .get(1)
                    .copied()
                    .or_else(|| self.lanes[0].front().map(|k| k.at + 1_000_000));
                if let Some(next) = next {
                    self.trim(next);
                }
            }
        }
        Ok(())
    }

    fn trim(&mut self, oldest: i64) {
        let mut from = oldest;
        if self.video.is_some() {
            if self.keyframes.front().is_none_or(|first| *first > oldest) {
                return;
            }
            while self.keyframes.get(1).is_some_and(|at| *at <= oldest) {
                self.keyframes.pop_front();
            }
            from = self.keyframes[0];
        }
        for lane in &mut self.lanes {
            while lane.front().is_some_and(|k| k.at < from) {
                lane.pop_front();
            }
        }
    }

    fn copy(&self, seconds: Option<u32>) -> Snapshot {
        let newest = self
            .lanes
            .iter()
            .filter_map(|l| l.back())
            .map(|k| k.at)
            .max()
            .unwrap_or(0);
        let wanted = seconds.map_or(i64::MIN, |s| newest - i64::from(s) * 1_000_000);
        let start = match self.video {
            Some(_) => self
                .keyframes
                .iter()
                .rev()
                .find(|at| **at <= wanted)
                .or_else(|| self.keyframes.front())
                .copied(),
            None => self
                .lanes
                .iter()
                .filter_map(|l| l.front())
                .map(|k| k.at.max(wanted))
                .min(),
        };
        let Some(start) = start else {
            return vec![];
        };
        let mut all: Vec<_> = self
            .lanes
            .iter()
            .enumerate()
            .flat_map(|(i, lane)| lane.iter().map(move |k| (i, k)))
            .filter(|(_, k)| k.at >= start)
            .map(|(i, k)| (i, k.at - start, k.clone()))
            .collect();
        all.sort_by_key(|(_, at, _)| *at);
        all
    }
}

fn save(path: &Path, tracks: &[Track], container: Container, packets: Snapshot) -> Result<()> {
    ensure!(!packets.is_empty(), "There is nothing to save yet");
    let file = create(path)?;
    let saved = (|| {
        let mut reel = Reel::new(file.try_clone()?, tracks, container, Arc::default())?;
        for (track, at, kept) in packets {
            let mut packet = kept.read()?;
            packet.set_pts(Some(at));
            packet.set_dts(Some(at));
            packet.set_duration(micros(packet.duration(), tracks[track].time_base));
            reel.write(track, MICROSECONDS, packet)?;
        }
        reel.finish()?;
        settle(&file, path)?;
        Ok(())
    })();
    if saved.is_err() {
        let _ = fs::remove_file(path);
    }
    saved
}

pub enum Keep {
    File(PathBuf, File),
    Recent(u32, Option<PathBuf>),
}

struct Desk {
    tracks: Vec<Track>,
    container: Container,
    size: Arc<AtomicU64>,
    take: Option<Take>,
    ring: Option<Ring>,
}

impl Desk {
    fn put(&mut self, index: usize, packet: Packet) -> Result<()> {
        if let Some(take) = &mut self.take {
            take.put(&self.tracks, index, share(&packet))?;
            if take.done()
                && let Some(mut take) = self.take.take()
            {
                let reply = take.ending.take();
                let result = take.finish();
                if let Some((_, _, reply)) = reply {
                    let _ = reply.send(result);
                }
            }
        }
        if let Some(ring) = &mut self.ring {
            ring.push(index, self.tracks[index].time_base, packet)?;
        }
        Ok(())
    }

    fn handle(&mut self, message: Write) -> Result<()> {
        match message {
            Write::Track(..) => {}
            Write::Packet(index, packet) => self.put(index, packet)?,
            Write::Save(path, seconds, reply) => {
                let packets = self
                    .ring
                    .as_ref()
                    .map(|r| r.copy(seconds))
                    .unwrap_or_default();
                let (tracks, container) = (self.tracks.clone(), self.container);
                thread::spawn(move || {
                    let _ = reply.send(save(&path, &tracks, container, packets));
                });
            }
            Write::Start(path, file) => self.take = Some(Take::new(path, file, self, None)?),
            Write::Stop(end, reply) => match &mut self.take {
                Some(take) => take.ending = Some((end, Instant::now(), reply)),
                None => {
                    let _ = reply.send(Err(anyhow!("No recording is running")));
                }
            },
        }
        Ok(())
    }
}

pub fn run(
    inbox: &Receiver<Write>,
    expected: usize,
    keep: Keep,
    container: Container,
    size: Arc<AtomicU64>,
) -> Result<()> {
    let mut waiting: Vec<Option<Track>> = (0..expected).map(|_| None).collect();
    let mut early = Vec::new();
    while waiting.iter().any(Option::is_none) {
        match inbox.recv() {
            Ok(Write::Track(index, track)) => waiting[index] = Some(track),
            Ok(other) => early.push(other),
            Err(_) => return Ok(()),
        }
    }
    let mut desk = Desk {
        tracks: waiting.into_iter().flatten().collect(),
        container,
        size,
        take: None,
        ring: None,
    };
    match keep {
        Keep::File(path, file) => desk.take = Some(Take::new(path, file, &desk, Some(0))?),
        Keep::Recent(seconds, folder) => desk.ring = Some(Ring::new(seconds, &desk.tracks, folder)),
    }
    for message in early.into_iter().chain(inbox) {
        desk.handle(message)?;
    }
    if let Some(mut take) = desk.take {
        let ending = take.ending.take();
        let result = take.finish();
        if let Some((_, _, reply)) = ending {
            let _ = reply.send(result);
        } else {
            result?;
        }
    }
    Ok(())
}

pub fn cut(path: &Path, container: Container, end: i64) -> Result<()> {
    let name = path.file_name().context("no file name")?.to_string_lossy();
    let part = path.with_file_name(format!(".{name}.cut-{}", std::process::id()));
    let file = create(&part)?;
    let made = (|| {
        let mut input = format::input(path)?;
        let tracks: Vec<_> = input
            .streams()
            .map(|s| {
                let video = s.parameters().medium() == ffmpeg_next::media::Type::Video;
                let metadata = s.metadata();
                Track {
                    parameters: s.parameters(),
                    time_base: s.time_base(),
                    title: metadata
                        .get("title")
                        .or(metadata.get("handler_name"))
                        .map(Into::into),
                    fps: video.then(|| {
                        let r = s.avg_frame_rate();
                        (f64::from(r.0) / f64::from(r.1.max(1))).round().max(1.) as u32
                    }),
                }
            })
            .collect();
        let mut reel = Reel::new(file.try_clone()?, &tracks, container, Arc::default())?;
        loop {
            let mut packet = Packet::empty();
            match packet.read(&mut input) {
                Ok(()) => {}
                Err(Error::Eof) => break,
                Err(e) => return Err(e.into()),
            }
            let index = packet.stream();
            if micros(packet.pts().unwrap_or(0), tracks[index].time_base) < end {
                reel.write(index, tracks[index].time_base, packet)?;
            }
        }
        reel.finish()?;
        file.sync_data()?;
        fs::rename(&part, path)?;
        settle(&file, path)?;
        Ok(())
    })();
    if made.is_err() {
        let _ = fs::remove_file(&part);
    }
    made
}

#[cfg(test)]
mod test {
    use super::*;

    fn packet(at: i64, key: bool) -> Packet {
        let mut p = Packet::copy(&[0; 8]);
        p.set_pts(Some(at));
        if key {
            p.set_flags(ffmpeg_next::packet::Flags::KEY);
        }
        p
    }

    #[test]
    fn an_older_disk_replay_survives_the_ring_advancing() {
        let mut spool = Spool::new(std::env::temp_dir());
        let mut p = packet(100, true);
        p.data_mut().unwrap()[2] = 37;
        let kept = Kept::new(100, p, Some(&mut spool)).unwrap();
        assert_eq!(kept.packet.size(), 0);
        let _ = spool.store(30_000_000, &[0; 8]).unwrap();
        drop(spool);
        let read = kept.read().unwrap();
        assert!(read.is_key());
        assert_eq!(read.pts(), Some(100));
        assert_eq!(read.data().unwrap()[2], 37);
    }

    #[test]
    fn the_ring_starts_on_a_whole_picture() {
        let mut ring = Ring {
            seconds: 2,
            keyframes: VecDeque::new(),
            spool: None,
            lanes: vec![VecDeque::new(), VecDeque::new()],
            video: Some(0),
            checked: Instant::now(),
        };
        for i in 0..100 {
            let at = i * 100_000;
            ring.push(0, MICROSECONDS, packet(at, i % 10 == 0)).unwrap();
            ring.push(1, MICROSECONDS, packet(at + 50_000, true))
                .unwrap();
        }
        let first = ring.lanes[0].front().unwrap();
        assert!(first.packet.is_key());
        assert_eq!(first.at, 7_000_000);
        let all = ring.copy(None);
        assert_eq!((all[0].0, all[0].1), (0, 0));
        assert!(all.iter().all(|(_, at, _)| *at >= 0));
        assert_eq!(all.last().unwrap().1, 2_950_000);
        assert_eq!(ring.copy(Some(1)).last().unwrap().1, 1_950_000);
        assert_eq!(ring.copy(Some(60)).last().unwrap().1, 2_950_000);
    }
}
