// Modified for Solar from wl-screenrec 0.3.3 (Apache-2.0, see ../LICENSE).
use std::{
    ffi::{CString, c_char, c_void},
    fs, mem,
    path::{Path, PathBuf},
    pin::Pin,
    ptr::null_mut,
    sync::Mutex,
};

use anyhow::{Context, Result, anyhow, bail, ensure};
use ash::vk::{self, Handle};
use drm::buffer::DrmFourcc;
use ffmpeg_next::{
    Error,
    ffi::*,
    format::Pixel,
    frame::{self, Video},
};

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Kind {
    Vaapi,
    Vulkan,
}

pub fn nodes() -> Vec<PathBuf> {
    let mut found: Vec<_> = fs::read_dir("/dev/dri")
        .into_iter()
        .flatten()
        .flatten()
        .map(|e| e.path())
        .filter(|p| p.to_string_lossy().starts_with("/dev/dri/renderD"))
        .collect();
    found.sort();
    found
}

/// NVIDIA's own driver has no VA-API encoder. Everything else on Linux does.
pub fn is_nvidia(node: &Path) -> bool {
    let Some(name) = node.file_name() else {
        return false;
    };
    let driver = Path::new("/sys/class/drm").join(name).join("device/driver");
    fs::canonicalize(driver).is_ok_and(|p| p.ends_with("nvidia"))
}

pub fn pixel(fourcc: DrmFourcc) -> Option<Pixel> {
    Some(match fourcc {
        DrmFourcc::Xrgb8888 | DrmFourcc::Argb8888 => Pixel::BGRZ,
        DrmFourcc::Xbgr8888 | DrmFourcc::Abgr8888 => Pixel::RGBZ,
        DrmFourcc::Xrgb2101010 | DrmFourcc::Argb2101010 => Pixel::X2RGB10LE,
        DrmFourcc::Xbgr2101010 | DrmFourcc::Abgr2101010 => Pixel::X2BGR10LE,
        _ => return None,
    })
}

pub struct Device {
    ptr: *mut AVBufferRef,
    cuda: Mutex<*mut AVBufferRef>,
    pub kind: Kind,
}

unsafe impl Send for Device {}
unsafe impl Sync for Device {}

impl Device {
    pub fn open(kind: Kind, node: &Path) -> Result<Self> {
        let path = CString::new(node.to_string_lossy().as_bytes())?;
        let mut drm = null_mut();
        let mut ptr = null_mut();
        unsafe {
            check(av_hwdevice_ctx_create(
                &mut drm,
                AVHWDeviceType::AV_HWDEVICE_TYPE_DRM,
                path.as_ptr(),
                null_mut(),
                0,
            ))
            .with_context(|| format!("cannot open {}", node.display()))?;
            let mut options = null_mut();
            let wanted = match kind {
                Kind::Vaapi => AVHWDeviceType::AV_HWDEVICE_TYPE_VAAPI,
                Kind::Vulkan => {
                    // CUDA can only share pictures whose planes are separate images
                    av_dict_set(
                        &mut options,
                        c"disable_multiplane".as_ptr(),
                        c"1".as_ptr(),
                        0,
                    );
                    AVHWDeviceType::AV_HWDEVICE_TYPE_VULKAN
                }
            };
            let made = av_hwdevice_ctx_create_derived_opts(&mut ptr, wanted, drm, options, 0);
            av_dict_free(&mut options);
            av_buffer_unref(&mut drm);
            check(made).with_context(|| format!("no {kind:?} on {}", node.display()))?;
        }
        Ok(Self {
            ptr,
            cuda: Mutex::new(null_mut()),
            kind,
        })
    }

    pub fn cuda(&self) -> Result<*mut AVBufferRef> {
        let mut cuda = self.cuda.lock().unwrap();
        unsafe {
            if cuda.is_null() {
                let wanted = AVHWDeviceType::AV_HWDEVICE_TYPE_CUDA;
                check(av_hwdevice_ctx_create_derived(
                    &mut *cuda, wanted, self.ptr, 0,
                ))
                .context("the card has no CUDA")?;
            }
            Ok(av_buffer_ref(*cuda))
        }
    }

    pub fn reference(&self) -> *mut AVBufferRef {
        unsafe { av_buffer_ref(self.ptr) }
    }
}

