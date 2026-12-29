use crate::{
    cli::{seconds, size},
    config::Settings,
    host,
};
use anyhow::{Context, Result, bail, ensure};
use clap::Args;
use serde_json::Value;
use std::{
    fs,
    io::Write,
    path::{Path, PathBuf},
    process::Command,
    sync::{
        Arc,
        atomic::{AtomicBool, Ordering},
    },
    thread,
    time::Duration,
};

#[derive(Args)]
pub struct Export {
    input: String,
    output: PathBuf,
    #[arg(long)]
    start: Option<String>,
    #[arg(long, conflicts_with = "length")]
    end: Option<String>,
    #[arg(long)]
    length: Option<String>,
    /// Copy the encoded streams (keyframe-accurate cuts)
    #[arg(long)]
    copy: bool,
    /// Retime while preserving pitch
    #[arg(long, default_value_t = 1.)]
    speed: f64,
    #[arg(long)]
    reverse: bool,
    /// Gain as a percentage
    #[arg(long, default_value_t = 100.)]
    volume: f64,
    #[arg(long)]
    mute: bool,
    #[arg(long, conflicts_with = "mute")]
    audio_only: bool,
    /// Normalize loudness to -16 LUFS
    #[arg(long)]
    normalize: bool,
    #[arg(long)]
    fade_in: Option<f64>,
    #[arg(long)]
    fade_out: Option<f64>,
    /// Crop X,Y,W,H in display coordinates
    #[arg(long)]
    crop: Option<String>,
    #[arg(long)]
    resize: Option<String>,
    #[arg(long)]
    rotate: Option<u16>,
    #[arg(long)]
    mirror: bool,
    #[arg(long)]
    flip: bool,
    #[arg(long)]
    fps: Option<f64>,
    #[arg(long)]
    video_codec: Option<String>,
    #[arg(long)]
    audio_codec: Option<String>,
    #[arg(long)]
    crf: Option<u8>,
    #[arg(long)]
    keep_metadata: bool,
}
fn rate(f: &str) -> Option<f64> {
    let (a, b) = f.split_once('/')?;
    let n = a.parse::<f64>().ok()? / b.parse::<f64>().ok()?;
    (n > 0. && n.is_finite()).then_some(n)
}
fn filters_for_speed(mut n: f64) -> Vec<String> {
    let mut chain = vec![];
    while n > 2. {
        chain.push("atempo=2".into());
        n /= 2.;
    }
    while n < 0.5 {
        chain.push("atempo=0.5".into());
        n *= 2.;
    }
    if n != 1. {
        chain.push(format!("atempo={n}"));
    }
    chain
}
fn query(input: &str) -> Result<Value> {
    let out=Command::new("ffprobe").args(["-v","error","-of","json","-show_entries","format=duration:stream=index,codec_type,codec_name,time_base,width,height,avg_frame_rate,r_frame_rate,channels,sample_rate,color_range,color_space,color_transfer,color_primaries,chroma_location:stream_disposition=attached_pic","-i",input]).output().context("starting ffprobe")?;
    ensure!(
        out.status.success(),
        "{}",
        String::from_utf8_lossy(&out.stderr)
    );
    Ok(serde_json::from_slice(&out.stdout)?)
}

fn ffmpeg() -> Command {
    let mut ff = Command::new("ffmpeg");
    ff.args([
        "-nostdin",
        "-hide_banner",
        "-loglevel",
        "error",
        "-xerror",
        "-abort_on",
        "empty_output",
        "-y",
    ]);
    ff
}
fn encode(ff: &mut Command, stop: &AtomicBool) -> Result<()> {
    ensure!(!stop.load(Ordering::Relaxed), "export cancelled");
    let mut child = ff.spawn().context("starting ffmpeg")?;
    loop {
        if stop.load(Ordering::Relaxed) {
            let _ = child.kill();
            let _ = child.wait();
            bail!("export cancelled");
        }
        if let Some(status) = child.try_wait()? {
            ensure!(status.success(), "encoder failed ({status})");
            break;
        }
        thread::sleep(Duration::from_millis(25));
    }
    Ok(())
}

