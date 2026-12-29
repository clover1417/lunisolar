use std::{
    sync::atomic::{AtomicBool, Ordering},
    thread,
    time::Duration,
};

use anyhow::{Context, Result, bail, ensure};
use log::info;
use wayland_client::protocol::wl_output::Transform;
use x11rb::{
    connection::Connection,
    protocol::{
        randr::ConnectionExt as _,
        xproto::{AtomEnum, ConnectionExt as _, MapState, Window as Id},
    },
    rust_connection::RustConnection,
};

use crate::{
    clock::{self, MS},
    grab::Grabber,
    options::Source,
    pipeline::Look,
    shape::Rect,
    studio::Studio,
    wayland::End,
};

pub struct Screen {
    pub name: String,
    pub place: Rect,
    /// In thousandths of a hertz.
    pub refresh: i32,
}

pub struct Window {
    pub id: Id,
    pub title: String,
    pub app: String,
    pub place: Rect,
}

pub struct X11 {
    conn: RustConnection,
    root: Id,
    size: (i32, i32),
}

#[derive(Clone, Debug)]
pub enum Aim {
    Root(Rect),
    Window(Id),
}

impl X11 {
    pub fn connect() -> Result<Self> {
        let (conn, screen) = x11rb::connect(None)?;
        let screen = &conn.setup().roots[screen];
        let (root, size) = (
            screen.root,
            (
                i32::from(screen.width_in_pixels),
                i32::from(screen.height_in_pixels),
            ),
        );
        Ok(Self { conn, root, size })
    }

    fn atom(&self, name: &str) -> Result<u32> {
        Ok(self.conn.intern_atom(false, name.as_bytes())?.reply()?.atom)
    }

    fn property(&self, window: Id, name: &str) -> Result<Vec<u8>> {
        let atom = self.atom(name)?;
        Ok(self
            .conn
            .get_property(false, window, atom, AtomEnum::ANY, 0, 65_536)?
            .reply()?
            .value)
    }

    fn ids(&self, window: Id, name: &str) -> Vec<Id> {
        let bytes = self.property(window, name).unwrap_or_default();
        bytes
            .as_chunks::<4>()
            .0
            .iter()
            .map(|b| Id::from_ne_bytes(*b))
            .collect()
    }

    pub fn screens(&self) -> Result<Vec<Screen>> {
        let resources = self
            .conn
            .randr_get_screen_resources_current(self.root)?
            .reply()?;
        let mut screens = Vec::new();
        let monitors = self
            .conn
            .randr_get_monitors(self.root, true)?
            .reply()?
            .monitors;
        let single = monitors.len() == 1;
        for m in monitors {
            let name = self.conn.get_atom_name(m.name)?.reply()?.name;
            let refresh = m.outputs.first().and_then(|output| {
                let info = self
                    .conn
                    .randr_get_output_info(*output, 0)
                    .ok()?
                    .reply()
                    .ok()?;
                let crtc = self
                    .conn
                    .randr_get_crtc_info(info.crtc, 0)
                    .ok()?
                    .reply()
                    .ok()?;
                let mode = resources.modes.iter().find(|m| m.id == crtc.mode)?;
                let dots = u64::from(mode.htotal) * u64::from(mode.vtotal);
                (dots > 0).then(|| (u64::from(mode.dot_clock) * 1000 / dots) as i32)
            });
            // A virtual server can expose an untimed default mode smaller than its framebuffer.
            let size = if single && m.x == 0 && m.y == 0 && refresh.is_none() {
                self.size
            } else {
                (m.width.into(), m.height.into())
            };
            screens.push(Screen {
                name: String::from_utf8_lossy(&name).into_owned(),
                place: Rect::new((m.x.into(), m.y.into()), size),
                refresh: refresh.filter(|r| *r > 0).unwrap_or(60_000),
            });
        }
        Ok(screens)
    }

    fn place(&self, window: Id) -> Option<Rect> {
        let shown = self
            .conn
            .get_window_attributes(window)
            .ok()?
            .reply()
            .ok()?
            .map_state;
        let size = self.conn.get_geometry(window).ok()?.reply().ok()?;
        let at = self
            .conn
            .translate_coordinates(window, self.root, 0, 0)
            .ok()?
            .reply()
            .ok()?;
        (shown == MapState::VIEWABLE).then(|| {
            Rect::new(
                (at.dst_x.into(), at.dst_y.into()),
                (size.width.into(), size.height.into()),
            )
        })
    }

    fn exists(&self, window: Id) -> bool {
        self.conn
            .get_window_attributes(window)
            .is_ok_and(|c| c.reply().is_ok())
    }

    pub fn windows(&self) -> Vec<Window> {
        let mut ids = self.ids(self.root, "_NET_CLIENT_LIST_STACKING");
        if ids.is_empty() {
            ids = self.ids(self.root, "_NET_CLIENT_LIST");
        }
        if ids.is_empty()
            && let Ok(query) = self.conn.query_tree(self.root)
            && let Ok(tree) = query.reply()
        {
            ids = tree.children;
        }
        ids.into_iter()
            .rev()
            .filter_map(|id| self.window(id))
            .filter(|w| !w.title.is_empty() || !w.app.is_empty())
            .collect()
    }

