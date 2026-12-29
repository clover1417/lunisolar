use crate::cli::Config;
use crate::schema::{self, App, HOOKS, KEYS, Key, MODULES, PROVIDERS};
use anyhow::{Context, Result, bail, ensure};
use serde::{Deserialize, Serialize};
use std::collections::BTreeMap;
use std::path::{Path, PathBuf};
use std::{env, fs, io::Write, process::Command};
use toml_edit::DocumentMut;

pub fn template(app: App) -> &'static str {
    match app {
        App::Lunar => include_str!("../assets/lunar.toml"),
        App::Solar => include_str!("../assets/solar.toml"),
    }
}
#[derive(Clone, Serialize, Deserialize, Default)]
#[serde(default, deny_unknown_fields)]
pub struct Settings {
    pub viewer: Viewer,
    pub playback: Playback,
    pub capture: Capture,
    pub record: Record,
    pub modules: BTreeMap<String, bool>,
    pub extensions: BTreeMap<String, Extension>,
    pub providers: BTreeMap<String, String>,
    pub hooks: BTreeMap<String, Vec<String>>,
    pub bindings: BTreeMap<String, String>,
    pub profiles: BTreeMap<String, BTreeMap<String, String>>,
}

#[derive(Clone, Serialize, Deserialize)]
#[serde(default, deny_unknown_fields)]
pub struct Viewer {
    pub animation: bool,
    pub background: String,
    pub slideshow_seconds: f64,
    pub image_cache_mib: usize,
}
impl Default for Viewer {
    fn default() -> Self {
        Self {
            animation: true,
            background: "#101116".into(),
            slideshow_seconds: 4.,
            image_cache_mib: 128,
        }
    }
}
#[derive(Clone, Serialize, Deserialize)]
#[serde(default, deny_unknown_fields)]
pub struct Playback {
    pub volume: f64,
    pub speed: f64,
    pub repeat: bool,
    pub subtitles: bool,
    pub subtitle_language: String,
    pub audio_language: String,
    pub stream_height: u32,
    pub hardware_decoding: String,
}
impl Default for Playback {
    fn default() -> Self {
        Self {
            volume: 80.,
            speed: 1.,
            repeat: false,
            subtitles: true,
            subtitle_language: String::new(),
            audio_language: String::new(),
            stream_height: 0,
            hardware_decoding: "auto-safe".into(),
        }
    }
}
#[derive(Clone, Serialize, Deserialize)]
#[serde(default, deny_unknown_fields)]
pub struct Record {
    pub directory: String,
    pub filename: String,
    pub app_folders: bool,
    pub source: String,
    pub quality: String,
    pub color: String,
    pub format: String,
    pub codec: String,
    pub encoder: String,
    pub hdr: bool,
    pub fps: String,
    pub scale: String,
    pub countdown: u32,
    pub limit_seconds: u32,
    pub limit_mb: u32,
    pub sound: String,
    pub sound_apps: Vec<String>,
    pub sound_volume: u32,
    pub microphone: String,
    pub microphone_volume: u32,
    pub tracks: String,
    pub audio_codec: String,
    pub camera: String,
    pub camera_box: String,
    pub camera_shape: String,
    pub camera_mirror: bool,
    pub cursor: bool,
    pub controls: String,
    pub frame: bool,
    pub keep_awake: bool,
    pub replay_seconds: u32,
    pub replay_storage: String,
    pub replay_autostart: bool,
    pub replay_on_battery: bool,
}
impl Default for Record {
    fn default() -> Self {
        Self {
            directory: "~/Videos/Solar".into(),
            filename: "%Y-%m-%d_%H-%M-%S".into(),
            app_folders: false,
            source: "screen".into(),
            quality: "high".into(),
            color: "420".into(),
            format: "mp4".into(),
            codec: "auto".into(),
            encoder: "auto".into(),
            hdr: false,
            fps: "60".into(),
            scale: "original".into(),
            countdown: 3,
            limit_seconds: 0,
            limit_mb: 0,
            sound: "system".into(),
            sound_apps: vec![],
            sound_volume: 100,
            microphone: "off".into(),
            microphone_volume: 100,
            tracks: "separate".into(),
            audio_codec: "auto".into(),
            camera: "off".into(),
            camera_box: "br 24".into(),
            camera_shape: "rounded".into(),
            camera_mirror: false,
            cursor: true,
            controls: "auto".into(),
            frame: true,
            keep_awake: true,
            replay_seconds: 300,
            replay_storage: "memory".into(),
            replay_autostart: false,
            replay_on_battery: true,
        }
    }
}
fn modernize(all: &mut toml::Table) {
    let Some(record) = all.get_mut("record").and_then(|v| v.as_table_mut()) else {
        return;
    };
    let fill = |record: &mut toml::Table, key: &str, value: &str| {
        if !record.contains_key(key) {
            record.insert(key.into(), value.into());
        }
    };
    match record.get("quality").and_then(|v| v.as_str()) {
        Some("h264") => {
            fill(record, "codec", "h264");
            record.insert("quality".into(), "high".into());
        }
        Some("hevc444") => {
            fill(record, "codec", "hevc");
            fill(record, "color", "444");
            record.insert("quality".into(), "high".into());
        }
        _ => (),
    }
    let corner = record.remove("camera_position");
    let size = record.remove("camera_size");
    if corner.is_some() || size.is_some() {
        let corner = corner.as_ref().and_then(|v| v.as_str()).unwrap_or("br");
        let size = size.and_then(|v| v.as_integer()).unwrap_or(24);
        fill(record, "camera_box", &format!("{corner} {size}"));
    }
    if record.remove("indicator").and_then(|v| v.as_bool()) == Some(false) {
        fill(record, "controls", "never");
    }
    if let Some(fps) = record.get("fps").and_then(|v| v.as_integer()) {
        record.insert("fps".into(), fps.to_string().into());
    }
    match record.get("replay_seconds").and_then(|v| v.as_integer()) {
        Some(0) => drop(record.remove("replay_seconds")),
        Some(n @ 1..15) => drop(record.insert("replay_seconds".into(), (n.max(15)).into())),
        _ => (),
    }
}
#[derive(Clone, Serialize, Deserialize)]
#[serde(default, deny_unknown_fields)]
pub struct Capture {
    pub directory: String,
    pub filename: String,
    pub on_click: String,
    pub hold_ms: u32,
    pub clipboard: bool,
    pub notification: bool,
    pub cursor: bool,
    pub animation: bool,
}
impl Default for Capture {
    fn default() -> Self {
        Self {
            directory: "~/Pictures/Screenshots".into(),
            filename: "%Y-%m-%d_%H-%M-%S.png".into(),
            on_click: "open".into(),
            hold_ms: 220,
            clipboard: true,
            notification: true,
            cursor: false,
            animation: true,
        }
    }
}
#[derive(Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Extension {
    pub command: String,
    #[serde(default)]
    pub args: Vec<String>,
    #[serde(default = "enabled")]
    pub enabled: bool,
}
fn enabled() -> bool {
    true
}

