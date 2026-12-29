// Modified for Solar from wl-screenrec 0.3.3 (Apache-2.0, see ../LICENSE).
use std::{
    ffi::{CStr, CString},
    path::{Path, PathBuf},
    ptr::null_mut,
    sync::Arc,
};

use anyhow::{Context, Result, bail, ensure};
use ffmpeg_next::{
    Dictionary, Error, Packet, codec, color, encoder,
    ffi::*,
    filter::{self, Graph},
    format::Pixel,
    frame::Video,
    picture,
    software::scaling,
};
use wayland_client::protocol::wl_output::Transform;

use crate::{
    device::{self, Device, Kind, Pool, check, share},
    options::{Codec, Level, Quality},
    shape::{Rect, transpose_if_transform_transposed},
};

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Engine {
    Nvenc,
    Vaapi,
    Vulkan,
    X264,
    OpenH264,
    X265,
    SvtAv1,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Route {
    pub engine: Engine,
    pub codec: Codec,
    pub node: Option<PathBuf>,
    pub converts_on_card: bool,
}

impl Route {
    fn new(engine: Engine, codec: Codec, node: Option<&Path>, converts_on_card: bool) -> Self {
        Self {
            engine,
            codec,
            node: node.map(Path::to_owned),
            converts_on_card,
        }
    }

    pub fn shared(node: &Path, codec: Codec) -> Vec<Self> {
        let engines = if device::is_nvidia(node) {
            [Engine::Nvenc, Engine::Vulkan].as_slice()
        } else {
            &[Engine::Vaapi, Engine::Vulkan]
        };
        engines
            .iter()
            .map(|e| Self::new(*e, codec, Some(node), true))
            .collect()
    }

    pub fn copied(first: Option<&Path>, codec: Codec) -> Vec<Self> {
        let mut nodes = device::nodes();
        nodes.sort_by_key(|n| Some(n.as_path()) != first);
        let engine = |node: &Path| {
            if device::is_nvidia(node) {
                Engine::Nvenc
            } else {
                Engine::Vaapi
            }
        };
        nodes
            .iter()
            .flat_map(|n| {
                [true, false].map(|on_card| Self::new(engine(n), codec, Some(n), on_card))
            })
            .collect()
    }

    pub fn processor(codec: Codec) -> Vec<Self> {
        let engines: &[Engine] = match codec {
            Codec::H264 => &[Engine::X264, Engine::OpenH264],
            Codec::Hevc => &[Engine::X265],
            Codec::Av1 => &[Engine::SvtAv1],
        };
        engines
            .iter()
            .map(|e| Self::new(*e, codec, None, false))
            .collect()
    }

    pub fn memory(&self) -> Option<Kind> {
        match self.engine {
            Engine::Vaapi => Some(Kind::Vaapi),
            Engine::Nvenc | Engine::Vulkan => Some(Kind::Vulkan),
            _ => None,
        }
    }

    pub fn on_card(&self) -> bool {
        self.node.is_some()
    }

    pub fn encoder(&self) -> String {
        let card = match self.engine {
            Engine::Nvenc => "nvenc",
            Engine::Vaapi => "vaapi",
            Engine::Vulkan => "vulkan",
            Engine::X264 => return "libx264".into(),
            Engine::OpenH264 => return "libopenh264".into(),
            Engine::X265 => return "libx265".into(),
            Engine::SvtAv1 => return "libsvtav1".into(),
        };
        format!("{}_{card}", self.codec.name())
    }

    fn pixels(&self, quality: Quality) -> Pixel {
        match (self.engine, quality.sharp) {
            #[cfg(ffmpeg_6_0)]
            (Engine::Vaapi, true) => Pixel::VUYX,
            (_, true) => Pixel::YUV444P,
            (Engine::X264 | Engine::OpenH264 | Engine::X265 | Engine::SvtAv1, false) => {
                Pixel::YUV420P
            }
            _ => Pixel::NV12,
        }
    }

    fn strength(&self, level: Level) -> &'static str {
        let steps = match (self.engine, self.codec) {
            (Engine::X264, _) => ["26", "18", "14"],
            (Engine::X265, _) => ["28", "20", "16"],
            (Engine::SvtAv1, _) => ["38", "27", "18"],
            (_, Codec::H264) => ["28", "20", "16"],
            (_, Codec::Hevc) => ["29", "22", "17"],
            (_, Codec::Av1) => ["152", "108", "72"],
        };
        steps[level as usize]
    }
}

