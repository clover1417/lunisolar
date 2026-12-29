use std::{
    cell::RefCell,
    collections::HashMap,
    io::Cursor,
    rc::Rc,
    sync::{
        atomic::{AtomicBool, Ordering},
        mpsc,
    },
    time::{Duration, Instant},
};

use crate::{
    clock,
    options::{Plan, Source},
    pipeline::Look,
    shape::Rect,
    studio::Studio,
    wayland::End,
};
use anyhow::{Context, Result, anyhow, bail, ensure};
use ffmpeg_next::{format::Pixel, frame::Video};
use futures_util::TryStreamExt;
use pipewire::{
    self as pw,
    properties::properties,
    spa,
    stream::{StreamBox, StreamFlags, StreamState},
};
use spa::param::{
    ParamType,
    format::{FormatProperties, MediaSubtype, MediaType},
    video::{VideoFormat, VideoInfoRaw},
};
use wayland_client::protocol::wl_output::Transform;
use zbus::{
    Connection, MatchRule, MessageStream, OwnedFd, OwnedObjectPath, OwnedVariant, Proxy, Variant,
};

const DESKTOP: &str = "org.freedesktop.portal.Desktop";
const PATH: &str = "/org/freedesktop/portal/desktop";
type Properties = HashMap<String, OwnedVariant>;

struct Share {
    _session: Connection,
    node: u32,
    fd: OwnedFd,
    origin: Option<(i32, i32)>,
    logical: Option<(i32, i32)>,
}

async fn answer(messages: &mut MessageStream, path: OwnedObjectPath) -> Result<Properties> {
    while let Some(msg) = messages.try_next().await? {
        if msg
            .header()
            .path()
            .is_some_and(|p| p.as_str() == path.as_str())
        {
            let (code, properties): (u32, Properties) = msg.body().deserialize()?;
            ensure!(code == 0, "Screen sharing was cancelled or unavailable");
            return Ok(properties);
        }
    }
    bail!("The screen sharing portal closed")
}

async fn connect(window: bool, cursor: bool) -> Result<Share> {
    let bus = Connection::session().await?;
    let api = Proxy::new(&bus, DESKTOP, PATH, "org.freedesktop.portal.ScreenCast").await?;
    let replies = MatchRule::builder()
        .msg_type(zbus::message::Type::Signal)
        .sender(DESKTOP)
        .interface("org.freedesktop.portal.Request")
        .member("Response")
        .build()?;
    let mut inbox = MessageStream::for_match_rule(replies, &bus, None).await?;
    let token = format!("solar_{}_{}", std::process::id(), clock::now());
    let options = HashMap::from([("session_handle_token", Variant::from(token.as_str()))]);
    let path = api.call("CreateSession", &(options,)).await?;
    let mut reply = answer(&mut inbox, path).await?;
    let handle = reply
        .remove("session_handle")
        .context("Missing desktop session")?;
    let session = OwnedObjectPath::try_from(String::try_from(handle)?)?;
    let types = api.get_property::<u32>("AvailableSourceTypes").await?;
    let kind = if window { 2u32 } else { 1 };
    ensure!(
        types & kind != 0,
        "The desktop does not share this type of source"
    );
    let modes = api
        .get_property::<u32>("AvailableCursorModes")
        .await
        .unwrap_or(1);
    let mode = if cursor && modes & 2 != 0 { 2u32 } else { 1 };
    let settings: HashMap<_, Variant> = HashMap::from([
        ("types", kind.into()),
        ("multiple", false.into()),
        ("cursor_mode", mode.into()),
    ]);
    let options = HashMap::<&str, Variant>::new();
    let path = api.call("SelectSources", &(&session, settings)).await?;
    answer(&mut inbox, path).await?;
    let path = api.call("Start", &(&session, "", &options)).await?;
    let mut reply = answer(&mut inbox, path).await?;
    let streams = reply.remove("streams").context("No screen was shared")?;
    let mut streams = Vec::<(u32, Properties)>::try_from(streams)?;
    let (node, mut details) = streams.pop().context("No screen was shared")?;
    let fd = api.call("OpenPipeWireRemote", &(session, options)).await?;
    Ok(Share {
        _session: bus,
        node,
        fd,
        origin: details.remove("position").and_then(|p| p.try_into().ok()),
        logical: details.remove("size").and_then(|p| p.try_into().ok()),
    })
}