pub fn expand(s: &str) -> PathBuf {
    if let Some(tail) = s.strip_prefix("~/")
        && let Some(home) = env::var_os("HOME")
    {
        return PathBuf::from(home).join(tail);
    }
    PathBuf::from(s)
}
pub fn path(app: App) -> Result<PathBuf> {
    let own = match app {
        App::Lunar => "LUNAR_CONFIG",
        App::Solar => "SOLAR_CONFIG",
    };
    if let Some(p) = env::var_os(own).or_else(|| env::var_os("LUNAR_SOLAR_CONFIG")) {
        return Ok(p.into());
    }
    let base = env::var_os("XDG_CONFIG_HOME")
        .filter(|p| Path::new(p).is_absolute())
        .map(PathBuf::from)
        .or_else(|| env::var_os("HOME").map(|v| PathBuf::from(v).join(".config")))
        .context("set XDG_CONFIG_HOME or HOME")?;
    Ok(base.join(app.name()).join(format!("{}.toml", app.name())))
}
fn load(path: &Path) -> Result<String> {
    match fs::read_to_string(path) {
        Ok(s) => Ok(s),
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => Ok(String::new()),
        Err(e) => Err(e.into()),
    }
}

type Files = Vec<(App, toml::Table)>;

fn table(path: &Path) -> Result<toml::Table> {
    read_table(&load(path)?)
}
fn read_table(text: &str) -> Result<toml::Table> {
    let mut data: toml::Table = toml::from_str(text)?;
    modernize(&mut data);
    let _: Settings = data.clone().try_into()?;
    Ok(data)
}
fn files() -> Result<Files> {
    let here = App::here();
    let mut found = vec![(here, table(&path(here)?).with_context(|| path_name(here))?)];
    let other = here.other();
    if other.installed() && path(other)? != path(here)? {
        match table(&path(other)?) {
            Ok(data) => found.push((other, data)),
            Err(e) => eprintln!("{}: skipped {}: {e:#}", here.name(), path_name(other)),
        }
    }
    found.sort_by_key(|(app, _)| *app == App::Solar);
    Ok(found)
}
fn path_name(app: App) -> String {
    path(app).map_or_else(|e| e.to_string(), |p| p.display().to_string())
}
fn merge(files: &Files) -> toml::Table {
    let mut all = toml::Table::new();
    for preferred in [true, false] {
        for (app, data) in files {
            for (section, values) in data {
                let slot = all
                    .entry(section)
                    .or_insert_with(|| toml::Table::new().into());
                let (Some(slot), Some(values)) = (slot.as_table_mut(), values.as_table()) else {
                    continue;
                };
                for (name, value) in values {
                    let first = schema::owner(section, name).unwrap_or(App::Lunar) == *app;
                    if first == preferred && !slot.contains_key(name) {
                        slot.insert(name.clone(), value.clone());
                    }
                }
            }
        }
    }
    all
}
pub fn read() -> Result<Settings> {
    let settings: Settings = merge(&files()?).try_into()?;
    settings.check()?;
    Ok(settings)
}
#[cfg(test)]
pub fn parse(text: &str) -> Result<Settings> {
    let settings: Settings = read_table(text)?.try_into()?;
    settings.check()?;
    Ok(settings)
}
fn find<'a>(table: &'a toml::Table, name: &str) -> Option<&'a toml::Value> {
    let (section, key) = name.split_once('.')?;
    table.get(section)?.get(key)
}
impl Settings {
    fn check(&self) -> Result<()> {
        let all = toml::Table::try_from(self)?;
        for key in KEYS {
            key.check(find(&all, key.name).context(key.name)?)?;
        }
        for name in self.modules.keys() {
            ensure!(MODULES.iter().any(|m| m.0 == name), "unknown module {name}");
        }
        for (name, e) in &self.extensions {
            ensure!(
                !name.is_empty()
                    && name
                        .bytes()
                        .all(|c| c.is_ascii_alphanumeric() || matches!(c, b'-' | b'_')),
                "invalid extension name {name}"
            );
            ensure!(
                expand(&e.command).is_absolute(),
                "extensions.{name}.command must be absolute"
            );
        }
        for k in self.providers.keys() {
            ensure!(PROVIDERS.contains(&k.as_str()), "unsupported provider {k}");
        }
        for k in self.hooks.keys() {
            ensure!(HOOKS.contains(&k.as_str()), "unknown event {k}");
        }
        for name in self
            .providers
            .values()
            .chain(self.hooks.values().flatten())
            .chain(self.bindings.values())
        {
            ensure!(
                self.extensions.contains_key(name),
                "undefined extension {name}"
            );
        }
        Ok(())
    }
    pub fn active(&self, name: &str) -> bool {
        self.modules.get(name).copied().unwrap_or(true)
    }
    pub fn require(&self, name: &str) -> Result<()> {
        ensure!(
            self.active(name),
            "module {name} disabled; enable with {} modules enable {name}",
            App::here().name()
        );
        Ok(())
    }
    pub fn extension(&self, name: &str) -> Result<Command> {
        self.require("extensions")?;
        let ext = self
            .extensions
            .get(name)
            .with_context(|| format!("extension {name} not registered"))?;
        ensure!(ext.enabled, "extension {name} disabled");
        let mut cmd = Command::new(expand(&ext.command));
        cmd.args(&ext.args).env_remove("LUNAR_SESSION");
        Ok(cmd)
    }
    pub fn provider(&self, key: &str) -> Result<Option<Command>> {
        self.providers
            .get(key)
            .map(|name| self.extension(name))
            .transpose()
    }
    pub fn hook(&self, key: &str, args: &[String]) -> Result<()> {
        if !self.active("extensions") {
            return Ok(());
        }
        for name in self.hooks.get(key).into_iter().flatten() {
            if !self.extensions[name].enabled {
                continue;
            }
            let status = self
                .extension(name)?
                .args(args)
                .env("LUNAR_EVENT", key)
                .status()?;
            ensure!(status.success(), "hook {name}: {status}");
        }
        Ok(())
    }
    pub fn options(&self, profile: &Option<String>) -> Result<BTreeMap<String, String>> {
        let mut p = BTreeMap::from([
            ("volume".into(), self.playback.volume.to_string()),
            ("speed".into(), self.playback.speed.to_string()),
            ("hwdec".into(), self.playback.hardware_decoding.clone()),
        ]);
        let mut set = |name: &str, value: String| p.insert(name.into(), value);
        if self.playback.repeat {
            set("loop-file", "inf".into());
        }
        if !self.playback.subtitles {
            set("sid", "no".into());
        }
        if !self.playback.subtitle_language.is_empty() {
            set("slang", self.playback.subtitle_language.clone());
        }
        if !self.playback.audio_language.is_empty() {
            set("alang", self.playback.audio_language.clone());
        }
        if self.playback.stream_height > 0 {
            set("ytdl-format", stream_format(self.playback.stream_height));
        }
        if let Some(name) = profile {
            p.extend(self.profiles.get(name).context("unknown profile")?.clone());
        }
        Ok(p)
    }
}