#[derive(Clone, Debug, PartialEq)]
pub struct Look {
    pub format: Pixel,
    pub size: (i32, i32),
    pub crop: Rect,
    pub transform: Transform,
}

#[derive(Clone, Debug, PartialEq)]
pub struct Goal {
    pub size: (i32, i32),
    pub fps: u32,
    pub quality: Quality,
    pub camera: Option<Overlay>,
}

#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Overlay {
    pub place: Rect,
    pub shape: (i32, i32),
}

fn is_rgb(format: Pixel) -> bool {
    unsafe {
        let d = av_pix_fmt_desc_get(format.into());
        !d.is_null() && (*d).flags & AV_PIX_FMT_FLAG_RGB as u64 != 0
    }
}

pub fn has_filter(name: &str) -> bool {
    filter::find(name).is_some()
}

fn name(format: Pixel) -> &'static str {
    format.descriptor().map_or("none", |d| d.name())
}

fn turn(transform: Transform) -> Option<&'static str> {
    Some(match transform {
        Transform::_90 => "clock",
        Transform::_180 => "reversal",
        Transform::_270 => "cclock",
        Transform::Flipped => "hflip",
        Transform::Flipped90 => "cclock_flip",
        Transform::Flipped180 => "vflip",
        Transform::Flipped270 => "clock_flip",
        _ => return None,
    })
}

fn fitted((w, h): (i32, i32), (max_w, max_h): (i32, i32)) -> (i32, i32) {
    let scale = (f64::from(max_w) / f64::from(w)).min(f64::from(max_h) / f64::from(h));
    let fit = |v: i32, max: i32| {
        let v = (f64::from(v) * scale / 2.).round() as i32 * 2;
        if max - v <= 2 { max } else { v.clamp(2, max) }
    };
    (fit(w, max_w), fit(h, max_h))
}