struct Source {
    file: String,
    start: f64,
    length: Option<f64>,
    video: Option<u64>,
    audio: Option<u64>,
    coarse_pcm: bool,
    cadence: Option<f64>,
}
impl Source {
    fn select(
        &self,
        cmd: &mut Command,
        offset: f64,
        duration: Option<f64>,
        exact: bool,
        pcm_cache: Option<&Path>,
    ) -> (String, String) {
        let start = self.start + offset;
        let seek = if exact { start.floor() } else { start };
        let precise_pcm = self.coarse_pcm && exact && !host::remote(&self.file);
        let separate = precise_pcm && (pcm_cache.is_some() || seek > 0.);
        if self.video.is_some() || !separate {
            if seek > 0. {
                cmd.arg("-ss").arg(format!("{seek:.6}"));
            }
            if !exact && let Some(n) = duration {
                cmd.arg("-t").arg(format!("{n:.6}"));
            }
            cmd.arg("-i").arg(&self.file);
        }
        // Coarse Matroska packet timestamps can move a PCM seek by several samples.
        // Seek video normally and count audio from its original or lossless cached origin.
        let mut audio_start = start - seek;
        if let Some(cache) = pcm_cache {
            cmd.arg("-ss")
                .arg(format!("{:.6}", offset.floor()))
                .arg("-i")
                .arg(cache);
            audio_start = offset.fract();
        } else if separate {
            cmd.arg("-i").arg(&self.file);
            audio_start = start;
        }
        if let Some(stream) = self.video {
            cmd.arg("-map").arg(format!("0:{stream}"));
        }
        if let Some(stream) = self.audio {
            let input = usize::from(separate && self.video.is_some());
            let channel = if pcm_cache.is_some() { 0 } else { stream };
            cmd.arg("-map").arg(format!("{input}:{channel}"));
        }
        if !exact || (duration.is_none() && start == seek && audio_start == 0.) {
            return (String::new(), String::new());
        }
        // Use one microsecond timeline on both sides of every cut. Input-side -t
        // alone can include the first frame of the next chunk at fractional seeks.
        let range = |from: f64| {
            let mut interval = format!("start={from:.6}");
            if let Some(n) = duration {
                interval.push_str(&format!(":end={:.6}", from + n));
            }
            interval
        };
        let clock = if self.coarse_pcm && pcm_cache.is_none() {
            "asetpts=STARTPTS+N/SR/TB,"
        } else {
            ""
        };
        (
            format!(
                "settb=AVTB,trim={},setpts=PTS-STARTPTS",
                range(start - seek)
            ),
            format!("{clock}atrim={},asetpts=PTS-STARTPTS", range(audio_start)),
        )
    }
    // The reverse filters retain every decoded frame. Spool bounded pieces in reverse
    // sequence so large clips can be joined before the single lossy encode.
    fn spool(&self, dir: &Path, limit: f64, stop: &AtomicBool) -> Result<PathBuf> {
        let len = self
            .length
            .context("reverse requires a duration for this source")?;
        let count = (len / limit).ceil().max(1.);
        ensure!(count < 1_000_000., "clip is too long to reverse");
        // Read a coarse PCM stream once, instead of rescanning the entire source for
        // every reversed part. Wave64 has sample-based seeks and no 4 GiB WAV limit.
        let cache = if let Some(stream) = self.audio
            && self.coarse_pcm
        {
            let file = dir.join("selected.w64");
            let mut audio = ffmpeg();
            audio
                .arg("-i")
                .arg(&self.file)
                .arg("-map")
                .arg(format!("0:{stream}"))
                .arg("-af")
                .arg(format!(
                    "asetpts=STARTPTS+N/SR/TB,atrim=start={:.6}:end={:.6},asetpts=PTS-STARTPTS",
                    self.start,
                    self.start + len
                ))
                .args(["-c:a", "pcm_f32le"])
                .arg(&file);
            encode(&mut audio, stop)?;
            Some(file)
        } else {
            None
        };
        let list = dir.join("list.ffconcat");
        let mut manifest = fs::File::create_new(&list)?;
        writeln!(manifest, "ffconcat version 1.0")?;
        for i in (0..count as usize).rev() {
            let mut ff = ffmpeg();
            let part = format!("part{i}.nut");
            let boundary = |i: usize| {
                if i == 0 {
                    return 0.;
                }
                if i == count as usize {
                    return len;
                }
                let t = i as f64 * len / count;
                self.cadence
                    .map_or(t, |hz| ((self.start + t) * hz).round() / hz - self.start)
            };
            let start = boundary(i);
            let duration = boundary(i + 1) - start;
            ensure!(duration > 0., "frame exceeds the reverse buffer limit");
            let (video_cut, audio_cut) =
                self.select(&mut ff, start, Some(duration), true, cache.as_deref());
            if self.video.is_some() {
                ff.args([
                    "-vf",
                    &format!("{video_cut},reverse,setpts=PTS-STARTPTS"),
                    "-c:v",
                    "ffv1",
                    "-threads:v",
                    "3",
                ]);
            }
            if self.audio.is_some() {
                ff.args([
                    "-af",
                    &format!("{audio_cut},areverse,asetpts=PTS-STARTPTS"),
                    "-c:a",
                    "pcm_f32le",
                ]);
            }
            encode(ff.arg(dir.join(&part)), stop)?;
            writeln!(manifest, "file '{part}'\nduration {duration:.9}")?;
        }
        Ok(list)
    }
}

