// Modified for Solar from wl-screenrec 0.3.3 (Apache-2.0, see ../LICENSE).
use std::{
    collections::{HashMap, VecDeque},
    ffi::c_void,
    os::fd::{AsFd, AsRawFd, BorrowedFd, FromRawFd, OwnedFd},
    path::PathBuf,
    ptr::null_mut,
    sync::{
        Arc,
        atomic::{AtomicBool, Ordering},
    },
};

use anyhow::{Context, Result, anyhow, bail, ensure};
use drm::{
    buffer::DrmFourcc,
    node::{DrmNode, NodeType},
};
use ffmpeg_next::{ffi::*, format::Pixel, frame::Video};
use log::{info, warn};
use wayland_client::{
    Connection, Dispatch, EventQueue, Proxy, QueueHandle, WEnum, delegate_noop,
    event_created_child,
    globals::{GlobalList, GlobalListContents, registry_queue_init},
    protocol::{
        wl_buffer::WlBuffer,
        wl_output::{self, Transform, WlOutput},
        wl_registry::{self, WlRegistry},
        wl_shm::{self, WlShm},
        wl_shm_pool::WlShmPool,
    },
};
use wayland_protocols::{
    ext::{
        foreign_toplevel_list::v1::client::{
            ext_foreign_toplevel_handle_v1::{self, ExtForeignToplevelHandleV1},
            ext_foreign_toplevel_list_v1::{self, ExtForeignToplevelListV1},
        },
        image_capture_source::v1::client::{
            ext_foreign_toplevel_image_capture_source_manager_v1::ExtForeignToplevelImageCaptureSourceManagerV1,
            ext_image_capture_source_v1::ExtImageCaptureSourceV1,
            ext_output_image_capture_source_manager_v1::ExtOutputImageCaptureSourceManagerV1,
        },
        image_copy_capture::v1::client::{
            ext_image_copy_capture_frame_v1::{self, ExtImageCopyCaptureFrameV1, FailureReason},
            ext_image_copy_capture_manager_v1::{ExtImageCopyCaptureManagerV1, Options},
            ext_image_copy_capture_session_v1::{self, ExtImageCopyCaptureSessionV1},
        },
    },
    wp::linux_dmabuf::zv1::client::{
        zwp_linux_buffer_params_v1::{self, ZwpLinuxBufferParamsV1},
        zwp_linux_dmabuf_feedback_v1::{self, ZwpLinuxDmabufFeedbackV1},
        zwp_linux_dmabuf_v1::ZwpLinuxDmabufV1,
    },
    xdg::xdg_output::zv1::client::{
        zxdg_output_manager_v1::ZxdgOutputManagerV1,
        zxdg_output_v1::{self, ZxdgOutputV1},
    },
};
use wayland_protocols_wlr::screencopy::v1::client::{
    zwlr_screencopy_frame_v1::{self, ZwlrScreencopyFrameV1},
    zwlr_screencopy_manager_v1::ZwlrScreencopyManagerV1,
};

use crate::{
    clock::{self, MS},
    device::{Pool, exported, pixel},
    options::Source,
    pipeline::Look,
    shape::{Rect, transpose_if_transform_transposed},
    studio::{Offer, Studio},
};

#[derive(Clone, Debug)]
pub struct Output {
    wl: WlOutput,
    global: u32,
    pub name: String,
    pub place: Rect,
    pub mode: (i32, i32),
    /// In thousandths of a hertz.
    pub refresh: i32,
    scale: i32,
    transform: Transform,
}

impl Output {
    fn known(&self) -> bool {
        !self.name.is_empty() && self.mode.0 > 0 && self.place.w > 0
    }

    pub fn pixels(&self) -> (i32, i32) {
        transpose_if_transform_transposed(self.mode, self.transform)
    }

    pub fn scale(&self) -> f64 {
        f64::from(self.pixels().0) / f64::from(self.place.w.max(1))
    }
}

#[derive(Clone, Debug)]
pub struct Window {
    handle: ExtForeignToplevelHandleV1,
    pub id: String,
    pub title: String,
    pub app: String,
}

#[derive(Clone, Default)]
struct Wants {
    size: (i32, i32),
    device: Option<PathBuf>,
    shared: Vec<(DrmFourcc, Vec<u64>)>,
    plain: Vec<(u32, Option<i32>)>,
}

#[derive(Default)]
struct Copy {
    time: Option<i64>,
    ready: bool,
    failed: Option<Option<FailureReason>>,
    transform: Option<Transform>,
    offered: bool,
    upside_down: bool,
}

#[derive(Default)]
struct World {
    outputs: Vec<Output>,
    windows: Vec<Window>,
    xdg: Option<ZxdgOutputManagerV1>,
    device: Option<PathBuf>,
    collecting: Wants,
    wants: Option<Wants>,
    changes: u32,
    stopped: bool,
    copies: [Copy; LANES],
}

const LANES: usize = 3;

fn render_node(device: &[u8]) -> Option<PathBuf> {
    let id = libc::dev_t::from_ne_bytes(device.try_into().ok()?);
    DrmNode::from_dev_id(id)
        .ok()?
        .node_with_type(NodeType::Render)?
        .ok()?
        .dev_path()
}