fn chain(route: &Route, look: &Look, goal: &Goal, shared: bool) -> String {
    let (w, h) = goal.size;
    let inner = fitted((look.crop.w, look.crop.h), goal.size);
    let padded = inner != goal.size;
    let (pad_x, pad_y) = ((w - inner.0) / 4 * 2, (h - inner.1) / 4 * 2);
    let pixels = name(route.pixels(goal.quality));
    let frame = look
        .crop
        .screen_to_frame(look.size.0, look.size.1, look.transform);
    let whole = (frame.w, frame.h) == look.size;
    let crop = if whole {
        String::new()
    } else {
        format!(
            "crop={}:{}:{}:{}:exact=1,",
            frame.w, frame.h, frame.x, frame.y
        )
    };
    let (turned_w, turned_h) = transpose_if_transform_transposed(inner, look.transform);
    let upload = |then: &str| match (shared, is_rgb(look.format)) {
        (true, _) => then.to_string(),
        (false, true) => format!("hwupload,{then}"),
        (false, false) => {
            format!("scale=out_color_matrix=gbr:out_range=pc,format=bgr0,hwupload,{then}")
        }
    };
    let overlay = |filter: &str| match &goal.camera {
        Some(o) => format!("[main];[main][cam]{filter}=x={}:y={}", o.place.x, o.place.y),
        None => String::new(),
    };
    match (route.memory(), route.converts_on_card) {
        (Some(Kind::Vaapi), true) => {
            let turn =
                turn(look.transform).map_or(String::new(), |d| format!(",transpose_vaapi=dir={d}"));
            let mode = if (look.crop.w, look.crop.h) == inner {
                ""
            } else {
                ":mode=hq"
            };
            let pad = if padded {
                format!(",pad_vaapi=w={w}:h={h}:x={pad_x}:y={pad_y}")
            } else {
                String::new()
            };
            upload(&format!(
                "{crop}scale_vaapi=w={turned_w}:h={turned_h}:format={pixels}{mode}:out_color_matrix=bt709:\
                 out_color_primaries=bt709:out_color_transfer=bt709:out_range=tv{turn}{pad}{}",
                overlay("overlay_vaapi")
            ))
        }
        (Some(Kind::Vulkan), true) => {
            let turn = turn(look.transform)
                .map_or(String::new(), |d| format!("transpose_vulkan=dir={d},"));
            let c = look.crop;
            let quiet = "peak_detect=0:dithering=none";
            let plain = "upscaler=none:downscaler=none";
            let scaler = if (c.w, c.h) == goal.size {
                plain
            } else {
                "upscaler=spline36:downscaler=mitchell"
            };
            let place = format!(
                "crop_x={}:crop_y={}:crop_w={}:crop_h={}:pos_x={pad_x}:pos_y={pad_y}:pos_w={}:pos_h={}:\
                 w={w}:h={h}:{scaler}:{quiet}",
                c.x, c.y, c.w, c.h, inner.0, inner.1
            );
            let video = format!(
                "format={pixels}:colorspace=bt709:color_primaries=bt709:color_trc=bt709:range=tv"
            );
            let convert = if goal.camera.is_some() {
                format!(
                    "libplacebo={place}:format=bgr0{},libplacebo={plain}:{quiet}:{video}",
                    overlay("overlay_vulkan")
                )
            } else {
                format!("libplacebo={place}:{video}")
            };
            let hand_over = if route.engine == Engine::Nvenc {
                ",hwupload@cuda"
            } else {
                ""
            };
            upload(&format!("{turn}{convert}{hand_over}"))
        }
        _ => {
            let turn = match look.transform {
                Transform::_180 => ",hflip,vflip",
                Transform::Flipped => ",hflip",
                Transform::Flipped180 => ",vflip",
                Transform::_90 => ",transpose=clock",
                Transform::_270 => ",transpose=cclock",
                Transform::Flipped90 => ",transpose=cclock_flip",
                Transform::Flipped270 => ",transpose=clock_flip",
                _ => "",
            };
            let pad = if padded {
                format!(",pad={w}:{h}:{pad_x}:{pad_y}")
            } else {
                String::new()
            };
            let send = match route.engine {
                Engine::Vaapi | Engine::Vulkan => ",hwupload",
                _ => "",
            };
            let mixed = match pixels {
                "yuv444p" | "vuyx" => "yuv444",
                _ => "yuv420",
            };
            let camera = match &goal.camera {
                Some(o) => format!(
                    "[main];[main][cam]overlay=x={}:y={}:format={mixed},format={pixels}",
                    o.place.x, o.place.y
                ),
                None => String::new(),
            };
            format!(
                "{crop}scale=w={turned_w}:h={turned_h}:out_color_matrix=bt709:out_range=tv,\
                 format={pixels}{turn}{pad}{camera}{send}"
            )
        }
    }
}

unsafe fn add_source(
    graph: &mut Graph,
    label: &str,
    format: Pixel,
    size: (i32, i32),
    rgb: bool,
    frames: Option<*mut AVBufferRef>,
) -> Result<()> {
    unsafe {
        let label = CString::new(label)?;
        let buffer = filter::find("buffer").context("FFmpeg has no buffer filter")?;
        let ctx = avfilter_graph_alloc_filter(graph.as_mut_ptr(), buffer.as_ptr(), label.as_ptr());
        ensure!(!ctx.is_null(), "out of memory");
        let p = av_buffersrc_parameters_alloc();
        (*p).format = AVPixelFormat::from(format) as i32;
        ((*p).width, (*p).height) = size;
        (*p).time_base = AVRational {
            num: 1,
            den: 1_000_000,
        };
        // Before FFmpeg 7 the buffer source takes color metadata from AVFrame.
        #[cfg(not(ffmpeg_7_0))]
        let _ = rgb;
        #[cfg(ffmpeg_7_0)]
        if rgb {
            (*p).color_space = AVColorSpace::AVCOL_SPC_RGB;
            (*p).color_range = AVColorRange::AVCOL_RANGE_JPEG;
        } else {
            (*p).color_space = AVColorSpace::AVCOL_SPC_BT709;
            (*p).color_range = AVColorRange::AVCOL_RANGE_MPEG;
        }
        let mut frames = frames.unwrap_or(null_mut());
        (*p).hw_frames_ctx = frames;
        let set = av_buffersrc_parameters_set(ctx, p);
        av_buffer_unref(&mut frames);
        av_free(p.cast());
        check(set)?;
        check(avfilter_init_dict(ctx, null_mut()))?;
    }
    Ok(())
}

