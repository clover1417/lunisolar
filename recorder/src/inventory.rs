use std::{
    collections::{BTreeMap, BTreeSet},
    env,
    io::{Read, Write},
    os::unix::net::UnixStream,
    path::PathBuf,
    time::Duration,
};

use ffmpeg_next::format::Pixel;
use serde_json::{Value, json};
use wayland_client::protocol::wl_output::Transform;

use crate::{
    camera,
    options::{Args, Codec, Level, Quality, Source},
    pipeline::{Goal, Look, Route},
    pulse::Server,
    shape::Rect,
    studio,
    wayland::Wayland,
    x11::X11,
};

fn hyprland(query: &str) -> Option<Value> {
    let id = env::var("HYPRLAND_INSTANCE_SIGNATURE").ok()?;
    if id.is_empty() || id.contains('/') || id == ".." {
        return None;
    }
    let address = PathBuf::from(env::var_os("XDG_RUNTIME_DIR")?)
        .join("hypr")
        .join(id)
        .join(".socket.sock");
    let mut client = UnixStream::connect(address).ok()?;
    client
        .set_read_timeout(Some(Duration::from_millis(400)))
        .ok()?;
    client.write_all(format!("j/{query}").as_bytes()).ok()?;
    serde_json::from_reader(client.take(1 << 24)).ok()
}

fn wayland() -> bool {
    ["WAYLAND_DISPLAY", "WAYLAND_SOCKET"]
        .iter()
        .any(|k| env::var_os(k).is_some_and(|s| !s.is_empty()))
}

pub fn app(source: &Source) -> Option<String> {
    if matches!(source, Source::Microphone | Source::Audio | Source::Camera) {
        return None;
    }
    let wanted = match source {
        Source::Window(id) if id != "pick" => Some(id.as_str()),
        _ => None,
    };
    if wayland() {
        if let Some(id) = wanted {
            return Wayland::connect()
                .ok()?
                .windows()
                .iter()
                .find(|window| window.id == id)
                .map(|window| window.app.clone());
        }
        return hyprland("activewindow")?["class"]
            .as_str()
            .map(str::to_owned);
    }
    let x = X11::connect().ok()?;
    let id = wanted
        .and_then(|id| id.parse().ok())
        .or_else(|| x.active())?;
    Some(x.window(id)?.app)
}

fn outputs() -> (Vec<Value>, Vec<Value>) {
    let (mut screens, mut windows) = (Vec::new(), Vec::new());
    let screen = |name: &str, p: Rect, scale: f64, refresh: i32| {
        json!({"name":name, "x":p.x, "y":p.y, "width":p.w, "height":p.h, "scale":scale,
            "refresh":f64::from(refresh) / 1000., "hdr":false})
    };
    let window = |id: &str, title: &str, app: &str, p: Option<Rect>, screens: &[Value]| {
        let monitor = p
            .and_then(|p| {
                screens.iter().find(|s| {
                    let (x, y) = (i64::from(p.x + p.w / 2), i64::from(p.y + p.h / 2));
                    let (left, top) = (s["x"].as_i64().unwrap_or(0), s["y"].as_i64().unwrap_or(0));
                    x >= left
                        && x < left + s["width"].as_i64().unwrap_or(0)
                        && y >= top
                        && y < top + s["height"].as_i64().unwrap_or(0)
                })
            })
            .map(|s| &s["name"]);
        json!({"id":id, "title":title, "app":app, "x":p.map(|p| p.x), "y":p.map(|p| p.y),
            "width":p.map(|p| p.w), "height":p.map(|p| p.h), "screen":monitor})
    };
    if wayland() {
        if let Ok(way) = Wayland::connect() {
            screens.extend(
                way.outputs()
                    .map(|o| screen(&o.name, o.place, o.scale(), o.refresh)),
            );
            if way.captures_windows() {
                let clients = hyprland("clients").unwrap_or_default();
                for w in way.windows() {
                    let client = clients
                        .as_array()
                        .and_then(|all| all.iter().find(|c| c["stableId"] == w.id));
                    if client.is_some_and(|c| c["hidden"] == true || c["mapped"] == false) {
                        continue;
                    }
                    let pos = client.and_then(|c| {
                        let n = |field: &str, index: usize| {
                            i32::try_from(c[field][index].as_i64()?).ok()
                        };
                        Some(Rect::new(
                            (n("at", 0)?, n("at", 1)?),
                            (n("size", 0)?, n("size", 1)?),
                        ))
                    });
                    windows.push(window(&w.id, &w.title, &w.app, pos, &screens));
                }
            }
        }
    } else if let Ok(x) = X11::connect() {
        screens.extend(
            x.screens()
                .unwrap_or_default()
                .iter()
                .map(|o| screen(&o.name, o.place, 1., o.refresh)),
        );
        windows.extend(
            x.windows()
                .iter()
                .map(|w| window(&w.id.to_string(), &w.title, &w.app, Some(w.place), &screens)),
        );
    }
    (screens, windows)
}