impl World {
    fn add_output(
        &mut self,
        registry: &WlRegistry,
        global: u32,
        version: u32,
        qh: &QueueHandle<Self>,
    ) {
        let wl: WlOutput = registry.bind(global, version.min(4), qh, ());
        if let Some(xdg) = &self.xdg {
            xdg.get_xdg_output(&wl, qh, wl.clone());
        }
        self.outputs.push(Output {
            wl,
            global,
            name: String::new(),
            place: Rect::new((0, 0), (0, 0)),
            mode: (0, 0),
            refresh: 0,
            scale: 1,
            transform: Transform::Normal,
        });
    }

    fn output(&mut self, wl: &WlOutput) -> Option<&mut Output> {
        self.outputs.iter_mut().find(|o| o.wl == *wl)
    }
}

impl Dispatch<WlRegistry, GlobalListContents> for World {
    fn event(
        world: &mut Self,
        registry: &WlRegistry,
        event: wl_registry::Event,
        _: &GlobalListContents,
        _: &Connection,
        qh: &QueueHandle<Self>,
    ) {
        match event {
            wl_registry::Event::Global {
                name,
                interface,
                version,
            } if interface == WlOutput::interface().name => {
                world.add_output(registry, name, version, qh)
            }
            wl_registry::Event::GlobalRemove { name } => world.outputs.retain(|o| o.global != name),
            _ => {}
        }
    }
}

impl Dispatch<WlOutput, ()> for World {
    fn event(
        world: &mut Self,
        wl: &WlOutput,
        event: wl_output::Event,
        (): &(),
        _: &Connection,
        _: &QueueHandle<Self>,
    ) {
        let without_xdg = world.xdg.is_none();
        let Some(o) = world.output(wl) else {
            return;
        };
        match event {
            wl_output::Event::Geometry {
                x, y, transform, ..
            } => {
                if let WEnum::Value(transform) = transform {
                    o.transform = transform;
                }
                if without_xdg {
                    (o.place.x, o.place.y) = (x, y);
                }
            }
            wl_output::Event::Mode {
                flags,
                width,
                height,
                refresh,
            } => {
                if matches!(flags, WEnum::Value(f) if f.contains(wl_output::Mode::Current)) {
                    o.mode = (width, height);
                    o.refresh = refresh;
                }
            }
            wl_output::Event::Scale { factor } => o.scale = factor.max(1),
            wl_output::Event::Name { name } => o.name = name,
            wl_output::Event::Done if without_xdg => {
                let (w, h) = o.pixels();
                (o.place.w, o.place.h) = (w / o.scale, h / o.scale);
            }
            _ => {}
        }
    }
}

impl Dispatch<ZxdgOutputV1, WlOutput> for World {
    fn event(
        world: &mut Self,
        _: &ZxdgOutputV1,
        event: zxdg_output_v1::Event,
        wl: &WlOutput,
        _: &Connection,
        _: &QueueHandle<Self>,
    ) {
        let Some(o) = world.output(wl) else {
            return;
        };
        match event {
            zxdg_output_v1::Event::LogicalPosition { x, y } => (o.place.x, o.place.y) = (x, y),
            zxdg_output_v1::Event::LogicalSize { width, height } => {
                (o.place.w, o.place.h) = (width, height)
            }
            zxdg_output_v1::Event::Name { name } if o.name.is_empty() => o.name = name,
            _ => {}
        }
    }
}

impl Dispatch<ExtForeignToplevelListV1, ()> for World {
    fn event(
        world: &mut Self,
        _: &ExtForeignToplevelListV1,
        event: ext_foreign_toplevel_list_v1::Event,
        (): &(),
        _: &Connection,
        _: &QueueHandle<Self>,
    ) {
        if let ext_foreign_toplevel_list_v1::Event::Toplevel { toplevel } = event {
            world.windows.push(Window {
                handle: toplevel,
                id: String::new(),
                title: String::new(),
                app: String::new(),
            });
        }
    }

    event_created_child!(World, ExtForeignToplevelListV1, [
        ext_foreign_toplevel_list_v1::EVT_TOPLEVEL_OPCODE => (ExtForeignToplevelHandleV1, ()),
    ]);
}

impl Dispatch<ExtForeignToplevelHandleV1, ()> for World {
    fn event(
        world: &mut Self,
        handle: &ExtForeignToplevelHandleV1,
        event: ext_foreign_toplevel_handle_v1::Event,
        (): &(),
        _: &Connection,
        _: &QueueHandle<Self>,
    ) {
        use ext_foreign_toplevel_handle_v1::Event;
        if let Event::Closed = event {
            world.windows.retain(|w| w.handle != *handle);
            return;
        }
        let Some(w) = world.windows.iter_mut().find(|w| w.handle == *handle) else {
            return;
        };
        match event {
            Event::Identifier { identifier } => w.id = identifier,
            Event::Title { title } => w.title = title,
            Event::AppId { app_id } => w.app = app_id,
            _ => {}
        }
    }
}

impl Dispatch<ZwpLinuxDmabufFeedbackV1, ()> for World {
    fn event(
        world: &mut Self,
        _: &ZwpLinuxDmabufFeedbackV1,
        event: zwp_linux_dmabuf_feedback_v1::Event,
        (): &(),
        _: &Connection,
        _: &QueueHandle<Self>,
    ) {
        if let zwp_linux_dmabuf_feedback_v1::Event::MainDevice { device } = event {
            world.device = render_node(&device);
        }
    }
}

