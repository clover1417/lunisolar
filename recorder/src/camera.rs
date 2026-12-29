use std::{
    fs::{self, File, OpenOptions},
    io::{BufWriter, Write},
    os::{fd::AsRawFd, unix::fs::OpenOptionsExt},
    path::PathBuf,
    sync::atomic::{AtomicBool, Ordering},
    thread,
    time::Duration,
};

use anyhow::{Context, Result, anyhow};
use ffmpeg_next::{
    filter::{self, Graph},
    format::Pixel,
    frame::Video,
    software::scaling,
};
use log::{info, warn};
use wayland_client::protocol::wl_output::Transform;

use crate::{
    clock::{self, MS},
    grab::Grabber,
    options::Lens,
    pipeline::Look,
    shape::Rect,
    studio::Studio,
};

const CAPABILITY: libc::Ioctl = 0x8068_5600u32 as _;
const FORMATS: libc::Ioctl = 0xC040_5602u32 as _;
const SIZES: libc::Ioctl = 0xC02C_564Au32 as _;
const RATES: libc::Ioctl = 0xC034_564Bu32 as _;
const CAPTURE: u32 = 1;
const DEVICE_CAPS: u32 = 1 << 31;

fn ask<const N: usize>(file: &File, question: libc::Ioctl, words: &mut [u32; N]) -> bool {
    loop {
        let answer = unsafe { libc::ioctl(file.as_raw_fd(), question, words.as_mut_ptr()) };
        if answer == 0 {
            return true;
        }
        if std::io::Error::last_os_error().raw_os_error() != Some(libc::EINTR) {
            return false;
        }
    }
}

fn open(path: &str) -> Option<File> {
    OpenOptions::new()
        .read(true)
        .write(true)
        .custom_flags(libc::O_NONBLOCK)
        .open(path)
        .ok()
}

fn text(words: &[u32]) -> String {
    let bytes: Vec<u8> = words
        .iter()
        .flat_map(|w| w.to_ne_bytes())
        .take_while(|b| *b != 0)
        .collect();
    String::from_utf8_lossy(&bytes).into_owned()
}

pub fn list() -> Vec<(String, String)> {
    let mut paths: Vec<_> = fs::read_dir("/dev")
        .into_iter()
        .flatten()
        .flatten()
        .filter_map(|e| e.file_name().into_string().ok())
        .filter_map(|n| {
            Some((
                n.strip_prefix("video")?.parse::<u32>().ok()?,
                format!("/dev/{n}"),
            ))
        })
        .collect();
    paths.sort();
    paths
        .into_iter()
        .filter_map(|(_, path)| {
            let mut about = [0u32; 26];
            let file = open(&path)?;
            if !ask(&file, CAPABILITY, &mut about) {
                return None;
            }
            let flags = if about[21] & DEVICE_CAPS != 0 {
                about[22]
            } else {
                about[21]
            };
            (flags & CAPTURE != 0).then(|| (path, text(&about[4..12])))
        })
        .collect()
}

#[derive(Clone, Copy, Debug, PartialEq)]
struct Mode {
    format: &'static str,
    size: (i32, i32),
    rate: i32,
}

fn modes(file: &File) -> Vec<Mode> {
    let mut all = Vec::new();
    for i in 0.. {
        let mut format = [0u32; 16];
        (format[0], format[1]) = (i, CAPTURE);
        if !ask(file, FORMATS, &mut format) {
            break;
        }
        let code = format[11];
        let name = match &code.to_le_bytes() {
            b"MJPG" => "mjpeg",
            b"YUYV" => "yuyv422",
            b"NV12" => "nv12",
            _ => continue,
        };
        for j in 0.. {
            let mut size = [0u32; 11];
            (size[0], size[1]) = (j, code);
            if !ask(file, SIZES, &mut size) {
                break;
            }
            const FIXED: u32 = 1;
            if size[2] != FIXED {
                continue;
            }
            for k in 0.. {
                let mut rate = [0u32; 13];
                (rate[0], rate[1], rate[2], rate[3]) = (k, code, size[3], size[4]);
                if !ask(file, RATES, &mut rate) {
                    break;
                }
                if rate[4] == FIXED && rate[5] > 0 {
                    all.push(Mode {
                        format: name,
                        size: (size[3] as i32, size[4] as i32),
                        rate: (f64::from(rate[6]) / f64::from(rate[5])).round() as i32,
                    });
                }
            }
        }
    }
    all
}

fn best(modes: &[Mode], fps: i32, corner: bool) -> Option<Mode> {
    let (w, h) = if corner { (1280, 720) } else { (1920, 1080) };
    modes
        .iter()
        .copied()
        .filter(|m| m.size.0 <= w && m.size.1 <= h)
        .max_by_key(|m| {
            i64::from(m.rate.min(fps)) * 10_000_000 + i64::from(m.size.0 * m.size.1)
                - i64::from((m.rate - fps).abs())
        })
}