pub fn stream_format(height: u32) -> String {
    format!("bestvideo[height<={height}]+bestaudio/best[height<={height}]")
}

fn save(path: &Path, original: &str, data: &str) -> Result<()> {
    if let Some(dir) = path.parent() {
        fs::create_dir_all(dir)?;
    }
    let tmp = path.with_extension(format!("{}.tmp", std::process::id()));
    let mut f = fs::File::create_new(&tmp)?;
    let result = (|| -> Result<()> {
        f.write_all(data.as_bytes())?;
        f.sync_all()?;
        ensure!(load(path)? == original, "configuration changed; retry");
        if let Ok(meta) = fs::metadata(path) {
            fs::set_permissions(&tmp, meta.permissions())?;
        }
        fs::rename(&tmp, path)?;
        Ok(())
    })();
    if result.is_err() {
        let _ = fs::remove_file(tmp);
    }
    result
}
fn split(name: &str) -> Result<Vec<String>> {
    let parts: Vec<String> = toml_edit::Key::parse(name)?
        .iter()
        .map(|k| k.get().to_owned())
        .collect();
    ensure!(parts.len() > 1, "name a setting such as {}", KEYS[0].name);
    Ok(parts)
}
fn home_of(parts: &[String], files: &Files) -> App {
    let has = |app: App| {
        files.iter().any(|(a, t)| {
            *a == app
                && t.get(&parts[0])
                    .is_some_and(|section| section.get(&parts[1]).is_some())
        })
    };
    match schema::owner(&parts[0], &parts[1]) {
        Some(app) if app.installed() => app,
        Some(_) => App::here(),
        None if has(App::Lunar) => App::Lunar,
        None if has(App::Solar) => App::Solar,
        None => App::here(),
    }
}
fn put(doc: &mut DocumentMut, parts: &[String], value: &toml_edit::Value) -> Result<()> {
    let mut at = doc.as_table_mut();
    for part in &parts[..parts.len() - 1] {
        at = at
            .entry(part)
            .or_insert_with(toml_edit::table)
            .as_table_mut()
            .with_context(|| format!("{part} is not a section"))?;
    }
    let key = &parts[parts.len() - 1];
    let mut next = value.clone();
    if let Some(old) = at.get(key).and_then(|i| i.as_value()) {
        *next.decor_mut() = old.decor().clone();
    }
    at[key] = toml_edit::value(next);
    Ok(())
}