fn encoders() -> Vec<Value> {
    let mut found = Vec::new();
    let size = (320, 240);
    let look = Look {
        format: Pixel::BGRZ,
        size,
        crop: Rect::new((0, 0), size),
        transform: Transform::Normal,
    };
    let mut tried = BTreeSet::new();
    for codec in [Codec::H264, Codec::Hevc, Codec::Av1] {
        for route in Route::copied(None, codec)
            .into_iter()
            .chain(Route::processor(codec))
        {
            let name = route.encoder();
            if tried.contains(&name) || ffmpeg_next::encoder::find_by_name(&name).is_none() {
                continue;
            }
            let works = |sharp| {
                let quality = Quality {
                    codec: Some(codec),
                    level: Level::High,
                    sharp,
                };
                let goal = Goal {
                    size,
                    fps: 30,
                    quality,
                    camera: None,
                };
                studio::prepare(&route, &look, &goal, None).is_ok()
            };
            if works(false) {
                tried.insert(name.clone());
                found.push(
                    json!({"codec":codec.name(),"name":name,"hardware":route.on_card(),
                    "color444":codec != Codec::Av1 && works(true),"hdr":false}),
                );
            }
        }
    }
    found
}

pub fn show(args: &Args) {
    let (screens, windows) = outputs();
    let mut apps = BTreeMap::<String, bool>::new();
    let mut mics = Vec::new();
    if let Ok(mut server) = Server::connect() {
        for p in server.players().unwrap_or_default() {
            if !p.name.is_empty() {
                *apps.entry(p.name).or_default() |= p.playing;
            }
        }
        for m in server.microphones().unwrap_or_default() {
            mics.push(json!({"id":m.id,"name":m.name,"muted":m.muted,"default":m.default}));
        }
    }
    let apps: Vec<_> = apps
        .into_iter()
        .map(|(name, playing)| json!({"name":name,"playing":playing}))
        .collect();
    let cameras: Vec<_> = camera::list()
        .into_iter()
        .map(|(id, name)| json!({"id":id,"name":name}))
        .collect();
    let encoders = if args.devices_only {
        vec![]
    } else {
        encoders()
    };
    if args.json {
        println!(
            "{}",
            json!({"screens":screens,"windows":windows,"apps":apps,"microphones":mics,
            "cameras":cameras,"encoders":encoders})
        );
    } else {
        for (name, rows) in [
            ("Screens", screens),
            ("Windows", windows),
            ("Apps", apps),
            ("Microphones", mics),
            ("Cameras", cameras),
            ("Encoders", encoders),
        ] {
            if rows.is_empty() {
                continue;
            }
            println!("{name}:");
            for row in rows {
                let title = row["name"]
                    .as_str()
                    .or_else(|| row["title"].as_str())
                    .unwrap_or("");
                let id = row["id"]
                    .as_str()
                    .map_or(String::new(), |id| format!(" ({id})"));
                println!("  {title}{id}");
            }
        }
    }
}
