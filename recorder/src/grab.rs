use std::{ffi::CString, ptr::null_mut, sync::Once};

use anyhow::{Context, Result, ensure};
use ffmpeg_next::{Error, Packet, codec, decoder, ffi::*, format::context::Input, frame::Video};

use crate::device::check;

pub struct Grabber {
    input: Input,
    decoder: decoder::Video,
}

impl Grabber {
    pub fn open(
        kind: &str,
        address: &str,
        options: &[(&str, String)],
        patient: bool,
    ) -> Result<Self> {
        static DEVICES: Once = Once::new();
        DEVICES.call_once(|| unsafe { avdevice_register_all() });
        let name = CString::new(kind)?;
        let address = CString::new(address)?;
        unsafe {
            let format = av_find_input_format(name.as_ptr());
            ensure!(!format.is_null(), "FFmpeg was built without {kind}");
            let mut ctx = avformat_alloc_context();
            ensure!(!ctx.is_null(), "out of memory");
            if !patient {
                (*ctx).flags |= AVFMT_FLAG_NONBLOCK;
            }
            let mut set = null_mut();
            for (key, value) in options {
                let (key, value) = (CString::new(*key)?, CString::new(value.as_str())?);
                av_dict_set(&mut set, key.as_ptr(), value.as_ptr(), 0);
            }
            let opened = avformat_open_input(&mut ctx, address.as_ptr(), format, &mut set);
            av_dict_free(&mut set);
            check(opened)?;
            let input = Input::wrap(ctx);
            let stream = input.stream(0).context("the device sends no pictures")?;
            let decoder = codec::context::Context::from_parameters(stream.parameters())?
                .decoder()
                .video()?;
            Ok(Self { input, decoder })
        }
    }

    pub fn next(&mut self) -> Result<Option<Video>, Error> {
        let waiting = |e: &Error| {
            matches!(
                e,
                Error::Other {
                    errno: libc::EAGAIN
                }
            )
        };
        let mut packet = Packet::empty();
        match packet.read(&mut self.input) {
            Ok(()) => {}
            Err(e) if waiting(&e) => return Ok(None),
            Err(e) => return Err(e),
        }
        // A camera's first pictures can be damaged
        if self.decoder.send_packet(&packet).is_err() {
            return Ok(None);
        }
        let mut picture = Video::empty();
        match self.decoder.receive_frame(&mut picture) {
            Ok(()) => {
                let at = packet.pts().or(picture.pts());
                picture.set_pts(at);
                Ok(Some(picture))
            }
            Err(e) if waiting(&e) => Ok(None),
            Err(e) => Err(e),
        }
    }
}