impl Dispatch<ExtImageCopyCaptureSessionV1, usize> for World {
    fn event(
        world: &mut Self,
        _: &ExtImageCopyCaptureSessionV1,
        event: ext_image_copy_capture_session_v1::Event,
        lane: &usize,
        _: &Connection,
        _: &QueueHandle<Self>,
    ) {
        use ext_image_copy_capture_session_v1::Event;
        if *lane > 0 {
            return;
        }
        match event {
            Event::BufferSize { width, height } => {
                world.collecting.size = (width as i32, height as i32)
            }
            Event::ShmFormat {
                format: WEnum::Value(format),
            } => world.collecting.plain.push((format.into(), None)),
            Event::DmabufDevice { device } => world.collecting.device = render_node(&device),
            Event::DmabufFormat { format, modifiers } => {
                if let Ok(fourcc) = DrmFourcc::try_from(format) {
                    let modifiers = modifiers
                        .as_chunks::<8>()
                        .0
                        .iter()
                        .map(|b| u64::from_ne_bytes(*b))
                        .collect();
                    world.collecting.shared.push((fourcc, modifiers));
                }
            }
            Event::Done => {
                world.wants = Some(std::mem::take(&mut world.collecting));
                world.changes += 1;
            }
            Event::Stopped => world.stopped = true,
            _ => {}
        }
    }
}

fn stamp(hi: u32, lo: u32, nanos: u32) -> i64 {
    let seconds = (i64::from(hi) << 32) + i64::from(lo);
    clock::from_stamp(seconds.saturating_mul(1_000_000) + i64::from(nanos) / 1000)
}

impl Dispatch<ExtImageCopyCaptureFrameV1, usize> for World {
    fn event(
        world: &mut Self,
        _: &ExtImageCopyCaptureFrameV1,
        event: ext_image_copy_capture_frame_v1::Event,
        lane: &usize,
        _: &Connection,
        _: &QueueHandle<Self>,
    ) {
        use ext_image_copy_capture_frame_v1::Event;
        let copy = &mut world.copies[*lane];
        match event {
            Event::Transform {
                transform: WEnum::Value(transform),
            } => copy.transform = Some(transform),
            Event::PresentationTime {
                tv_sec_hi,
                tv_sec_lo,
                tv_nsec,
            } => copy.time = Some(stamp(tv_sec_hi, tv_sec_lo, tv_nsec)),
            Event::Ready => copy.ready = true,
            Event::Failed { reason } => {
                copy.failed = Some(match reason {
                    WEnum::Value(reason) => Some(reason),
                    WEnum::Unknown(_) => None,
                });
            }
            _ => {}
        }
    }
}

impl Dispatch<ZwlrScreencopyFrameV1, usize> for World {
    fn event(
        world: &mut Self,
        _: &ZwlrScreencopyFrameV1,
        event: zwlr_screencopy_frame_v1::Event,
        lane: &usize,
        _: &Connection,
        _: &QueueHandle<Self>,
    ) {
        use zwlr_screencopy_frame_v1::Event;
        let copy = &mut world.copies[*lane];
        match event {
            Event::Buffer {
                format: WEnum::Value(format),
                width,
                height,
                stride,
            } => {
                world.collecting.size = (width as i32, height as i32);
                world
                    .collecting
                    .plain
                    .push((format.into(), Some(stride as i32)));
            }
            Event::LinuxDmabuf {
                format,
                width,
                height,
            } => {
                if let Ok(fourcc) = DrmFourcc::try_from(format) {
                    world.collecting.size = (width as i32, height as i32);
                    world.collecting.shared.push((fourcc, vec![0]));
                }
            }
            Event::BufferDone => {
                copy.offered = true;
                let mut wants = std::mem::take(&mut world.collecting);
                wants.device = world.device.clone();
                if world.wants.as_ref().is_none_or(|w| w.size != wants.size) {
                    world.changes += 1;
                }
                world.wants = Some(wants);
            }
            Event::Flags {
                flags: WEnum::Value(flags),
            } => copy.upside_down = flags.contains(zwlr_screencopy_frame_v1::Flags::YInvert),
            Event::Ready {
                tv_sec_hi,
                tv_sec_lo,
                tv_nsec,
            } => {
                copy.time = Some(stamp(tv_sec_hi, tv_sec_lo, tv_nsec));
                copy.ready = true;
            }
            Event::Failed => copy.failed = Some(None),
            _ => {}
        }
    }
}

delegate_noop!(World: ignore WlBuffer);
delegate_noop!(World: ignore WlShm);
delegate_noop!(World: ignore WlShmPool);
delegate_noop!(World: ignore ZwpLinuxDmabufV1);
delegate_noop!(World: ignore ZwpLinuxBufferParamsV1);
delegate_noop!(World: ignore ZxdgOutputManagerV1);
delegate_noop!(World: ignore ExtImageCopyCaptureManagerV1);
delegate_noop!(World: ignore ExtImageCaptureSourceV1);
delegate_noop!(World: ignore ExtOutputImageCaptureSourceManagerV1);
delegate_noop!(World: ignore ExtForeignToplevelImageCaptureSourceManagerV1);
delegate_noop!(World: ignore ZwlrScreencopyManagerV1);

#[derive(Clone, Debug)]
pub enum Aim {
    Output(String, Option<Rect>),
    Window(String),
}

#[derive(Debug, PartialEq)]
pub enum End {
    Asked,
    WindowClosed,
}

pub struct Wayland {
    conn: Connection,
    queue: EventQueue<World>,
    qh: QueueHandle<World>,
    globals: GlobalList,
    world: World,
}