fn crop(
    source: &Source,
    size: (i32, i32),
    origin: Option<(i32, i32)>,
    logical: Option<(i32, i32)>,
) -> Result<Rect> {
    let Source::Region(region) = source else {
        return Ok(Rect::new((0, 0), size));
    };
    let (x, y) = origin.unwrap_or_default();
    let (w, h) = logical.unwrap_or(size);
    ensure!(w > 0 && h > 0, "Unknown display size");
    let scale = |at: i32, base: i32, pixels: i32, logical: i32| {
        ((i64::from(at) - i64::from(base)) as f64 * f64::from(pixels) / f64::from(logical)).round()
            as i32
    };
    let start = (scale(region.x, x, size.0, w), scale(region.y, y, size.1, h));
    let (right, bottom) = region.bottom_right();
    let end = (scale(right, x, size.0, w), scale(bottom, y, size.1, h));
    ensure!(
        start.0 >= 0
            && start.1 >= 0
            && end.0 <= size.0
            && end.1 <= size.1
            && end.0 > start.0
            && end.1 > start.1,
        "Choose the display containing the region"
    );
    Ok(Rect::new(start, (end.0 - start.0, end.1 - start.1)))
}

fn frame(data: &mut spa::buffer::Data, format: &VideoInfoRaw) -> Result<Option<Video>> {
    if data.chunk().size() == 0
        || data
            .chunk()
            .flags()
            .contains(spa::buffer::ChunkFlags::CORRUPTED)
    {
        return Ok(None);
    }
    let (width, height) = (format.size().width, format.size().height);
    ensure!(
        width > 0 && height > 0 && width <= 16384 && height <= 16384,
        "Invalid screen size"
    );
    let pixel = match format.format() {
        VideoFormat::BGRx | VideoFormat::BGRA => Pixel::BGRZ,
        VideoFormat::RGBx | VideoFormat::RGBA => Pixel::RGBZ,
        _ => bail!("Unsupported desktop pixel format"),
    };
    let stride = usize::try_from(data.chunk().stride())?;
    let offset = data.chunk().offset() as usize;
    let length = data.chunk().size() as usize;
    let pixels = data
        .data()
        .context("Desktop did not provide readable pixels")?;
    let used = pixels
        .get(offset..offset + length)
        .context("Short screen buffer")?;
    let row = width as usize * 4;
    ensure!(
        stride >= row && (height as usize - 1) * stride + row <= used.len(),
        "Invalid screen stride"
    );
    let mut picture = Video::new(pixel, width, height);
    let target = picture.stride(0);
    for (out, input) in picture
        .data_mut(0)
        .chunks_mut(target)
        .zip(used.chunks(stride))
    {
        out[..row].copy_from_slice(&input[..row]);
    }
    Ok(Some(picture))
}

fn formats() -> Result<Vec<u8>> {
    let object = spa::pod::object!(
        spa::utils::SpaTypes::ObjectParamFormat,
        ParamType::EnumFormat,
        spa::pod::property!(FormatProperties::MediaType, Id, MediaType::Video),
        spa::pod::property!(FormatProperties::MediaSubtype, Id, MediaSubtype::Raw),
        spa::pod::property!(
            FormatProperties::VideoFormat,
            Choice,
            Enum,
            Id,
            VideoFormat::BGRx,
            VideoFormat::BGRx,
            VideoFormat::BGRA,
            VideoFormat::RGBx,
            VideoFormat::RGBA
        )
    );
    Ok(spa::pod::serialize::PodSerializer::serialize(
        Cursor::new(Vec::new()),
        &spa::pod::Value::Object(object),
    )
    .map_err(|_| anyhow!("Failed to prepare PipeWire video formats"))?
    .0
    .into_inner())
}