struct Mirror {
    graph: Graph,
    from: (Pixel, u32, u32),
    size: (i32, i32),
    mask: Vec<u8>,
}

impl Mirror {
    fn new(picture: &Video, lens: &Lens, corner: bool, fixed: Option<(i32, i32)>) -> Result<Self> {
        let (w, h) = (picture.width(), picture.height());
        let format = picture.format();
        let mut graph = Graph::new();
        let named = format.descriptor().map_or("none", |d| d.name());
        let source = format!("video_size={w}x{h}:pix_fmt={named}:time_base=1/1000000");
        graph.add(
            &filter::find("buffer").context("FFmpeg has no buffer filter")?,
            "in",
            &source,
        )?;
        graph.add(
            &filter::find("buffersink").context("FFmpeg has no buffersink filter")?,
            "out",
            "",
        )?;
        let round = corner && lens.round;
        let (cw, ch) = if round {
            (w.min(h) / 2 * 2, w.min(h) / 2 * 2)
        } else {
            (w / 2 * 2, h / 2 * 2)
        };
        let size = fixed.unwrap_or((cw as i32, ch as i32));
        let flip = if lens.mirror { "hflip," } else { "" };
        let text = format!(
            "crop={cw}:{ch},{flip}scale=w={}:h={}:flags=bicubic,format={}",
            size.0,
            size.1,
            if corner { "bgra" } else { "bgr0" }
        );
        graph.output("in", 0)?.input("out", 0)?.parse(&text)?;
        graph.validate()?;
        Ok(Self {
            graph,
            from: (format, w, h),
            size,
            mask: if corner { mask(size, round) } else { vec![] },
        })
    }

    fn show(&mut self, picture: &Video) -> Result<Video> {
        let gone = || anyhow!("no camera filter");
        self.graph
            .get("in")
            .ok_or_else(gone)?
            .source()
            .add(picture)?;
        let mut out = Video::empty();
        self.graph
            .get("out")
            .ok_or_else(gone)?
            .sink()
            .frame(&mut out)?;
        if !self.mask.is_empty() {
            let (stride, wide) = (out.stride(0), self.size.0 as usize);
            for (row, mask) in out
                .data_mut(0)
                .chunks_mut(stride)
                .zip(self.mask.chunks(wide))
            {
                for (pixel, alpha) in row.as_chunks_mut::<4>().0.iter_mut().zip(mask) {
                    pixel[3] = *alpha;
                }
            }
        }
        Ok(out)
    }
}

fn mask((w, h): (i32, i32), round: bool) -> Vec<u8> {
    let (w_, h_) = (f64::from(w), f64::from(h));
    let radius = if round {
        w_.min(h_) / 2.
    } else {
        w_.min(h_) * 0.08
    };
    let mut mask = Vec::with_capacity((w * h) as usize);
    for y in 0..h {
        for x in 0..w {
            let beyond = |at: i32, all: f64| {
                let at = f64::from(at) + 0.5;
                (radius - at).max(at - (all - radius)).max(0.)
            };
            let distance = beyond(x, w_).hypot(beyond(y, h_));
            mask.push(((radius - distance + 0.5).clamp(0., 1.) * 255.).round() as u8);
        }
    }
    mask
}

struct Viewfinder {
    path: PathBuf,
    temporary: PathBuf,
    next: i64,
    scaler: Option<scaling::Context>,
    frame: Video,
}

impl Viewfinder {
    fn new() -> Option<Self> {
        let dir = PathBuf::from(std::env::var_os("XDG_RUNTIME_DIR")?);
        let path = dir.join("solar-view.ppm");
        let temporary = dir.join(format!(".solar-view.{}.tmp", std::process::id()));
        let _ = fs::remove_file(&path);
        Some(Self {
            path,
            temporary,
            next: 0,
            scaler: None,
            frame: Video::empty(),
        })
    }

    fn publish(&mut self, at: i64, picture: &Video) -> Result<()> {
        if at < self.next {
            return Ok(());
        }
        self.next = at + 100 * MS;
        if self.scaler.is_none() {
            let (w, h) = (picture.width(), picture.height());
            let scale = |n: u32| (n * 640 / w.max(h).max(640)).max(1);
            self.scaler = Some(scaling::Context::get(
                picture.format(),
                w,
                h,
                Pixel::RGB24,
                scale(w),
                scale(h),
                scaling::Flags::BILINEAR,
            )?);
        }
        let scaler = self.scaler.as_mut().context("Missing viewfinder scaler")?;
        scaler.run(picture, &mut self.frame)?;
        let (width, height) = (self.frame.width(), self.frame.height());
        let file = OpenOptions::new()
            .create_new(true)
            .write(true)
            .mode(0o600)
            .open(&self.temporary)?;
        let mut out = BufWriter::with_capacity(65536, file);
        write!(out, "P6\n{width} {height}\n255\n")?;
        for row in self
            .frame
            .data(0)
            .chunks(self.frame.stride(0))
            .take(height as usize)
        {
            out.write_all(&row[..width as usize * 3])?;
        }
        out.flush()?;
        fs::rename(&self.temporary, &self.path)?;
        Ok(())
    }
}