impl Wayland {
    pub fn connect() -> Result<Self> {
        let conn = Connection::connect_to_env()?;
        let (globals, mut queue) = registry_queue_init::<World>(&conn)?;
        let qh = queue.handle();
        let mut world = World {
            xdg: globals.bind(&qh, 1..=3, ()).ok(),
            ..Default::default()
        };
        for global in globals.contents().clone_list() {
            if global.interface == WlOutput::interface().name {
                world.add_output(globals.registry(), global.name, global.version, &qh);
            }
        }
        let _list: Result<ExtForeignToplevelListV1, _> = globals.bind(&qh, 1..=1, ());
        queue.roundtrip(&mut world)?;
        queue.roundtrip(&mut world)?;
        Ok(Self {
            conn,
            queue,
            qh,
            globals,
            world,
        })
    }

    fn has<I: Proxy>(&self) -> bool {
        self.globals
            .contents()
            .with_list(|l| l.iter().any(|g| g.interface == I::interface().name))
    }

    pub fn captures(&self) -> bool {
        (self.has::<ExtImageCopyCaptureManagerV1>()
            && self.has::<ExtOutputImageCaptureSourceManagerV1>())
            || self.has::<ZwlrScreencopyManagerV1>()
    }

    pub fn captures_windows(&self) -> bool {
        self.has::<ExtImageCopyCaptureManagerV1>()
            && self.has::<ExtForeignToplevelImageCaptureSourceManagerV1>()
    }

    pub fn outputs(&self) -> impl Iterator<Item = &Output> {
        self.world.outputs.iter().filter(|o| o.known())
    }

    pub fn windows(&self) -> &[Window] {
        &self.world.windows
    }

    pub fn aim(&self, source: &Source, screen: Option<&str>) -> Result<Aim> {
        let names = || {
            self.outputs()
                .map(|o| o.name.as_str())
                .collect::<Vec<_>>()
                .join(", ")
        };
        let find = |name: &str| {
            self.outputs().find(|o| o.name == name).with_context(|| {
                format!(
                    "There is no screen called {name}. Choose one of {}",
                    names()
                )
            })
        };
        match source {
            Source::Window(id) => {
                ensure!(
                    self.captures_windows(),
                    "This desktop shares windows only through its own dialog"
                );
                ensure!(
                    self.world.windows.iter().any(|w| w.id == *id),
                    "This window is closed. Choose another one"
                );
                Ok(Aim::Window(id.clone()))
            }
            Source::Region(r) => {
                let inside = |o: &&Output| {
                    let p = o.place;
                    r.x >= p.x && r.y >= p.y && r.x + r.w <= p.x + p.w && r.y + r.h <= p.y + p.h
                };
                let output = match screen {
                    Some(name) => Some(find(name)?).filter(inside),
                    None => self.outputs().find(inside),
                };
                let output = output.context("The selected monitor does not contain the region")?;
                let within = Rect {
                    x: r.x - output.place.x,
                    y: r.y - output.place.y,
                    ..*r
                };
                Ok(Aim::Output(output.name.clone(), Some(within)))
            }
            _ => {
                if let Some(name) = screen {
                    return Ok(Aim::Output(find(name)?.name.clone(), None));
                }
                let mut all = self.outputs();
                match (all.next(), all.next()) {
                    (Some(only), None) => Ok(Aim::Output(only.name.clone(), None)),
                    (Some(_), Some(_)) => {
                        bail!("There are several screens. Choose one of {}", names())
                    }
                    _ => bail!("No display available"),
                }
            }
        }
    }

    /// The fastest change this source can show, in thousandths of a hertz.
    pub fn refresh(&self, aim: &Aim) -> i32 {
        let of = |o: &Output| if o.refresh > 0 { o.refresh } else { 60_000 };
        match aim {
            Aim::Output(name, _) => self.outputs().find(|o| o.name == *name).map_or(60_000, of),
            Aim::Window(_) => self.outputs().map(of).max().unwrap_or(60_000),
        }
    }

    fn pump(&mut self, wait: i64) -> Result<()> {
        if self.queue.dispatch_pending(&mut self.world)? > 0 {
            return Ok(());
        }
        let _ = self.conn.flush();
        if let Some(reading) = self.queue.prepare_read() {
            let mut poll = libc::pollfd {
                fd: reading.connection_fd().as_raw_fd(),
                events: libc::POLLIN,
                revents: 0,
            };
            let time = libc::timespec {
                tv_sec: wait / 1_000_000_000,
                tv_nsec: wait % 1_000_000_000,
            };
            if unsafe { libc::ppoll(&mut poll, 1, &time, std::ptr::null()) } > 0 {
                reading.read()?;
            }
        }
        self.queue.dispatch_pending(&mut self.world)?;
        Ok(())
    }

    pub fn run(
        mut self,
        aim: &Aim,
        cursor: bool,
        studio: &Studio,
        stop: &AtomicBool,
        missing: &AtomicBool,
    ) -> Result<End> {
        loop {
            let ended = Grab::new(&mut self, aim, cursor, studio, stop)?.run()?;
            match ended {
                Some(end) => return Ok(end),
                None => {
                    let Aim::Output(name, _) = aim else {
                        return Ok(End::WindowClosed);
                    };
                    warn!("the screen {name} is gone, waiting for it");
                    missing.store(true, Ordering::Release);
                    while !self.outputs().any(|o| o.name == *name) {
                        if stop.load(Ordering::Acquire) {
                            return Ok(End::Asked);
                        }
                        self.pump(100 * MS)?;
                    }
                    info!("the screen {name} is back");
                    missing.store(false, Ordering::Release);
                }
            }
        }
    }
}