pub fn run(c: &Settings, e: Export) -> Result<()> {
    ensure!(
        !e.output.try_exists()?,
        "destination exists: {}",
        e.output.display()
    );
    let out = std::path::absolute(&e.output)?;
    let dir = out.parent().context("expected output file")?;
    let ext = out
        .extension()
        .and_then(|v| v.to_str())
        .context("choose an output format with a filename extension")?
        .to_ascii_lowercase();
    ensure!(
        ext.bytes().all(|b| b.is_ascii_alphanumeric()) && !ext.is_empty(),
        "invalid extension"
    );
    ensure!(
        !matches!(
            ext.as_str(),
            "m3u8" | "mpd" | "ism" | "ismv" | "f4m" | "m3u" | "ffconcat" | "hls" | "sdp"
        ),
        "choose a single-file output"
    );
    let still = matches!(
        ext.as_str(),
        "png" | "jpg" | "jpeg" | "bmp" | "tiff" | "tif" | "webp" | "avif" | "jxl" | "ppm" | "qoi"
    );
    let audio_only = e.audio_only
        || matches!(
            ext.as_str(),
            "mp3"
                | "flac"
                | "ogg"
                | "oga"
                | "opus"
                | "mka"
                | "wav"
                | "wv"
                | "m4a"
                | "aac"
                | "ac3"
                | "aiff"
                | "alac"
                | "wma"
        );
    ensure!(!(audio_only && e.mute), "audio-only export cannot be muted");
    ensure!(
        (0.01..=100.).contains(&e.speed),
        "speed must be 0.01 to 100"
    );
    ensure!(
        (0.0..=1000.).contains(&e.volume),
        "gain must be 0 to 1000 percent"
    );
    let start = e
        .start
        .as_deref()
        .map(seconds)
        .transpose()?
        .unwrap_or_default();
    let length = if let Some(s) = e.end.as_deref() {
        Some(seconds(s)? - start)
    } else {
        e.length.as_deref().map(seconds).transpose()?
    };
    ensure!(length.is_none_or(|n| n > 0.), "empty time range");
    let remote = host::remote(&e.input);
    if remote {
        c.require("streaming")?;
    }
    let input = if remote {
        e.input.clone()
    } else {
        Path::new(&e.input)
            .canonicalize()?
            .to_string_lossy()
            .into_owned()
    };
    let probe = query(&input)?;
    let duration = probe["format"]["duration"]
        .as_str()
        .and_then(|s| s.parse::<f64>().ok())
        .filter(|v| v.is_finite() && *v > 0.);
    ensure!(
        duration.is_none_or(|d| d > start),
        "start is past the end of the source"
    );
    let available = duration.map(|d| d - start);
    let span = match (available, length) {
        (Some(a), Some(b)) => Some(a.min(b)),
        _ => length.or(available),
    };
    let streams = probe["streams"].as_array().context("no media streams")?;
    let v = streams.iter().find(|s| {
        !audio_only && s["codec_type"] == "video" && s["disposition"]["attached_pic"] != 1
    });
    let a = streams
        .iter()
        .find(|s| !still && !e.mute && ext != "gif" && s["codec_type"] == "audio");
    let source = Source {
        file: input,
        start,
        length: span,
        video: v.and_then(|s| s["index"].as_u64()),
        audio: a.and_then(|s| s["index"].as_u64()),
        coarse_pcm: a.is_some_and(|s| {
            let pcm = s["codec_name"]
                .as_str()
                .is_some_and(|name| name.starts_with("pcm_"));
            let hz = s["sample_rate"]
                .as_str()
                .and_then(|r| r.parse::<f64>().ok());
            let tick = s["time_base"].as_str().and_then(rate);
            pcm && hz.zip(tick).is_some_and(|(hz, tick)| hz * tick > 1.000001)
        }),
        cadence: v.and_then(|s| {
            let avg = rate(s["avg_frame_rate"].as_str()?)?;
            let nominal = rate(s["r_frame_rate"].as_str()?)?;
            ((avg - nominal).abs() < 0.000001).then_some(nominal)
        }),
    };
    ensure!(v.is_some() || a.is_some(), "no compatible input stream");
    let mut vf = vec![];
    let mut af = vec![];
    if let Some(r) = &e.crop {
        let rect = r
            .split(',')
            .map(str::parse::<u32>)
            .collect::<Result<Vec<_>, _>>()?;
        ensure!(
            rect.len() == 4 && rect[2] > 0 && rect[3] > 0,
            "expected X,Y,W,H"
        );
        vf.push(format!(
            "crop={}:{}:{}:{}:exact=1",
            rect[2], rect[3], rect[0], rect[1]
        ));
    }
    if let Some(degrees) = e.rotate {
        match degrees {
            90 => vf.push("transpose=clock".into()),
            270 => vf.push("transpose=cclock".into()),
            180 => vf.extend(["hflip".into(), "vflip".into()]),
            _ => bail!("rotate expects 90, 180 or 270"),
        }
    }
    if e.mirror {
        vf.push("hflip".into());
    }
    if e.flip {
        vf.push("vflip".into());
    }
    if let Some(res) = &e.resize {
        let (w, h) = size(res)?;
        ensure!(
            u64::from(w) * u64::from(h) <= 100_000_000,
            "resize exceeds 100 megapixels"
        );
        vf.push(format!("scale={w}:{h}:flags=lanczos,setsar=1"));
    }
    if let Some(fps) = e.fps {
        ensure!(fps > 0. && fps <= 1000., "invalid fps");
    }
    ensure!(
        v.is_some()
            || (vf.is_empty() && e.fps.is_none() && e.crf.is_none() && e.video_codec.is_none()),
        "video options require a video stream"
    );
    if e.volume != 100. {
        af.push(format!("volume={}", e.volume / 100.));
    }
    if e.normalize {
        af.push("loudnorm=I=-16:TP=-1.5:LRA=11,aresample=48000".into());
    }
    ensure!(
        a.is_some() || (af.is_empty() && e.audio_codec.is_none()),
        "audio options require an audio stream"
    );
    let stop = Arc::new(AtomicBool::new(false));
    for sig in [signal_hook::consts::SIGINT, signal_hook::consts::SIGTERM] {
        signal_hook::flag::register(sig, stop.clone())?;
    }
    let mut ff = ffmpeg();
    let mut scratch = None;
    let mut chunked = false;
    if e.reverse {
        ensure!(!e.copy && !still, "reverse requires a re-encoded clip");
        let seconds = span.context("set a length to reverse a live stream")?;
        let video_bps = v.map_or(0., |s| {
            let fps = ["avg_frame_rate", "r_frame_rate"]
                .iter()
                .filter_map(|k| s[k].as_str().and_then(rate))
                .fold(1.0, f64::max);
            s["width"].as_f64().unwrap_or(1920.) * s["height"].as_f64().unwrap_or(1080.) * fps * 4.
        });
        let audio_bps = a.map_or(0., |s| {
            s["sample_rate"]
                .as_str()
                .and_then(|r| r.parse().ok())
                .unwrap_or(48000.)
                * s["channels"].as_f64().unwrap_or(2.)
                * 8.
        });
        let limit = (512. * 1024. * 1024.) / (video_bps + audio_bps).max(1.);
        if seconds > limit {
            ensure!(
                !remote,
                "save the stream locally before reversing a large interval"
            );
            let folder = tempfile::Builder::new()
                .prefix(".lunar-reverse-")
                .tempdir_in(dir)?;
            let manifest = source.spool(folder.path(), limit, &stop)?;
            // NUT carries the lossless samples but drops the source color description.
            // Restore it on the intermediate decoder, before scaling or conversion.
            if let Some(track) = v {
                for (field, option) in [
                    ("color_range", "-color_range:v"),
                    ("color_space", "-colorspace:v"),
                    ("color_transfer", "-color_trc:v"),
                    ("color_primaries", "-color_primaries:v"),
                    ("chroma_location", "-chroma_sample_location:v"),
                ] {
                    if let Some(value) = track[field].as_str()
                        && !matches!(value, "unknown" | "unspecified")
                    {
                        ff.args([option, value]);
                    }
                }
            }
            ff.args(["-f", "concat", "-safe", "1", "-i"]).arg(manifest);
            scratch = Some(folder);
            chunked = true;
        } else {
            if v.is_some() {
                vf.push("reverse".into());
            }
            if a.is_some() {
                af.insert(0, "areverse".into());
            }
        }
    }
    if !chunked {
        let (video_cut, audio_cut) = source.select(&mut ff, 0., length, !e.copy, None);
        if v.is_some() && !video_cut.is_empty() {
            vf.insert(0, video_cut);
        }
        if a.is_some() && !audio_cut.is_empty() {
            af.insert(0, audio_cut);
        }
    } else if a.is_some() {
        af.insert(0, "asetpts=N/SR/TB".into());
    }
    if v.is_some()
        && !e.copy
        && !still
        && (length.is_some() || start != 0. || chunked || e.speed != 1.)
    {
        if let Some(hz) = source.cadence {
            let r = hz * e.speed;
            vf.push(format!("settb=AVTB,setpts=N/({r}*TB)"));
            if e.fps.is_none() {
                vf.push(format!("fps={r}"));
            }
        } else if e.speed != 1. {
            vf.push(format!("settb=AVTB,setpts=(PTS-STARTPTS)/{}", e.speed));
        }
    }
    if a.is_some() && e.speed != 1. {
        af.extend(filters_for_speed(e.speed));
    }
    if let Some(fps) = e.fps {
        vf.push(format!("fps={fps}"));
    }
    for (kind, d) in [("in", e.fade_in), ("out", e.fade_out)] {
        if let Some(n) = d {
            ensure!(n.is_finite() && n > 0., "fade duration must be positive");
            let start = if kind == "out" {
                span.context("fade out requires a finite duration")? / e.speed - n
            } else {
                0.
            };
            ensure!(start >= 0., "fade longer than target duration");
            let filter = format!("fade=t={kind}:st={start}:d={n}");
            if v.is_some() {
                vf.push(filter.clone());
            }
            if a.is_some() {
                af.push(format!("a{filter}"));
            }
        }
    }
    if !e.keep_metadata {
        ff.args(["-map_metadata", "-1", "-map_chapters", "-1"]);
    }
    if e.copy {
        ensure!(
            vf.is_empty()
                && af.is_empty()
                && e.speed == 1.
                && e.crf.is_none()
                && e.video_codec.is_none()
                && e.audio_codec.is_none()
                && !still,
            "stream copy conflicts with filtering or encoding"
        );
        ff.args(["-c", "copy"]);
    } else {
        if !vf.is_empty() {
            ff.arg("-vf").arg(vf.join(","));
        }
        if e.normalize || ext == "flac" && !af.is_empty() {
            af.push("asetnsamples=n=4096:p=0".into());
        }
        if !af.is_empty() {
            ff.arg("-af").arg(af.join(","));
        }
        if let Some(codec) = e.video_codec {
            ff.arg("-c:v").arg(codec);
        }
        if let Some(codec) = e.audio_codec {
            ff.arg("-c:a").arg(codec);
        }
        if let Some(crf) = e.crf {
            ensure!(crf <= 63, "invalid CRF");
            ff.arg("-crf").arg(crf.to_string());
        }
        if still {
            ff.args(["-frames:v", "1"]);
            if ext != "avif" {
                ff.args(["-update", "1"]);
            }
        } else if v.is_some() && source.cadence.is_none() && e.speed != 1. && e.fps.is_none() {
            ff.args(["-fps_mode", "vfr", "-enc_time_base:v", "1:90000"]);
        }
    }
    if matches!(ext.as_str(), "mp4" | "mov" | "m4a") {
        ff.args(["-movflags", "+faststart"]);
    }
    let tmp = tempfile::Builder::new()
        .prefix(".lunar-")
        .suffix(&format!(".{ext}"))
        .tempfile_in(dir)?;
    encode(ff.arg(tmp.path()), &stop)?;
    drop(scratch);
    ensure!(tmp.as_file().metadata()?.len() > 0, "empty result");
    tmp.as_file().sync_all()?;
    tmp.persist_noclobber(&out)?;
    println!("{}", out.display());
    c.hook("after_export", &[out.to_string_lossy().into_owned()])
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn pitch_preserving_speed() {
        for speed in [0.01, 0.5, 0.99, 1., 2., 4., 100.] {
            let mut v = 1.;
            for item in filters_for_speed(speed) {
                let rate = item[7..].parse::<f64>().unwrap();
                assert!((0.5..=2.).contains(&rate));
                v *= rate;
            }
            assert!((v - speed).abs() < 0.000001);
        }
    }
    #[test]
    fn frame_rates() {
        assert!(rate("0/0").is_none());
        assert_eq!(rate("24000/1000"), Some(24.));
    }
}