pub fn capture(plan: &Plan, studio: &Studio, stop: &AtomicBool) -> Result<End> {
    let window = matches!(plan.source, Source::Window(_));
    let cursor = plan.cursor;
    let (send, response) = mpsc::channel();
    std::thread::spawn(move || {
        let _ = send.send(zbus::block_on(connect(window, cursor)));
    });
    let share = loop {
        if stop.load(Ordering::Acquire) {
            return Ok(End::Asked);
        }
        match response.recv_timeout(Duration::from_millis(100)) {
            Ok(reply) => break reply.context("Could not share the screen")?,
            Err(mpsc::RecvTimeoutError::Timeout) => continue,
            Err(_) => bail!("The desktop portal stopped"),
        }
    };
    pw::init();
    let main = pw::main_loop::MainLoopRc::new(None)?;
    let ctx = pw::context::ContextRc::new(&main, None)?;
    let core = ctx.connect_fd_rc(share.fd.into(), None)?;
    let stream = StreamBox::new(
        &core,
        "Solar",
        properties! {
            *pw::keys::MEDIA_TYPE => "Video",
            *pw::keys::MEDIA_CATEGORY => "Capture",
            *pw::keys::MEDIA_ROLE => "Screen",
        },
    )?;
    let pending = Rc::new(RefCell::new(None));
    let latest = pending.clone();
    let _listener = stream
        .add_local_listener_with_user_data(VideoInfoRaw::default())
        .param_changed(|_, format, id, param| {
            if id == ParamType::Format.as_raw()
                && let Some(param) = param
            {
                let _ = format.parse(param);
            }
        })
        .process(move |stream, format| {
            let Some(mut buffer) = stream.dequeue_buffer() else {
                return;
            };
            let Some(data) = buffer.datas_mut().first_mut() else {
                return;
            };
            let at = clock::now();
            match frame(data, format) {
                Ok(None) => {}
                result => *latest.borrow_mut() = Some((at, result)),
            }
        })
        .register()?;
    let bytes = formats()?;
    let format = spa::pod::Pod::from_bytes(&bytes).context("Invalid video formats")?;
    stream.connect(
        spa::utils::Direction::Input,
        Some(share.node),
        StreamFlags::AUTOCONNECT | StreamFlags::MAP_BUFFERS,
        &mut [format],
    )?;
    let mut active = None;
    let started = Instant::now();
    while !stop.load(Ordering::Acquire) {
        main.loop_()
            .iterate(pw::loop_::Timeout::Finite(Duration::from_millis(50)));
        match stream.state() {
            StreamState::Unconnected => bail!("The desktop stopped sharing"),
            StreamState::Error(e) => bail!("The desktop stopped sharing: {e}"),
            _ => {}
        }
        ensure!(
            active.is_some() || started.elapsed() < Duration::from_secs(12),
            "The desktop did not send a picture"
        );
        if let Some((at, result)) = pending.take()
            && let Some(picture) = result?
        {
            let size = (picture.width() as i32, picture.height() as i32);
            let format = picture.format();
            let generation = match active {
                Some((known, pix, generation))
                    if known == size && pix == format && !studio.lost() =>
                {
                    generation
                }
                _ => {
                    let crop = crop(&plan.source, size, share.origin, share.logical)?;
                    let look = Look {
                        size,
                        format,
                        crop,
                        transform: Transform::Normal,
                    };
                    let generation = studio.copy(&look, None)?;
                    active = Some((size, format, generation));
                    generation
                }
            };
            studio.push(picture, at, generation);
        }
    }
    Ok(End::Asked)
}

#[cfg(test)]
mod test {
    use super::*;
    #[test]
    fn only_selected_pixels_of_shared_monitor() {
        let piece = Source::Region(Rect::new((-920, 40), (420, 824)));
        assert_eq!(
            crop(&piece, (1920, 1080), Some((-1536, 0)), Some((1536, 864))).unwrap(),
            Rect::new((770, 50), (525, 1030))
        );
        assert!(crop(&piece, (1920, 1080), Some((0, 0)), None).is_err());
    }
}