struct Sheet {
    buffer: WlBuffer,
    memory: Arc<Mapping>,
    stride: i32,
}

struct Mapping {
    at: *mut u8,
    length: usize,
}

unsafe impl Send for Mapping {}
unsafe impl Sync for Mapping {}

impl Drop for Mapping {
    fn drop(&mut self) {
        unsafe { libc::munmap(self.at.cast(), self.length) };
    }
}

impl Sheet {
    fn new(
        shm: &WlShm,
        format: u32,
        (w, h): (i32, i32),
        stride: i32,
        qh: &QueueHandle<World>,
    ) -> Result<Self> {
        let length = stride as usize * h as usize;
        let fd = unsafe {
            let fd = libc::memfd_create(c"solar".as_ptr(), libc::MFD_CLOEXEC);
            ensure!(fd >= 0, "no memory for pictures");
            OwnedFd::from_raw_fd(fd)
        };
        let at = unsafe {
            ensure!(
                libc::ftruncate(fd.as_raw_fd(), length as i64) == 0,
                "no memory for pictures"
            );
            libc::mmap(
                null_mut(),
                length,
                libc::PROT_READ | libc::PROT_WRITE,
                libc::MAP_SHARED,
                fd.as_raw_fd(),
                0,
            )
        };
        ensure!(at != libc::MAP_FAILED, "no memory for pictures");
        let memory = Arc::new(Mapping {
            at: at.cast(),
            length,
        });
        let pool = shm.create_pool(fd.as_fd(), length as i32, qh, ());
        let format =
            wl_shm::Format::try_from(format).map_err(|()| anyhow!("unknown picture format"))?;
        let buffer = pool.create_buffer(0, w, h, stride, format, qh, ());
        pool.destroy();
        Ok(Self {
            buffer,
            memory,
            stride,
        })
    }

    fn free(&self) -> bool {
        Arc::strong_count(&self.memory) == 1
    }

    fn picture(&self, format: Pixel, (w, h): (i32, i32), upside_down: bool) -> Video {
        unsafe extern "C" fn release(owner: *mut c_void, _: *mut u8) {
            drop(unsafe { Arc::from_raw(owner as *const Mapping) });
        }
        let mut picture = Video::empty();
        unsafe {
            let f = &mut *picture.as_mut_ptr();
            f.format = AVPixelFormat::from(format) as i32;
            (f.width, f.height) = (w, h);
            let owner = Arc::into_raw(self.memory.clone()) as *mut c_void;
            f.buf[0] =
                av_buffer_create(self.memory.at, self.memory.length, Some(release), owner, 0);
            if upside_down {
                f.data[0] = self.memory.at.add(self.stride as usize * (h as usize - 1));
                f.linesize[0] = -self.stride;
            } else {
                f.data[0] = self.memory.at;
                f.linesize[0] = self.stride;
            }
        }
        picture
    }
}

impl Drop for Sheet {
    fn drop(&mut self) {
        self.buffer.destroy();
    }
}

enum Memory {
    Card {
        pool: Arc<Pool>,
        fourcc: DrmFourcc,
        buffers: HashMap<usize, WlBuffer>,
    },
    Plain {
        format: u32,
        pixels: Pixel,
        stride: i32,
        sheets: Vec<Sheet>,
    },
}

enum Protocol {
    Copy {
        manager: ExtImageCopyCaptureManagerV1,
        source: ExtImageCaptureSourceV1,
        sessions: Vec<ExtImageCopyCaptureSessionV1>,
    },
    Wlr {
        manager: ZwlrScreencopyManagerV1,
        output: WlOutput,
        copied: bool,
    },
}

enum Frame {
    Copy(ExtImageCopyCaptureFrameV1),
    Wlr(ZwlrScreencopyFrameV1),
}

impl Frame {
    fn destroy(self) {
        match self {
            Self::Copy(f) => f.destroy(),
            Self::Wlr(f) => f.destroy(),
        }
    }
}

struct Flight {
    lane: usize,
    frame: Option<Frame>,
    picture: Option<Video>,
    generation: u32,
}

struct Grab<'a> {
    way: &'a mut Wayland,
    aim: &'a Aim,
    studio: &'a Studio,
    stop: &'a AtomicBool,
    cursor: bool,
    protocol: Protocol,
    dmabuf: Option<ZwpLinuxDmabufV1>,
    shm: WlShm,
    memory: Option<Memory>,
    size: (i32, i32),
    transform: Transform,
    generation: u32,
    changes: u32,
    flights: VecDeque<Flight>,
    due: i64,
    interval: i64,
    failures: u32,
    trouble: Option<i64>,
    starved: Option<i64>,
}