// An old preset can supply several settings. Preserve its other values when one is reset.
fn materialize_record(doc: &mut DocumentMut, values: &toml::Table, fields: &[&str]) -> Result<()> {
    let Some(new) = values.get("record").and_then(|v| v.as_table()) else {
        return Ok(());
    };
    for group in [
        &["quality", "codec", "color"][..],
        &["camera_position", "camera_size", "camera_box"],
        &["indicator", "controls"],
    ] {
        if !fields.iter().any(|key| group.contains(key)) {
            continue;
        }
        for &name in group {
            let old = doc
                .get("record")
                .and_then(|r| r.get(name))
                .and_then(|v| v.as_str());
            if old == new.get(name).and_then(|v| v.as_str()) && old.is_some() {
                continue;
            }
            if let Some(value) = new.get(name) {
                put(
                    doc,
                    &["record".into(), name.into()],
                    &value.to_string().parse()?,
                )?;
            } else if let Some(table) = doc.get_mut("record").and_then(|v| v.as_table_like_mut()) {
                table.remove(name);
            }
        }
    }
    Ok(())
}

fn update(changes: &[(&str, toml_edit::Value)], resets: &[String]) -> Result<()> {
    let mut found = files()?;
    let mut edits = vec![];
    for name in resets {
        let parts = split(name)?;
        let mut removed = false;
        for (app, data) in &found {
            let mut at = Some(data);
            for part in &parts[..parts.len() - 1] {
                at = at.and_then(|t| t.get(part)).and_then(|v| v.as_table());
            }
            if at.is_some_and(|t| t.contains_key(&parts[parts.len() - 1])) {
                edits.push((*app, parts.clone(), None));
                removed = true;
            }
        }
        ensure!(
            removed || schema::key(name).is_some(),
            "{name} is not set anywhere"
        );
    }
    for (name, value) in changes {
        let parts = split(name)?;
        let mut app = home_of(&parts, &found);
        if path(app)? == path(App::here())? {
            app = App::here();
        }
        ensure!(
            found.iter().any(|(a, _)| *a == app),
            "check {}",
            path_name(app)
        );
        edits.push((app, parts, Some(value)));
    }
    let mut drafts = vec![];
    for (app, table) in &mut found {
        let mine: Vec<_> = edits.iter().filter(|(a, ..)| *a == *app).collect();
        if mine.is_empty() {
            continue;
        }
        let file = path(*app)?;
        let file = fs::canonicalize(&file).unwrap_or(file);
        let original = load(&file)?;
        ensure!(
            read_table(&original)? == *table,
            "configuration changed; retry"
        );
        let start = if file.exists() {
            &original
        } else {
            template(*app)
        };
        let mut doc = start.parse::<DocumentMut>()?;
        let record: Vec<_> = mine
            .iter()
            .filter(|(_, p, _)| p[0] == "record")
            .map(|(_, p, _)| p[1].as_str())
            .collect();
        if !record.is_empty() {
            materialize_record(&mut doc, table, &record)?;
        }
        for (_, parts, value) in mine {
            if let Some(value) = value {
                put(&mut doc, parts, value)?;
            } else {
                let mut at = Some(doc.as_table_mut() as &mut dyn toml_edit::TableLike);
                for part in &parts[..parts.len() - 1] {
                    at = at
                        .and_then(|t| t.get_mut(part))
                        .and_then(|i| i.as_table_like_mut());
                }
                if let Some(at) = at {
                    at.remove(&parts[parts.len() - 1]);
                }
            }
        }
        let data = doc.to_string();
        *table = read_table(&data)?;
        if data != original {
            drafts.push((file, original, data));
        }
    }
    let settings: Settings = merge(&found).try_into()?;
    settings.check()?;
    for (file, original, data) in drafts {
        save(&file, &original, &data)?;
    }
    Ok(())
}
pub fn set_modules(names: Vec<String>, enabled: bool) -> Result<()> {
    ensure!(!names.is_empty(), "name one or more modules");
    for n in &names {
        ensure!(MODULES.iter().any(|m| m.0 == n), "unknown module {n}");
    }
    for n in names {
        update(&[(&format!("modules.{n}"), enabled.into())], &[])?;
    }
    Ok(())
}
fn typed(name: &str, text: &str) -> Result<toml_edit::Value> {
    if let Some(key) = schema::key(name) {
        ensure!(
            key.app.installed(),
            "{name} belongs to {}, which is not installed",
            key.app.title()
        );
        let value = key.read(text)?;
        return Ok(value.to_string().parse()?);
    }
    let sections = [
        "modules",
        "providers",
        "hooks",
        "bindings",
        "profiles",
        "extensions",
    ];
    let section = name.split('.').next().unwrap_or_default();
    ensure!(
        sections.contains(&section),
        "unknown setting {name}. See {} config list",
        App::here().name()
    );
    Ok(text.parse().unwrap_or_else(|_| text.into()))
}
fn plain(value: &toml::Value) -> String {
    value
        .as_str()
        .map_or_else(|| value.to_string(), str::to_owned)
}
fn list(json: bool) -> Result<()> {
    let found = files()?;
    let settings: Settings = merge(&found).try_into()?;
    settings.check()?;
    let now = toml::Table::try_from(&settings)?;
    let initial = toml::Table::try_from(Settings::default())?;
    let keys = || KEYS.iter().filter(|k| k.app.installed());
    let value = |table: &toml::Table, k: &Key| find(table, k.name).cloned().context(k.name);
    if json {
        let mut items = vec![];
        for k in keys() {
            let mut item = k.describe();
            item["key"] = k.name.into();
            item["app"] = k.app.name().into();
            item["file"] = path_name(k.app).into();
            item["help"] = k.help.into();
            item["value"] = serde_json::to_value(value(&now, k)?)?;
            item["default"] = serde_json::to_value(value(&initial, k)?)?;
            items.push(item);
        }
        println!("{}", serde_json::to_string_pretty(&items)?);
        return Ok(());
    }
    for app in [App::Lunar, App::Solar] {
        if !app.installed() {
            continue;
        }
        println!("{}  {}", app.title(), path_name(app));
        for k in keys().filter(|k| k.app == app) {
            let shown = value(&now, k)?;
            let mark = if shown == value(&initial, k)? {
                ' '
            } else {
                '*'
            };
            println!("{mark} {:<28} {:<24} {}", k.name, shown.to_string(), k.help);
        }
        println!();
    }
    println!("* changed from the default");
    Ok(())
}
fn apply(pairs: &[String], resets: &[String]) -> Result<()> {
    ensure!(
        pairs.len().is_multiple_of(2),
        "give a value for {}",
        pairs.last().unwrap()
    );
    let changes = pairs
        .chunks(2)
        .map(|p| Ok((p[0].as_str(), typed(&p[0], &p[1])?)))
        .collect::<Result<Vec<_>>>()?;
    update(&changes, resets)
}