impl Drop for Viewfinder {
    fn drop(&mut self) {
        let _ = fs::remove_file(&self.path);
        let _ = fs::remove_file(&self.temporary);
    }
}

pub fn run(
    lens: &Lens,
    corner: bool,
    studio: &Studio,
    stop: &AtomicBool,
    missing: &AtomicBool,
) -> Result<()> {
    let mut size = None;
    while !stop.load(Ordering::Acquire) {
        match watch(lens, corner, studio, stop, missing, &mut size) {
            Ok(()) => return Ok(()),
            Err(e) if size.is_none() && !corner => return Err(e),
            Err(e) => {
                if !missing.swap(true, Ordering::AcqRel) {
                    warn!("the camera: {e:#}");
                }
                for _ in 0..10 {
                    if stop.load(Ordering::Acquire) {
                        return Ok(());
                    }
                    thread::sleep(Duration::from_millis(100));
                }
            }
        }
    }
    Ok(())
}

fn connect(lens: &Lens, corner: bool, fps: i32) -> Result<Grabber> {
    #[cfg(feature = "fault-injection")]
    if let Some(pattern) = lens.device.strip_prefix("lavfi:") {
        return Grabber::open("lavfi", pattern, &[], true);
    }
    let file = open(&lens.device).context("The camera is not available")?;
    let mode = best(&modes(&file), fps, corner);
    drop(file);
    let mut options = vec![("timestamps", "abs".to_string())];
    if let Some(m) = mode {
        info!("{} runs in {m:?}", lens.device);
        options.push(("input_format", m.format.into()));
        options.push(("video_size", format!("{}x{}", m.size.0, m.size.1)));
        options.push(("framerate", m.rate.to_string()));
    }
    Grabber::open("v4l2", &lens.device, &options, false)
        .context("The camera is used by another program or not available")
}

fn watch(
    lens: &Lens,
    corner: bool,
    studio: &Studio,
    stop: &AtomicBool,
    missing: &AtomicBool,
    size: &mut Option<(i32, i32)>,
) -> Result<()> {
    let mut view = lens.viewfinder.then(Viewfinder::new).flatten();
    let mut grabber = connect(lens, corner, studio.fps().min(60) as i32)?;
    let mut mirror: Option<Mirror> = None;
    let mut generation = None;
    let mut heard = clock::now();
    while !stop.load(Ordering::Acquire) {
        let Some(picture) = grabber.next()? else {
            if clock::now() - heard > 3_000 * MS {
                return Err(anyhow!("The camera sends no pictures"));
            }
            thread::sleep(Duration::from_millis(2));
            continue;
        };
        heard = clock::now();
        let at = picture.pts().map_or(heard, clock::from_stamp);
        let from = (picture.format(), picture.width(), picture.height());
        if mirror.as_ref().is_none_or(|m| m.from != from) {
            mirror = Some(Mirror::new(&picture, lens, corner, *size)?);
        }
        let Some(mirror) = &mut mirror else {
            continue;
        };
        let ready = mirror.show(&picture)?;
        *size = Some(mirror.size);
        missing.store(false, Ordering::Release);
        if corner {
            studio.show_camera(ready);
            continue;
        }
        if generation.is_none() || studio.lost() {
            let look = Look {
                format: ready.format(),
                size: mirror.size,
                crop: Rect::new((0, 0), mirror.size),
                transform: Transform::Normal,
            };
            generation = Some(studio.copy(&look, None)?);
        }
        if let Some(finder) = &mut view
            && let Err(e) = finder.publish(heard, &ready)
        {
            warn!("Camera preview unavailable: {e:#}");
            view = None;
        }
        studio.push(ready, at, generation.unwrap_or(0));
    }
    Ok(())
}

#[cfg(test)]
mod test {
    use super::*;

    #[test]
    fn smooth_pictures_win_over_sharp_ones() {
        let mode = |format, size, rate| Mode { format, size, rate };
        let all = [
            mode("yuyv422", (1920, 1080), 5),
            mode("mjpeg", (1920, 1080), 30),
            mode("mjpeg", (1280, 720), 60),
            mode("yuyv422", (640, 480), 30),
        ];
        assert_eq!(best(&all, 60, false), Some(all[2]));
        assert_eq!(best(&all, 30, false), Some(all[1]));
        assert_eq!(best(&all[..2], 30, true), None);
        assert_eq!(best(&all, 30, true), Some(all[2]));
    }

    #[test]
    fn shapes_have_clear_corners() {
        let round = mask((100, 100), true);
        assert_eq!((round[0], round[50 * 100 + 50]), (0, 255));
        // With an even diameter, both pixels nearest the axis straddle the circle.
        assert_eq!((round[49], round[50]), (254, 254));
        assert_eq!(round[150], 255);
        let soft = mask((200, 100), false);
        assert_eq!((soft[0], soft[100], soft[50 * 200]), (0, 255, 255));
    }
}