impl<'a> Grab<'a> {
    fn new(
        way: &'a mut Wayland,
        aim: &'a Aim,
        cursor: bool,
        studio: &'a Studio,
        stop: &'a AtomicBool,
    ) -> Result<Self> {
        way.world.wants = None;
        way.world.collecting = Wants::default();
        way.world.stopped = false;
        way.world.copies = Default::default();
        let qh = way.qh.clone();
        let output = match aim {
            Aim::Output(name, _) => way.outputs().find(|o| o.name == *name).cloned(),
            Aim::Window(_) => None,
        };
        let copying = way.has::<ExtImageCopyCaptureManagerV1>()
            && (output.is_none() || way.has::<ExtOutputImageCaptureSourceManagerV1>())
            && (output.is_none() || std::env::var("SOLAR_CAPTURE").as_deref() != Ok("wlr"));
        let protocol = if copying {
            let source = match &output {
                Some(o) => {
                    let sources: ExtOutputImageCaptureSourceManagerV1 =
                        way.globals.bind(&qh, 1..=1, ())?;
                    let source = sources.create_source(&o.wl, &qh, ());
                    sources.destroy();
                    source
                }
                None => {
                    let Aim::Window(id) = aim else {
                        bail!("The screen is gone");
                    };
                    let window = way.world.windows.iter().find(|w| w.id == *id);
                    let window = window.context("This window is closed. Choose another one")?;
                    let sources: ExtForeignToplevelImageCaptureSourceManagerV1 =
                        way.globals.bind(&qh, 1..=1, ())?;
                    let source = sources.create_source(&window.handle, &qh, ());
                    sources.destroy();
                    source
                }
            };
            Protocol::Copy {
                manager: way.globals.bind(&qh, 1..=1, ())?,
                source,
                sessions: Vec::new(),
            }
        } else {
            Protocol::Wlr {
                manager: way
                    .globals
                    .bind(&qh, 1..=3, ())
                    .context("This desktop has no direct screen capture")?,
                output: output.as_ref().context("The screen is gone")?.wl.clone(),
                copied: false,
            }
        };
        let dmabuf: Option<ZwpLinuxDmabufV1> = way.globals.bind(&qh, 3..=4, ()).ok();
        if let (Protocol::Wlr { .. }, Some(dmabuf)) = (&protocol, &dmabuf)
            && dmabuf.version() >= 4
        {
            dmabuf.get_default_feedback(&qh, ());
            way.queue.roundtrip(&mut way.world)?;
        }
        let refresh = way.refresh(aim);
        let slowest = 1_000_000_000 / i64::from(studio.fps());
        Ok(Self {
            shm: way.globals.bind(&qh, 1..=1, ())?,
            transform: output.map_or(Transform::Normal, |o| o.transform),
            changes: way.world.changes,
            way,
            aim,
            studio,
            stop,
            cursor,
            protocol,
            dmabuf,
            memory: None,
            size: (0, 0),
            generation: 0,
            flights: VecDeque::new(),
            due: 0,
            interval: (slowest - 1_000_000_000_000 / i64::from(refresh.max(1))).max(0),
            failures: 0,
            trouble: None,
            starved: None,
        })
    }

    fn run(mut self) -> Result<Option<End>> {
        let ended = self.work();
        for flight in self.flights.drain(..) {
            flight.frame.into_iter().for_each(Frame::destroy);
        }
        if let Some(Memory::Card { buffers, .. }) = self.memory.take() {
            buffers.into_values().for_each(|b| b.destroy());
        }
        match &self.protocol {
            Protocol::Copy {
                manager,
                source,
                sessions,
            } => {
                sessions
                    .iter()
                    .for_each(ExtImageCopyCaptureSessionV1::destroy);
                source.destroy();
                manager.destroy();
            }
            Protocol::Wlr { manager, .. } => manager.destroy(),
        }
        if let Some(dmabuf) = &self.dmabuf {
            dmabuf.destroy();
        }
        let _ = self.way.conn.flush();
        ended
    }

    fn source_exists(&self) -> bool {
        match self.aim {
            Aim::Output(name, _) => self.way.outputs().any(|o| o.name == *name),
            Aim::Window(id) => self.way.world.windows.iter().any(|w| w.id == *id),
        }
    }

    fn work(&mut self) -> Result<Option<End>> {
        let begun = clock::now();
        if let Protocol::Copy {
            manager,
            source,
            sessions,
        } = &mut self.protocol
        {
            sessions.push(manager.create_session(source, options(self.cursor), &self.way.qh, 0));
        }
        loop {
            if self.stop.load(Ordering::Acquire) {
                return Ok(Some(End::Asked));
            }
            if !self.source_exists() {
                return Ok(None);
            }
            self.collect()?;
            if self.way.world.stopped {
                // The display's own farewell can come a moment later
                for _ in 0..20 {
                    self.way.pump(50 * MS)?;
                    if !self.source_exists() {
                        return Ok(None);
                    }
                }
                bail!("The screen capture stopped");
            }
            if let Protocol::Copy { .. } = &self.protocol {
                if self.way.world.wants.is_none() {
                    ensure!(
                        clock::now() - begun < 5_000 * MS,
                        "Solar could not capture this screen"
                    );
                    self.way.pump(100 * MS)?;
                    continue;
                }
                self.adapt()?;
            }
            let wait = self.launch()?;
            self.way.pump(wait)?;
        }
    }