impl Drop for Device {
    fn drop(&mut self) {
        unsafe {
            av_buffer_unref(self.cuda.get_mut().unwrap());
            av_buffer_unref(&mut self.ptr);
        }
    }
}

pub fn check(code: i32) -> Result<(), Error> {
    if code < 0 {
        Err(Error::from(code))
    } else {
        Ok(())
    }
}

pub fn share(frame: &Video) -> Video {
    let mut other = Video::empty();
    unsafe { av_frame_ref(other.as_mut_ptr(), frame.as_ptr()) };
    other
}

pub struct Pool {
    frames: *mut AVBufferRef,
    pub kind: Kind,
    pub size: (i32, i32),
    _chain: Option<Pin<Box<ImageChain>>>,
}

unsafe impl Send for Pool {}
unsafe impl Sync for Pool {}

impl Pool {
    pub fn new(
        device: &Device,
        format: Pixel,
        size: (i32, i32),
        count: i32,
        modifiers: &[u64],
    ) -> Result<Self> {
        unsafe {
            let mut frames = av_hwframe_ctx_alloc(device.ptr);
            ensure!(!frames.is_null(), "out of memory");
            let ctx = &mut *((*frames).data as *mut AVHWFramesContext);
            ctx.format = match device.kind {
                Kind::Vaapi => Pixel::VAAPI,
                Kind::Vulkan => Pixel::VULKAN,
            }
            .into();
            ctx.sw_format = format.into();
            ctx.width = size.0;
            ctx.height = size.1;
            ctx.initial_pool_size = count;
            let mut chain = None;
            let ready = (|| {
                if device.kind == Kind::Vulkan {
                    let usable = importable(device, format, size, modifiers)?;
                    ensure!(
                        !usable.is_empty(),
                        "the card cannot read the compositor's memory layout"
                    );
                    let made = chain.insert(ImageChain::new(usable, vulkan_format(format)?));
                    let hw = &mut *(ctx.hwctx as *mut AVVulkanFramesContext);
                    hw.tiling = vk::ImageTiling::DRM_FORMAT_MODIFIER_EXT.as_raw();
                    hw.usage = USAGE.as_raw() as i32;
                    hw.create_pnext = made.as_mut().head();
                } else {
                    ensure!(
                        modifiers.is_empty() || modifiers.contains(&0),
                        "the compositor offers no linear memory"
                    );
                }
                check(av_hwframe_ctx_init(frames)).context("no room for pictures on the card")
            })();
            if let Err(e) = ready {
                av_buffer_unref(&mut frames);
                return Err(e);
            }
            Ok(Self {
                frames,
                kind: device.kind,
                size,
                _chain: chain,
            })
        }
    }

    pub fn reference(&self) -> *mut AVBufferRef {
        unsafe { av_buffer_ref(self.frames) }
    }

    pub fn picture(&self) -> Result<Video, Error> {
        let mut frame = Video::empty();
        check(unsafe { av_hwframe_get_buffer(self.frames, frame.as_mut_ptr(), 0) })?;
        Ok(frame)
    }
}

impl Drop for Pool {
    fn drop(&mut self) {
        unsafe { av_buffer_unref(&mut self.frames) }
    }
}

pub fn exported(frame: &frame::Video) -> Result<(AVDRMFrameDescriptor, Video)> {
    let mut mapped = Video::empty();
    mapped.set_format(Pixel::DRM_PRIME);
    unsafe {
        check(av_hwframe_map(
            mapped.as_mut_ptr(),
            frame.as_ptr(),
            AV_HWFRAME_MAP_WRITE as i32,
        ))
        .context("the card cannot share its pictures")?;
        let description = *((*mapped.as_ptr()).data[0] as *const AVDRMFrameDescriptor);
        ensure!(
            description.nb_layers == 1,
            "the picture is split over several layers"
        );
        Ok((description, mapped))
    }
}

pub fn transfer(to: &mut Video, from: &Video) -> Result<(), Error> {
    check(unsafe { av_hwframe_transfer_data(to.as_mut_ptr(), from.as_ptr(), 0) })
}

const USAGE: vk::ImageUsageFlags = vk::ImageUsageFlags::from_raw(
    vk::ImageUsageFlags::SAMPLED.as_raw()
        | vk::ImageUsageFlags::TRANSFER_SRC.as_raw()
        | vk::ImageUsageFlags::TRANSFER_DST.as_raw(),
);