pub fn manage(op: Option<Config>) -> Result<()> {
    let here = App::here();
    match op.unwrap_or(Config::List { json: false }) {
        Config::List { json } => list(json)?,
        Config::Get { key } => {
            let parts = split(&key)?;
            let mut at = &toml::Value::try_from(read()?)?;
            for part in &parts {
                at = at.get(part).with_context(|| format!("{key} is not set"))?;
            }
            println!("{}", plain(at));
        }
        Config::Set { pairs } => apply(&pairs, &[])?,
        Config::Unset { keys, pairs } => apply(&pairs, &keys)?,
        Config::Path { app } => println!("{}", path_name(app.unwrap_or(here))),
        Config::Init { app } => {
            let app = app.unwrap_or(here);
            let path = path(app)?;
            if let Some(p) = path.parent() {
                fs::create_dir_all(p)?;
            }
            fs::File::create_new(&path)
                .with_context(|| path.display().to_string())?
                .write_all(template(app).as_bytes())?;
            println!("{}", path.display());
        }
        Config::Check => {
            for app in [here, here.other()] {
                if app.installed() {
                    table(&path(app)?).with_context(|| path_name(app))?;
                }
            }
            let found = files()?;
            let settings: Settings = merge(&found).try_into()?;
            settings.check()?;
            for (app, _) in &found {
                println!("Valid: {}", path_name(*app));
            }
            for (app, data) in &found {
                for (section, values) in data {
                    for name in values.as_table().into_iter().flat_map(|t| t.keys()) {
                        let owner = schema::owner(section, name).unwrap_or(App::Lunar);
                        let wins = found
                            .iter()
                            .find(|(a, _)| *a == owner && owner != *app)
                            .and_then(|(_, t)| t.get(section)?.get(name));
                        if wins.is_some_and(|w| Some(w) != values.get(name)) {
                            println!(
                                "{section}.{name} in {} has no effect, {} decides it",
                                path_name(*app),
                                path_name(owner)
                            );
                        }
                    }
                }
            }
        }
        Config::Show => print!("{}", toml::to_string_pretty(&read()?)?),
        Config::Edit { app } => {
            let app = app.unwrap_or(here);
            let path = path(app)?;
            if !path.exists() {
                manage(Some(Config::Init { app: Some(app) }))?;
            }
            let e = env::var("VISUAL")
                .or_else(|_| env::var("EDITOR"))
                .unwrap_or_else(|_| "vi".into());
            let mut args = e.split_whitespace();
            if !Command::new(args.next().context("empty editor")?)
                .args(args)
                .arg(&path)
                .status()?
                .success()
            {
                bail!("editor failed");
            }
            manage(Some(Config::Check))?;
        }
    }
    Ok(())
}
#[cfg(test)]
mod tests {
    use super::*;
    fn generated(app: App) -> String {
        let name = app.name();
        let initial = toml::Table::try_from(Settings::default()).unwrap();
        let mut text = format!(
            "# {} settings. A line that starts with # shows the default.\n\
             # Remove the # to change it, or run: {name} config set KEY VALUE\n",
            app.title()
        );
        let mut last = "";
        for key in KEYS.iter().filter(|k| k.app == app) {
            let (section, short) = key.name.split_once('.').unwrap();
            if section != last {
                text += &format!("\n[{section}]\n");
                last = section;
            }
            text += &format!("# {}\n", key.help);
            text += &format!("# {short} = {}\n", find(&initial, key.name).unwrap());
        }
        let (provider, hooks) = match app {
            App::Lunar => (
                "# transcribe = \"speech\"\n# export = \"encoder\"\n",
                "# after_export = [\"custom\"]\n# on_image_open = [\"custom\"]\n",
            ),
            App::Solar => (
                "# capture = \"custom-capture\"\n",
                "# after_capture = [\"custom\"]\n# after_record = [\"custom\"]\n",
            ),
        };
        text += &format!(
            "\n[modules]\n# {name} modules disable visual_search\n# {name} modules enable visual_search\n\
             \n[providers]\n# The name on the right is one of your extensions below.\n\
             # ocr = \"custom\"\n# visual_search = \"custom\"\n{provider}\
             \n[hooks]\n{hooks}\
             \n# [extensions.custom]\n# command = \"/home/me/bin/read-image\"\n# args = [\"--plain\"]\n"
        );
        if app == App::Lunar {
            text += "\n[bindings]\n# \"Ctrl+Shift+O\" = \"custom\"\n\n[profiles.quiet]\nmute = \"yes\"\n";
        }
        text
    }
    #[test]
    fn templates_follow_the_table() {
        for app in [App::Lunar, App::Solar] {
            let file = format!("{}/assets/{}.toml", env!("CARGO_MANIFEST_DIR"), app.name());
            if env::var_os("BLESS").is_some() {
                fs::write(&file, generated(app)).unwrap();
            }
            let text = fs::read_to_string(&file).unwrap();
            assert_eq!(text, generated(app), "run BLESS=1 cargo test templates");
            parse(&text).unwrap();
        }
    }
    #[test]
    fn table_covers_every_setting() {
        let initial = toml::Table::try_from(Settings::default()).unwrap();
        let mut names: Vec<String> = ["viewer", "playback", "capture", "record"]
            .iter()
            .flat_map(|s| {
                let section = initial[*s].as_table().unwrap();
                section.keys().map(move |k| format!("{s}.{k}"))
            })
            .collect();
        let mut keys: Vec<_> = KEYS.iter().map(|k| k.name.to_owned()).collect();
        names.sort();
        keys.sort();
        assert_eq!(names, keys);
        parse("").unwrap();
    }
    #[test]
    fn owner_decides_and_the_other_file_fills_in() {
        let lunar = "[viewer]\nslideshow_seconds=9\n[capture]\nhold_ms=300\ncursor=true\n[modules]\ntext=false";
        let solar = "[capture]\nhold_ms=400\n[viewer]\nslideshow_seconds=2\n[modules]\ntext=true\ncapture=false";
        let files = vec![
            (App::Lunar, toml::from_str(lunar).unwrap()),
            (App::Solar, toml::from_str(solar).unwrap()),
        ];
        let c: Settings = merge(&files).try_into().unwrap();
        assert_eq!(c.capture.hold_ms, 400);
        assert_eq!(c.viewer.slideshow_seconds, 9.);
        assert!(c.capture.cursor && !c.active("text") && !c.active("capture"));
    }
    #[test]
    fn earlier_record_settings_load() {
        let old = parse(
            "[record]\nquality='hevc444'\nfps=120\ncamera_position='tl'\ncamera_size=30\nindicator=false\nreplay_seconds=0",
        )
        .unwrap()
        .record;
        assert_eq!(
            [&old.codec, &old.color, &old.quality, &old.fps],
            ["hevc", "444", "high", "120"]
        );
        assert_eq!((&*old.camera_box, &*old.controls), ("tl 30", "never"));
        assert_eq!(old.replay_seconds, 300);
        let plain = parse("[record]\nquality='h264'\nindicator=true\nreplay_seconds=5")
            .unwrap()
            .record;
        assert_eq!([&*plain.codec, &*plain.quality], ["h264", "high"]);
        assert_eq!((&*plain.controls, plain.replay_seconds), ("auto", 15));
        let both = parse(
            "[record]\nquality='h264'\ncodec='av1'\ncamera_position='tl'\ncamera_box='0.1,0.2,0.3'",
        )
        .unwrap()
        .record;
        assert_eq!([&*both.codec, &*both.camera_box], ["av1", "0.1,0.2,0.3"]);
    }
    #[test]
    fn bad_config_rejected() {
        for s in [
            "[modules]\nvideoo=false",
            "[playback]\nvolume=nan",
            "[capture]\nhold_ms=0",
            "[record]\nquality='good'",
            "[record]\nfps=241",
            "[record]\ncamera_box='middle'",
            "[record]\nsource='region 1,2'",
            "[viewer]\nbackground='red'",
            "[providers]\nocr='missing'",
            "[extensions.bad]\ncommand='bash'",
        ] {
            assert!(parse(s).is_err(), "{s}");
        }
    }
}