    fn adapt(&mut self) -> Result<()> {
        let world = &self.way.world;
        let current = self.memory.is_some() && self.changes == world.changes && !self.studio.lost();
        if current {
            return Ok(());
        }
        self.changes = world.changes;
        let wants = world.wants.clone().context("no buffer sizes")?;
        ensure!(
            wants.size.0 > 0 && wants.size.1 > 0,
            "Solar could not capture this screen"
        );
        if let Some(Memory::Card { buffers, .. }) = self.memory.take() {
            buffers.into_values().for_each(|b| b.destroy());
        }
        self.size = wants.size;
        let seen = transpose_if_transform_transposed(wants.size, self.transform);
        let crop = self.crop(seen);
        if let (Some(node), Some(_)) = (&wants.device, &self.dmabuf)
            && !wants.shared.is_empty()
        {
            let offer = Offer {
                node: node.clone(),
                formats: wants.shared.clone(),
                size: wants.size,
                crop,
                transform: self.transform,
            };
            match self.studio.share(&offer) {
                Ok(shared) => {
                    self.generation = shared.generation;
                    self.memory = Some(Memory::Card {
                        pool: shared.pool,
                        fourcc: shared.fourcc,
                        buffers: HashMap::new(),
                    });
                    return Ok(());
                }
                Err(e) => info!("pictures go through ordinary memory: {e:#}"),
            }
        }
        let known = |code: u32| {
            let fourcc = match code {
                0 => DrmFourcc::Argb8888,
                1 => DrmFourcc::Xrgb8888,
                other => DrmFourcc::try_from(other).ok()?,
            };
            pixel(fourcc)
        };
        let (format, stride, pixels) = wants
            .plain
            .iter()
            .find_map(|(code, stride)| Some((*code, *stride, known(*code)?)))
            .context("Solar cannot read this screen's picture format")?;
        let look = Look {
            format: pixels,
            size: wants.size,
            crop,
            transform: self.transform,
        };
        self.generation = self.studio.copy(&look, wants.device.as_deref())?;
        self.memory = Some(Memory::Plain {
            format,
            pixels,
            stride: stride.unwrap_or(wants.size.0 * 4),
            sheets: Vec::new(),
        });
        Ok(())
    }

    fn crop(&self, (w, h): (i32, i32)) -> Rect {
        let whole = Rect::new((0, 0), (w, h));
        let Aim::Output(name, Some(r)) = self.aim else {
            return whole;
        };
        let Some(output) = self.way.outputs().find(|o| o.name == *name) else {
            return whole;
        };
        let scale = (
            f64::from(w) / f64::from(output.place.w),
            f64::from(h) / f64::from(output.place.h),
        );
        let at =
            |v: i32, scale: f64, most: i32| ((f64::from(v) * scale).round() as i32).clamp(0, most);
        let (x, y) = (at(r.x, scale.0, w - 1), at(r.y, scale.1, h - 1));
        let (right, bottom) = (at(r.x + r.w, scale.0, w), at(r.y + r.h, scale.1, h));
        Rect::new((x, y), ((right - x).max(1), (bottom - y).max(1)))
    }

    fn collect(&mut self) -> Result<()> {
        for i in 0..self.flights.len() {
            let lane = self.flights[i].lane;
            let copy = &mut self.way.world.copies[lane];
            if (copy.ready || copy.failed.is_some())
                && let Some(frame) = self.flights[i].frame.take()
            {
                frame.destroy();
            }
        }
        while let Some(first) = self.flights.front() {
            let copy = &self.way.world.copies[first.lane];
            if !copy.ready && copy.failed.is_none() {
                return Ok(());
            }
            let Some(flight) = self.flights.pop_front() else {
                return Ok(());
            };
            let copy = std::mem::take(&mut self.way.world.copies[flight.lane]);
            if let Some(reason) = copy.failed {
                self.failed(reason)?;
                continue;
            }
            self.failures = 0;
            self.trouble = None;
            let at = copy.time.unwrap_or_else(clock::now);
            if copy.transform.is_some_and(|t| t != self.transform) {
                self.transform = copy.transform.unwrap_or(Transform::Normal);
                self.changes = self.changes.wrapping_sub(1);
                continue;
            }
            if let Some(mut picture) = flight.picture {
                if copy.upside_down && matches!(self.memory, Some(Memory::Plain { .. })) {
                    unsafe {
                        let f = &mut *picture.as_mut_ptr();
                        f.data[0] =
                            f.data[0].offset(f.linesize[0] as isize * (f.height as isize - 1));
                        f.linesize[0] = -f.linesize[0];
                    }
                }
                self.studio.push(picture, at, flight.generation);
            }
        }
        Ok(())
    }

    fn failed(&mut self, reason: Option<FailureReason>) -> Result<()> {
        self.failures += 1;
        let now = clock::now();
        let since = *self.trouble.get_or_insert(now);
        match reason {
            Some(FailureReason::BufferConstraints) => {
                self.changes = self.changes.wrapping_sub(1);
            }
            Some(FailureReason::Stopped) => self.way.world.stopped = true,
            _ => {}
        }
        ensure!(
            now - since < 5_000 * MS || !self.source_exists(),
            "The screen capture stopped"
        );
        self.due = now + i64::from(self.failures.min(20)) * 5 * MS;
        Ok(())
    }