fn vulkan_format(format: Pixel) -> Result<vk::Format> {
    unsafe {
        let found = av_vkfmt_from_pixfmt(format.into());
        ensure!(!found.is_null(), "Vulkan has no {format:?}");
        Ok(vk::Format::from_raw(*found as i32))
    }
}

pub fn importable(
    device: &Device,
    format: Pixel,
    (w, h): (i32, i32),
    offered: &[u64],
) -> Result<Vec<u64>> {
    if device.kind != Kind::Vulkan {
        bail!("only Vulkan lists memory layouts");
    }
    let wanted = vulkan_format(format)?;
    unsafe {
        let ctx = &*((*device.ptr).data as *const AVHWDeviceContext);
        let hw = &*(ctx.hwctx as *const AVVulkanDeviceContext);
        type Found = Option<unsafe extern "system" fn()>;
        type Get = unsafe extern "system" fn(vk::Instance, *const c_char) -> Found;
        let get = hw
            .get_proc_addr
            .ok_or_else(|| anyhow!("Vulkan has no loader"))?;
        let instance = ash::Instance::load(
            &ash::StaticFn {
                get_instance_proc_addr: mem::transmute::<*const (), Get>(get as *const ()),
            },
            vk::Instance::from_raw(hw.inst as u64),
        );
        let card = vk::PhysicalDevice::from_raw(hw.phys_dev as u64);
        let mut list = vk::DrmFormatModifierPropertiesListEXT::default();
        let mut query = vk::FormatProperties2::default().push_next(&mut list);
        instance.get_physical_device_format_properties2(card, wanted, &mut query);
        let mut known = vec![
            vk::DrmFormatModifierPropertiesEXT::default();
            list.drm_format_modifier_count as usize
        ];
        let mut list = vk::DrmFormatModifierPropertiesListEXT::default()
            .drm_format_modifier_properties(&mut known);
        let mut query = vk::FormatProperties2::default().push_next(&mut list);
        instance.get_physical_device_format_properties2(card, wanted, &mut query);

        let fits = |modifier: u64| {
            let mut layout = vk::PhysicalDeviceImageDrmFormatModifierInfoEXT::default()
                .drm_format_modifier(modifier);
            let info = vk::PhysicalDeviceImageFormatInfo2::default()
                .format(wanted)
                .ty(vk::ImageType::TYPE_2D)
                .usage(USAGE)
                .tiling(vk::ImageTiling::DRM_FORMAT_MODIFIER_EXT)
                .push_next(&mut layout);
            let mut limits = vk::ImageFormatProperties2::default();
            instance
                .get_physical_device_image_format_properties2(card, &info, &mut limits)
                .is_ok()
                && limits.image_format_properties.max_extent.width >= w as u32
                && limits.image_format_properties.max_extent.height >= h as u32
        };
        Ok(known
            .iter()
            .filter(|k| k.drm_format_modifier_plane_count == 1)
            .map(|k| k.drm_format_modifier)
            .filter(|m| (offered.is_empty() || offered.contains(m)) && fits(*m))
            .collect())
    }
}

/// Vulkan's description of shared images. It points into itself, so it stays pinned.
struct ImageChain {
    layouts: vk::ImageDrmFormatModifierListCreateInfoEXT<'static>,
    modifiers: Vec<u64>,
    views: vk::ImageFormatListCreateInfo<'static>,
    formats: [vk::Format; 1],
    _pin: std::marker::PhantomPinned,
}

impl ImageChain {
    fn new(modifiers: Vec<u64>, format: vk::Format) -> Pin<Box<Self>> {
        let mut chain = Box::pin(Self {
            layouts: Default::default(),
            modifiers,
            views: Default::default(),
            formats: [format],
            _pin: std::marker::PhantomPinned,
        });
        unsafe {
            let c = chain.as_mut().get_unchecked_mut();
            c.views.view_format_count = 1;
            c.views.p_view_formats = c.formats.as_ptr();
            c.layouts.p_next = (&raw const c.views).cast();
            c.layouts.drm_format_modifier_count = c.modifiers.len() as u32;
            c.layouts.p_drm_format_modifiers = c.modifiers.as_ptr();
        }
        chain
    }

    fn head(self: Pin<&mut Self>) -> *mut c_void {
        (&raw const self.as_ref().get_ref().layouts)
            .cast_mut()
            .cast()
    }
}