/// Filters that work on the card need to be told which one.
unsafe fn assign(graph: &mut Graph, device: &Device) -> Result<()> {
    unsafe {
        let g = &*graph.as_mut_ptr();
        for i in 0..g.nb_filters as usize {
            let f = *g.filters.add(i);
            // Older filters ignore hw_device_ctx when they have no use for it.
            #[cfg(ffmpeg_6_1)]
            if (*(*f).filter).flags & AVFILTER_FLAG_HWDEVICE == 0 {
                continue;
            }
            let cuda =
                !(*f).name.is_null() && CStr::from_ptr((*f).name).to_bytes().ends_with(b"@cuda");
            (*f).hw_device_ctx = if cuda {
                device.cuda()?
            } else {
                device.reference()
            };
        }
    }
    Ok(())
}

type Input<'a> = (&'a str, Pixel, (i32, i32), bool, Option<*mut AVBufferRef>);

fn graph(inputs: &[Input<'_>], text: &str, device: Option<&Device>) -> Result<Graph> {
    let mut g = Graph::new();
    for (label, format, size, rgb, frames) in inputs {
        unsafe { add_source(&mut g, label, *format, *size, *rgb, *frames)? };
    }
    g.add(
        &filter::find("buffersink").context("FFmpeg has no buffersink filter")?,
        "out",
        "",
    )?;
    let mut parser = g.output("in", 0)?;
    if inputs.len() > 1 {
        parser = parser.output("cam", 0)?;
    }
    parser
        .input("out", 0)?
        .parse(text)
        .with_context(|| format!("FFmpeg refused {text}"))?;
    if let Some(device) = device {
        unsafe { assign(&mut g, device)? };
    }
    g.validate()
        .with_context(|| format!("FFmpeg refused {text}"))?;
    Ok(g)
}

fn chains(
    route: &Route,
    look: &Look,
    goal: &Goal,
    device: Option<&Device>,
    pool: Option<&Pool>,
) -> Result<(Graph, Option<Graph>)> {
    let on_card = |kind| match kind {
        Kind::Vaapi => Pixel::VAAPI,
        Kind::Vulkan => Pixel::VULKAN,
    };
    let text = chain(route, look, goal, pool.is_some());
    let mut inputs = vec![(
        "in",
        pool.map_or(look.format, |p| on_card(p.kind)),
        look.size,
        is_rgb(look.format),
        pool.map(Pool::reference),
    )];
    let Some(overlay) = &goal.camera else {
        return Ok((graph(&inputs, &text, device)?, None));
    };
    let (w, h) = (overlay.place.w, overlay.place.h);
    let sized = format!("scale=w={w}:h={h}:flags=bicubic");
    let yuv = "out_color_matrix=bt709:out_range=tv";
    let pixels = name(route.pixels(goal.quality));
    let text_up = match (route.memory(), route.converts_on_card) {
        (Some(Kind::Vaapi), true) => format!("{sized}:{yuv},format={pixels},hwupload"),
        (Some(Kind::Vulkan), true) => format!("{sized},format=bgra,hwupload"),
        _ if goal.quality.sharp => format!("{sized}:{yuv},format=yuva444p"),
        _ => format!("{sized}:{yuv},format=yuva420p"),
    };
    let mut up = graph(
        &[("in", Pixel::BGRA, overlay.shape, true, None)],
        &text_up,
        device,
    )?;
    unsafe {
        let sink = up.get("out").context("no output")?.as_ptr();
        let frames = av_buffersink_get_hw_frames_ctx(sink);
        let format =
            std::mem::transmute::<i32, AVPixelFormat>(av_buffersink_get_format(sink)).into();
        let rgb = route.converts_on_card && route.memory() == Some(Kind::Vulkan);
        let frames = (!frames.is_null()).then(|| av_buffer_ref(frames));
        inputs.push(("cam", format, (w, h), rgb, frames));
    }
    Ok((graph(&inputs, &text, device)?, Some(up)))
}

fn drained(e: &Error) -> bool {
    matches!(
        e,
        Error::Eof
            | Error::Other {
                errno: libc::EAGAIN
            }
    )
}

pub struct Pipeline {
    pub route: Route,
    pub look: Look,
    pub goal: Goal,
    pub quick: bool,
    device: Option<Arc<Device>>,
    pool: Option<Arc<Pool>>,
    graph: Graph,
    camera: Option<Graph>,
    camera_picture: Option<Video>,
    encoder: Option<encoder::video::Encoder>,
    last: Option<Video>,
    colors: color::Space,
    fed: bool,
}

impl Pipeline {
    pub fn open(
        route: &Route,
        look: &Look,
        goal: &Goal,
        device: Option<Arc<Device>>,
        pool: Option<Arc<Pool>>,
        quick: bool,
    ) -> Result<Self> {
        if route.converts_on_card && route.memory() == Some(Kind::Vulkan) {
            ensure!(
                has_filter("libplacebo"),
                "FFmpeg was built without libplacebo"
            );
        }
        let named = route.encoder();
        ensure!(
            encoder::find_by_name(&named).is_some(),
            "FFmpeg was built without {named}"
        );
        let (graph, camera) = chains(route, look, goal, device.as_deref(), pool.as_deref())?;
        let mut pipeline = Self {
            route: route.clone(),
            look: look.clone(),
            goal: goal.clone(),
            quick,
            device,
            pool,
            graph,
            camera,
            camera_picture: None,
            encoder: None,
            last: None,
            colors: color::Space::BT709,
            fed: false,
        };
        pipeline.encoder = Some(pipeline.open_encoder()?);
        Ok(pipeline)
    }

    pub fn put_camera(&mut self, camera: Option<Overlay>) -> Result<()> {
        if self.goal.camera == camera {
            return Ok(());
        }
        let goal = Goal {
            camera,
            ..self.goal.clone()
        };
        (self.graph, self.camera) = chains(
            &self.route,
            &self.look,
            &goal,
            self.device.as_deref(),
            self.pool.as_deref(),
        )?;
        self.goal = goal;
        self.camera_picture = None;
        Ok(())
    }

    pub fn has_camera_picture(&self) -> bool {
        self.camera_picture.is_some()
    }

    fn open_encoder(&mut self) -> Result<encoder::video::Encoder> {
        let named = self.route.encoder();
        let codec = encoder::find_by_name(&named).with_context(|| format!("{named} is missing"))?;
        let mut options = Dictionary::new();
        let settings: &[(&str, &str)] = match (self.route.engine, self.quick) {
            (Engine::Nvenc, false) => &[("preset", "p4"), ("tune", "hq"), ("rc", "constqp")],
            (Engine::Nvenc, true) => &[("preset", "p1"), ("tune", "hq"), ("rc", "constqp")],
            // Intel's low power path hangs the video engine on some Gen12 cards, so it comes second
            (Engine::Vaapi, false) => &[("async_depth", "4")],
            (Engine::Vaapi, true) => &[("async_depth", "4"), ("low_power", "1")],
            (Engine::Vulkan, _) => &[("async_depth", "4")],
            (Engine::X264, false) => &[("preset", "veryfast")],
            (Engine::X264, true) => &[("preset", "ultrafast"), ("coder", "cabac"), ("8x8dct", "1")],
            (Engine::X265, false) => &[("preset", "superfast"), ("x265-params", "log-level=error")],
            (Engine::X265, true) => &[("preset", "ultrafast"), ("x265-params", "log-level=error")],
            (Engine::SvtAv1, false) => &[("preset", "10"), ("svtav1-params", "scm=2")],
            (Engine::SvtAv1, true) => &[("preset", "12"), ("svtav1-params", "scm=2")],
            (Engine::OpenH264, _) => &[("rc_mode", "off")],
        };
        for (key, value) in settings {
            options.set(key, value);
        }
        let strength = self.route.strength(self.goal.quality.level);
        match self.route.engine {
            Engine::X264 | Engine::X265 | Engine::SvtAv1 => options.set("crf", strength),
            Engine::OpenH264 => {}
            _ => options.set("qp", strength),
        }
        if matches!(
            self.route.engine,
            Engine::Nvenc | Engine::X264 | Engine::X265
        ) {
            options.set("forced-idr", "1");
        }
        unsafe {
            let ctx = avcodec_alloc_context3(codec.as_ptr());
            ensure!(!ctx.is_null(), "out of memory");
            let mut enc = codec::context::Context::wrap(ctx, None).encoder().video()?;
            let sink = self.graph.get("out").context("no output")?.as_ptr();
            let c = &mut *enc.as_mut_ptr();
            (c.width, c.height) = self.goal.size;
            c.pix_fmt = std::mem::transmute::<i32, AVPixelFormat>(av_buffersink_get_format(sink));
            c.time_base = AVRational {
                num: 1,
                den: 1_000_000,
            };
            c.framerate = AVRational {
                num: self.goal.fps as i32,
                den: 1,
            };
            c.gop_size = self.goal.fps as i32 * 2;
            c.max_b_frames = 0;
            if self.route.engine == Engine::OpenH264 {
                let strength: i32 = strength.parse()?;
                (c.qmin, c.qmax) = (strength, strength);
            }
            c.flags |= AV_CODEC_FLAG_GLOBAL_HEADER as i32;
            c.color_range = AVColorRange::AVCOL_RANGE_MPEG;
            c.color_primaries = AVColorPrimaries::AVCOL_PRI_BT709;
            c.color_trc = AVColorTransferCharacteristic::AVCOL_TRC_BT709;
            c.colorspace = self.colors.into();
            let frames = av_buffersink_get_hw_frames_ctx(sink);
            if !frames.is_null() {
                c.hw_frames_ctx = av_buffer_ref(frames);
                let inner = &*((*frames).data as *const AVHWFramesContext);
                c.sw_pix_fmt = inner.sw_format;
            }
            enc.open_with(options)
                .with_context(|| format!("{named} did not open"))
        }
    }

    pub fn encoder(&self) -> &encoder::video::Encoder {
        self.encoder
            .as_ref()
            .expect("the encoder is open while the pipeline exists")
    }

    pub fn header(&self) -> Vec<u8> {
        unsafe {
            let c = &*self.encoder().as_ptr();
            if c.extradata.is_null() {
                return vec![];
            }
            std::slice::from_raw_parts(c.extradata, c.extradata_size as usize).to_vec()
        }
    }

    pub fn show_camera(&mut self, picture: &Video) -> Result<(), Error> {
        if let Some(up) = &mut self.camera {
            let mut picture = share(picture);
            picture.set_color_space(color::Space::RGB);
            picture.set_color_range(color::Range::JPEG);
            up.get("in").ok_or(Error::Bug)?.source().add(&picture)?;
            let mut ready = Video::empty();
            up.get("out").ok_or(Error::Bug)?.sink().frame(&mut ready)?;
            self.camera_picture = Some(ready);
        }
        Ok(())
    }

    pub fn encode(
        &mut self,
        picture: &Video,
        at: i64,
        key: bool,
        out: &mut dyn FnMut(Packet),
    ) -> Result<(), Error> {
        let mut input = share(picture);
        input.set_pts(Some(at));
        input.set_kind(picture::Type::None);
        if is_rgb(self.look.format) {
            input.set_color_space(color::Space::RGB);
            input.set_color_range(color::Range::JPEG);
        } else {
            input.set_color_space(color::Space::BT709);
            input.set_color_range(color::Range::MPEG);
        }
        if self.goal.camera.is_some() {
            let mut camera = share(self.camera_picture.as_ref().ok_or(Error::InvalidData)?);
            camera.set_pts(Some(at));
            self.graph
                .get("cam")
                .ok_or(Error::Bug)?
                .source()
                .add(&camera)?;
        }
        self.graph
            .get("in")
            .ok_or(Error::Bug)?
            .source()
            .add(&input)?;
        loop {
            let mut ready = Video::empty();
            match self
                .graph
                .get("out")
                .ok_or(Error::Bug)?
                .sink()
                .frame(&mut ready)
            {
                Ok(()) => {
                    ready.set_pts(Some(at));
                    self.send(ready, key, out)?;
                }
                Err(e) if drained(&e) => return Ok(()),
                Err(e) => return Err(e),
            }
        }
    }

    pub fn repeat(&mut self, at: i64, key: bool, out: &mut dyn FnMut(Packet)) -> Result<(), Error> {
        let Some(last) = &self.last else {
            return Ok(());
        };
        let mut again = share(last);
        again.set_pts(Some(at));
        self.send(again, key, out)
    }

    fn send(
        &mut self,
        mut picture: Video,
        key: bool,
        out: &mut dyn FnMut(Packet),
    ) -> Result<(), Error> {
        picture.set_kind(if key {
            picture::Type::I
        } else {
            picture::Type::None
        });
        picture.set_color_space(self.colors);
        picture.set_color_range(color::Range::MPEG);
        let encoder = self.encoder.as_mut().ok_or(Error::Bug)?;
        encoder.send_frame(&picture)?;
        self.fed = true;
        self.last = Some(picture);
        self.receive(out)
    }

    fn receive(&mut self, out: &mut dyn FnMut(Packet)) -> Result<(), Error> {
        let encoder = self.encoder.as_mut().ok_or(Error::Bug)?;
        loop {
            let mut packet = Packet::empty();
            match encoder.receive_packet(&mut packet) {
                Ok(()) => out(packet),
                Err(e) if drained(&e) => return Ok(()),
                Err(e) => return Err(e),
            }
        }
    }

    pub fn finish(&mut self, out: &mut dyn FnMut(Packet)) -> Result<(), Error> {
        // FFmpeg crashes when an encoder that never saw a picture is flushed
        if self.fed {
            self.fed = false;
            self.encoder.as_mut().ok_or(Error::Bug)?.send_eof()?;
            self.receive(out)?;
        }
        Ok(())
    }

    /// Sends one real picture through and looks at the colors that come out. Some drivers ignore
    /// the requested color matrix, then the file is labelled with the one they used.
    pub fn prove(&mut self) -> Result<()> {
        let mut plain = Video::new(
            Pixel::BGRZ,
            self.look.size.0 as u32,
            self.look.size.1 as u32,
        );
        for pixel in plain.data_mut(0).as_chunks_mut::<4>().0 {
            *pixel = [TEST[2], TEST[1], TEST[0], 255];
        }
        let sample = converted(&plain, self.look.format)?;
        let picture = match &self.pool {
            Some(pool) => {
                let mut on_card = pool.picture()?;
                device::transfer(&mut on_card, &sample)
                    .context("the card did not take a test picture")?;
                on_card
            }
            None => sample,
        };
        if let Some(Overlay { shape: (w, h), .. }) = self.goal.camera {
            let mut blue = Video::new(Pixel::BGRA, w as u32, h as u32);
            for pixel in blue.data_mut(0).as_chunks_mut::<4>().0 {
                *pixel = [255, 0, 0, 255];
            }
            self.show_camera(&blue)?;
        }
        let mut packets = 0;
        self.encode(&picture, 0, true, &mut |_| packets += 1)?;
        let seen = share(
            self.last
                .as_ref()
                .context("the picture did not come through")?,
        );
        self.finish(&mut |_| packets += 1)?;
        ensure!(packets > 0, "the encoder returned nothing");
        self.last = None;
        self.camera_picture = None;
        let system = if unsafe { (*seen.as_ptr()).hw_frames_ctx.is_null() } {
            seen
        } else {
            let mut copy = Video::empty();
            device::transfer(&mut copy, &seen).context("the test picture did not come back")?;
            copy
        };
        self.colors = matrix_of(&system, self.goal.camera.as_ref().map(|o| &o.place))?;
        self.encoder = None;
        self.encoder = Some(self.open_encoder()?);
        Ok(())
    }

    pub fn quicken(&mut self) -> Result<()> {
        self.encoder = None;
        self.quick = true;
        self.encoder = Some(self.open_encoder().or_else(|_| self.open_plain())?);
        Ok(())
    }

    fn open_plain(&mut self) -> Result<encoder::video::Encoder> {
        self.quick = false;
        let opened = self.open_encoder();
        self.quick = true;
        opened
    }
}

const TEST: [u8; 3] = [200, 100, 20];

pub fn converted(picture: &Video, to: Pixel) -> Result<Video> {
    let (w, h) = (picture.width(), picture.height());
    let mut scaler =
        scaling::Context::get(picture.format(), w, h, to, w, h, scaling::Flags::BICUBIC)?;
    unsafe {
        let bt709 = sws_getCoefficients(SWS_CS_ITU709);
        sws_setColorspaceDetails(scaler.as_mut_ptr(), bt709, 1, bt709, 0, 0, 1 << 16, 1 << 16);
    }
    let mut out = Video::empty();
    scaler.run(picture, &mut out)?;
    Ok(out)
}

fn matrix_of(picture: &Video, camera: Option<&Rect>) -> Result<color::Space> {
    let (w, h) = (picture.width() as i32, picture.height() as i32);
    let (x, y) = [
        (w / 16, h / 16),
        (w * 15 / 16, h / 16),
        (w / 16, h * 15 / 16),
        (w * 15 / 16, h * 15 / 16),
    ]
    .into_iter()
    .find(|(x, y)| {
        camera.is_none_or(|c| *x < c.x || *x >= c.x + c.w || *y < c.y || *y >= c.y + c.h)
    })
    .unwrap_or((w / 2, h / 2));
    let at = |plane: usize, x: i32, y: i32| {
        f64::from(picture.data(plane)[y as usize * picture.stride(plane) + x as usize])
    };
    let seen = match picture.format() {
        Pixel::NV12 => [
            at(0, x, y),
            at(1, x / 2 * 2, y / 2),
            at(1, x / 2 * 2 + 1, y / 2),
        ],
        Pixel::YUV420P => [at(0, x, y), at(1, x / 2, y / 2), at(2, x / 2, y / 2)],
        Pixel::YUV444P => [at(0, x, y), at(1, x, y), at(2, x, y)],
        #[cfg(ffmpeg_6_0)]
        Pixel::VUYX => [at(0, x * 4 + 2, y), at(0, x * 4 + 1, y), at(0, x * 4, y)],
        other => bail!("unexpected {other:?} picture"),
    };
    for (space, kr, kb) in [
        (color::Space::BT709, 0.2126, 0.0722),
        (color::Space::SMPTE170M, 0.299, 0.114),
    ] {
        let [r, g, b] = TEST.map(|v| f64::from(v) / 255.);
        let y = kr * r + (1. - kr - kb) * g + kb * b;
        let expected = [
            16. + 219. * y,
            128. + 224. * (b - y) / (2. * (1. - kb)),
            128. + 224. * (r - y) / (2. * (1. - kr)),
        ];
        if seen.iter().zip(expected).all(|(a, b)| (a - b).abs() < 3.) {
            return Ok(space);
        }
    }
    bail!("the encoder's colors are wrong ({seen:?})")
}

pub fn parameter_sets(header: &[u8]) -> Vec<&[u8]> {
    let mut starts: Vec<usize> = header
        .windows(3)
        .enumerate()
        .filter(|(_, w)| *w == [0, 0, 1])
        .map(|(i, _)| i + 3)
        .collect();
    starts.push(header.len() + 3);
    starts
        .windows(2)
        .map(|w| {
            let mut unit = &header[w[0]..w[1] - 3];
            while let [rest @ .., 0] = unit {
                unit = rest;
            }
            unit
        })
        .filter(|unit| unit.first().is_some_and(|b| b & 0x1f != 6))
        .collect()
}