    fn launch(&mut self) -> Result<i64> {
        const IDLE: i64 = 100 * MS;
        if let Some(waiting) = self.flights.iter().position(|f| f.picture.is_none()) {
            let lane = self.flights[waiting].lane;
            if !self.way.world.copies[lane].offered || self.way.world.copies[lane].failed.is_some()
            {
                return Ok(IDLE);
            }
            self.adapt()?;
            let Some((picture, buffer)) = self.paper()? else {
                return Ok(4 * MS);
            };
            self.flights[waiting].picture = Some(picture);
            self.flights[waiting].generation = self.generation;
            if let (Some(Frame::Wlr(frame)), Protocol::Wlr { copied, .. }) =
                (&self.flights[waiting].frame, &mut self.protocol)
            {
                if *copied && frame.version() >= 2 {
                    frame.copy_with_damage(&buffer);
                } else {
                    frame.copy(&buffer);
                    *copied = true;
                }
            }
            return Ok(IDLE);
        }
        let copies = &self.way.world.copies;
        let pending = self.flights.iter().any(|f| copies[f.lane].time.is_none());
        let lanes = if let Protocol::Copy { .. } = &self.protocol {
            LANES
        } else {
            1
        };
        let free = (0..lanes).find(|l| self.flights.iter().all(|f| f.lane != *l));
        let (Some(lane), false) = (free, pending) else {
            return Ok(IDLE);
        };
        let now = clock::now();
        if now < self.due {
            return Ok((self.due - now).min(IDLE));
        }
        self.due = now + self.interval;
        let qh = self.way.qh.clone();
        if let Protocol::Wlr {
            manager, output, ..
        } = &self.protocol
        {
            let frame = manager.capture_output(self.cursor.into(), output, &qh, lane);
            self.way.world.copies[lane] = Copy::default();
            // Before version 3 nothing says that all offers were made
            self.way.world.copies[lane].offered = frame.version() < 3;
            self.flights.push_back(Flight {
                lane,
                frame: Some(Frame::Wlr(frame)),
                picture: None,
                generation: 0,
            });
            return Ok(IDLE);
        }
        let Some((picture, buffer)) = self.paper()? else {
            self.due = 0;
            return Ok(4 * MS);
        };
        let size = self.size;
        let Protocol::Copy {
            manager,
            source,
            sessions,
        } = &mut self.protocol
        else {
            return Ok(IDLE);
        };
        while sessions.len() <= lane {
            sessions.push(manager.create_session(
                source,
                options(self.cursor),
                &qh,
                sessions.len(),
            ));
        }
        let frame = sessions[lane].create_frame(&qh, lane);
        self.way.world.copies[lane] = Copy::default();
        frame.attach_buffer(&buffer);
        frame.damage_buffer(0, 0, size.0, size.1);
        frame.capture();
        self.flights.push_back(Flight {
            lane,
            frame: Some(Frame::Copy(frame)),
            picture: Some(picture),
            generation: self.generation,
        });
        Ok(IDLE)
    }

    fn paper(&mut self) -> Result<Option<(Video, WlBuffer)>> {
        let qh = self.way.qh.clone();
        let found = match self.memory.as_mut().context("no memory for pictures")? {
            Memory::Card {
                pool,
                fourcc,
                buffers,
            } => match pool.picture() {
                Ok(picture) => {
                    let id = unsafe {
                        let f = &*picture.as_ptr();
                        if f.data[0].is_null() {
                            f.data[3] as usize
                        } else {
                            f.data[0] as usize
                        }
                    };
                    let buffer = match buffers.get(&id) {
                        Some(buffer) => buffer.clone(),
                        None => {
                            let dmabuf = self.dmabuf.as_ref().context("no shared memory")?;
                            let made = import(dmabuf, &picture, pool.size, *fourcc, &qh)?;
                            buffers.insert(id, made.clone());
                            made
                        }
                    };
                    Some((picture, buffer))
                }
                Err(_) => None,
            },
            Memory::Plain {
                format,
                pixels,
                stride,
                sheets,
            } => {
                let free = match sheets.iter().position(Sheet::free) {
                    Some(free) => Some(free),
                    None if sheets.len() < 16 => {
                        sheets.push(Sheet::new(&self.shm, *format, self.size, *stride, &qh)?);
                        Some(sheets.len() - 1)
                    }
                    None => None,
                };
                free.map(|i| {
                    (
                        sheets[i].picture(*pixels, self.size, false),
                        sheets[i].buffer.clone(),
                    )
                })
            }
        };
        if found.is_some() {
            self.starved = None;
        } else if clock::now() - *self.starved.get_or_insert_with(clock::now) > 2_000 * MS {
            warn!("the encoder stopped returning pictures");
            self.starved = None;
            self.studio.give_up();
        }
        Ok(found)
    }
}

fn options(cursor: bool) -> Options {
    if cursor {
        Options::PaintCursors
    } else {
        Options::empty()
    }
}

fn import(
    dmabuf: &ZwpLinuxDmabufV1,
    picture: &Video,
    (w, h): (i32, i32),
    fourcc: DrmFourcc,
    qh: &QueueHandle<World>,
) -> Result<WlBuffer> {
    let (description, _open) = exported(picture)?;
    let params = dmabuf.create_params(qh, ());
    let layer = &description.layers[0];
    for (i, plane) in layer
        .planes
        .iter()
        .take(layer.nb_planes as usize)
        .enumerate()
    {
        let object = &description.objects[plane.object_index as usize];
        let fd = unsafe { BorrowedFd::borrow_raw(object.fd) };
        params.add(
            fd,
            i as u32,
            plane.offset as u32,
            plane.pitch as u32,
            (object.format_modifier >> 32) as u32,
            object.format_modifier as u32,
        );
    }
    let flags = zwp_linux_buffer_params_v1::Flags::empty();
    let buffer = params.create_immed(w, h, fourcc as u32, flags, qh, ());
    params.destroy();
    Ok(buffer)
}