    pub fn window(&self, id: Id) -> Option<Window> {
        let text = |name| {
            String::from_utf8_lossy(&self.property(id, name).unwrap_or_default()).into_owned()
        };
        let title = Some(text("_NET_WM_NAME")).filter(|t| !t.is_empty());
        let class = text("WM_CLASS");
        Some(Window {
            id,
            title: title.unwrap_or_else(|| text("WM_NAME")),
            app: class.split('\0').nth(1).unwrap_or_default().to_owned(),
            place: self.place(id)?,
        })
    }

    pub fn active(&self) -> Option<Id> {
        let named = self.ids(self.root, "_NET_ACTIVE_WINDOW").into_iter().next();
        named
            .or_else(|| Some(self.conn.get_input_focus().ok()?.reply().ok()?.focus))
            .filter(|id| *id > 1 && *id != self.root)
    }

    pub fn aim(&self, source: &Source, screen: Option<&str>) -> Result<Aim> {
        let whole = match screen {
            Some(name) => {
                let mut all = self.screens().unwrap_or_default();
                let names = all
                    .iter()
                    .map(|s| s.name.as_str())
                    .collect::<Vec<_>>()
                    .join(", ");
                let at = all.iter().position(|s| s.name == name);
                let at = at.with_context(|| {
                    format!("There is no screen called {name}. Choose one of {names}")
                })?;
                all.swap_remove(at).place
            }
            None => Rect::new((0, 0), self.size),
        };
        match source {
            Source::Window(id) => {
                let id = match id.as_str() {
                    "pick" => self.active(),
                    hex if hex.starts_with("0x") => Id::from_str_radix(&hex[2..], 16).ok(),
                    text => text.parse().ok(),
                };
                let id = id.filter(|id| self.exists(*id));
                Ok(Aim::Window(id.context("Choose an active X11 window")?))
            }
            Source::Region(r) => {
                let inside = r.x >= whole.x
                    && r.y >= whole.y
                    && r.x + r.w <= whole.x + whole.w
                    && r.y + r.h <= whole.y + whole.h;
                ensure!(inside, "The selected monitor does not contain the region");
                Ok(Aim::Root(*r))
            }
            _ => Ok(Aim::Root(whole)),
        }
    }

    pub fn refresh(&self) -> i32 {
        self.screens()
            .ok()
            .and_then(|s| s.iter().map(|s| s.refresh).max())
            .unwrap_or(60_000)
    }

    pub fn run(
        &self,
        aim: &Aim,
        cursor: bool,
        studio: &Studio,
        stop: &AtomicBool,
        missing: &AtomicBool,
    ) -> Result<End> {
        let display = std::env::var("DISPLAY").context("No display available")?;
        let mut trouble = None;
        while !stop.load(Ordering::Acquire) {
            let (address, place, window) = match aim {
                Aim::Root(r) => (format!("{display}+{},{}", r.x, r.y), Some(*r), None),
                Aim::Window(id) => (display.clone(), self.place(*id), Some(*id)),
            };
            if window.is_some_and(|id| !self.exists(id)) {
                return Ok(End::WindowClosed);
            }
            let Some(place) = place else {
                missing.store(true, Ordering::Release);
                thread::sleep(Duration::from_millis(100));
                continue;
            };
            let mut options = vec![
                ("framerate", studio.fps().to_string()),
                ("draw_mouse", u8::from(cursor).to_string()),
                ("video_size", format!("{}x{}", place.w, place.h)),
            ];
            options.extend(window.map(|id| ("window_id", id.to_string())));
            match self.grab(
                &address,
                &options,
                window.zip(Some(place)),
                studio,
                stop,
                missing,
            ) {
                Ok(()) => trouble = None,
                Err(e) => {
                    let since = *trouble.get_or_insert_with(clock::now);
                    if clock::now() - since > 5_000 * MS {
                        return Err(e);
                    }
                    info!("the screen grabber starts again: {e:#}");
                    thread::sleep(Duration::from_millis(100));
                }
            }
        }
        Ok(End::Asked)
    }

    fn grab(
        &self,
        address: &str,
        options: &[(&str, String)],
        window: Option<(Id, Rect)>,
        studio: &Studio,
        stop: &AtomicBool,
        missing: &AtomicBool,
    ) -> Result<()> {
        let mut grabber = Grabber::open("x11grab", address, options, true)
            .context("Solar could not capture this screen")?;
        let mut opened = false;
        let mut generation = 0;
        let mut checked = clock::now();
        while !stop.load(Ordering::Acquire) {
            let picture = match grabber.next() {
                Ok(Some(picture)) => picture,
                Ok(None) => continue,
                Err(e) => {
                    info!("X11 gave no picture: {e}");
                    bail!("The screen capture stopped");
                }
            };
            missing.store(false, Ordering::Release);
            if !opened || studio.lost() {
                let size = (picture.width() as i32, picture.height() as i32);
                let look = Look {
                    format: picture.format(),
                    size,
                    crop: Rect::new((0, 0), size),
                    transform: Transform::Normal,
                };
                generation = studio.copy(&look, None)?;
                opened = true;
            }
            let at = picture.pts().map_or_else(clock::now, clock::from_stamp);
            studio.push(picture, at, generation);
            if let Some((id, place)) = window
                && clock::now() - checked > 200 * MS
            {
                checked = clock::now();
                if self
                    .place(id)
                    .is_none_or(|p| (p.w, p.h) != (place.w, place.h))
                {
                    return Ok(());
                }
            }
        }
        Ok(())
    }
}
