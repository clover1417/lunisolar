use crate::{
    cli::{Action, Modules, View, seconds},
    config::{self, Settings},
    schema::{App, MODULES},
};
use anyhow::{Context, Result, bail, ensure};
use serde_json::json;
use std::{
    env,
    ffi::OsString,
    os::unix::process::CommandExt,
    path::{Path, PathBuf},
    process::Command,
};

pub fn sibling(name: &str) -> Result<PathBuf> {
    Ok(env::current_exe()?
        .parent()
        .context("missing binary directory")?
        .join(match name {
            "capture" => "solar-capture".into(),
            "record" => "solar-record".into(),
            _ => format!("lunar-{name}"),
        }))
}
pub fn component(name: &str) -> Result<Command> {
    let bin = sibling(name)?;
    let (app, package) = match name {
        "gui" => (App::Lunar, "lunar-gui"),
        "capture" => (App::Solar, "solar"),
        "record" => (App::Solar, "solar-record"),
        _ => (App::here(), "lunar-text"),
    };
    ensure!(
        bin.is_file(),
        "{}",
        if app.installed() {
            format!("this needs the {package} package, which is not installed")
        } else {
            format!(
                "{} does this and it is not installed. Add the {package} package",
                app.title()
            )
        }
    );
    Ok(Command::new(bin))
}
pub fn execute(c: &mut Command) -> Result<()> {
    Err(c.exec()).with_context(|| format!("could not start {}", c.get_program().to_string_lossy()))
}
pub fn remote(s: &str) -> bool {
    ["https://", "http://", "rtsp://", "rtmp://", "rtsps://"]
        .iter()
        .any(|prefix| s.starts_with(prefix))
}
fn media_path(s: &str) -> Result<String> {
    if remote(s) || s == "-" {
        return Ok(s.into());
    }
    let p = Path::new(s);
    ensure!(p.exists(), "file not found: {s}");
    Ok(std::path::absolute(p)?.to_string_lossy().into_owned())
}
fn installed(c: &Settings, name: &str) -> Result<bool> {
    Ok(match name {
        "terminal" => cfg!(feature = "terminal"),
        "export" => cfg!(feature = "export"),
        "playback" => {
            env::current_exe()?
                .parent()
                .context("missing binary directory")?
                .join("../lib/lunar/liblunar-video.so")
                .is_file()
                || c.providers.contains_key("playback")
        }
        "color" => {
            sibling("capture")?.is_file()
                || sibling("gui")?.is_file()
                || c.providers.contains_key("color")
        }
        "text" => sibling("text")?.is_file() || c.providers.contains_key("ocr"),
        "capture" | "record" | "gui" => sibling(name)?.is_file() || c.providers.contains_key(name),
        "transcribe" => c.providers.contains_key("transcribe"),
        "comparison" | "annotation" | "image" => sibling("gui")?.is_file(),
        _ => true,
    })
}
fn settings_for_gui(
    c: &Settings,
    view: &View,
    editing: bool,
    compare: bool,
) -> Result<serde_json::Value> {
    let options = view.playback(c.options(&view.profile)?)?;
    let extensions: Vec<_> = c
        .extensions
        .iter()
        .filter_map(|(name, e)| (e.enabled && c.active("extensions")).then_some(name))
        .collect();
    let mut modules = c.modules.clone();
    let mut missing = vec![];
    for &(name, _) in MODULES {
        if !installed(c, name)? {
            modules.insert(name.into(), false);
            missing.push(name);
        }
    }
    Ok(
        json!({"viewer":c.viewer,"options":options,"modules":modules,"missing":missing,
        "edit":editing,"compare":compare,"fit":view.fit,"fullscreen":view.fullscreen,
        "bindings":c.bindings,"extensions":extensions,"providers":c.providers.keys().collect::<Vec<_>>(),
        "search_provider":c.providers.get("visual_search"),"hooks":c.hooks.keys().collect::<Vec<_>>(),"config":config::path(App::Lunar)?,
        "apps":{"lunar":App::Lunar.installed(),"solar":App::Solar.installed()}}),
    )
}
fn open(c: &Settings, mut view: View, editing: bool, compare: bool, play: bool) -> Result<()> {
    c.require("gui")?;
    if editing {
        c.require("annotation")?
    }
    if compare {
        c.require("comparison")?
    }
    if play {
        c.require("playback")?
    }
    let action = if editing {
        "edit"
    } else if compare {
        "comparison"
    } else if play {
        "playback"
    } else {
        "open"
    };
    let mut session = settings_for_gui(c, &view, editing, compare)?;
    session["play"] = json!(play);
    for f in &mut view.files {
        if remote(f) {
            c.require("streaming")?;
            if let Some(mut cmd) = c.provider("streaming")? {
                let out = cmd.arg(&*f).output()?;
                ensure!(out.status.success(), "stream resolver failed");
                *f = String::from_utf8(out.stdout)?.trim().into();
                ensure!(remote(f), "resolver must return a supported URL");
            }
        }
        *f = media_path(f)?;
    }
    if let Some(mut cmd) = c.provider(action)? {
        return execute(
            cmd.env("LUNAR_SESSION", session.to_string())
                .args(view.files),
        );
    }
    execute(
        component("gui")?
            .env("LUNAR_SESSION", session.to_string())
            .arg("--")
            .args(view.files),
    )
}
pub fn record_settings(cmd: &mut Command, c: &Settings) {
    for role in ["open", "edit"] {
        let provider = c.providers.get(role).filter(|name| {
            c.active("extensions") && c.extensions.get(*name).is_some_and(|ext| ext.enabled)
        });
        cmd.env(
            format!("SOLAR_{}_PROVIDER", role.to_uppercase()),
            provider.map(String::as_str).unwrap_or_default(),
        );
    }
    cmd.env("SOLAR_DIR", config::expand(&c.record.directory))
        .env("SOLAR_FILENAME", &c.record.filename)
        .env(
            "SOLAR_APP_FOLDERS",
            if c.record.app_folders { "1" } else { "0" },
        )
        .env(
            "SOLAR_RECORD",
            serde_json::to_string(&c.record).unwrap_or_default(),
        )
        .env(
            "SOLAR_HOOK",
            if c.active("extensions") && c.hooks.contains_key("after_record") {
                "1"
            } else {
                "0"
            },
        )
        .env("SOLAR_CLICK", &c.capture.on_click)
        .env(
            "SOLAR_NOTIFY",
            if c.capture.notification { "1" } else { "0" },
        );
}
fn capture(c: &Settings, args: &[OsString]) -> Result<()> {
    c.require("capture")?;
    if let Some(mut custom) = c.provider("capture")? {
        return execute(custom.args(args));
    }
    execute(&mut capture_command(c, args)?)
}
pub fn capture_command(c: &Settings, args: &[OsString]) -> Result<Command> {
    let cfg = &c.capture;
    let mut cmd = component("capture")?;
    record_settings(&mut cmd, c);
    cmd.env(
        "SOLAR_OVERLAY_RECORD",
        if c.active("record")
            && (sibling("record")?.is_file() || c.providers.contains_key("record"))
        {
            "1"
        } else {
            "0"
        },
    );
    cmd.env(
        "SOLAR_OVERLAY_MOTION",
        if c.capture.animation { "1" } else { "0" },
    )
    .env(
        "SOLAR_OVERLAY_TEXT",
        if c.active("text") && installed(c, "text")? {
            "1"
        } else {
            "0"
        },
    )
    .env(
        "SOLAR_OVERLAY_INK",
        if c.active("annotation") { "1" } else { "0" },
    );
    let search = c.providers.get("visual_search");
    let enabled = c.active("visual_search")
        && search.is_none_or(|name| {
            c.active("extensions") && c.extensions.get(name).is_some_and(|ext| ext.enabled)
        });
    cmd.env("SOLAR_OVERLAY_SEARCH", if enabled { "1" } else { "0" })
        .env(
            "SOLAR_OVERLAY_PROVIDER",
            search.map(String::as_str).unwrap_or_default(),
        );
    for (k, v) in [
        (
            "--directory",
            config::expand(&cfg.directory).display().to_string(),
        ),
        ("--filename", cfg.filename.clone()),
        ("--hold-ms", cfg.hold_ms.to_string()),
        ("--on-click", cfg.on_click.clone()),
    ] {
        if !args
            .iter()
            .any(|x| x == k || x.to_string_lossy().starts_with(&format!("{k}=")))
        {
            cmd.arg(k).arg(v);
        }
    }
    if !cfg.clipboard {
        cmd.arg("--no-copy");
    }
    if !cfg.notification {
        cmd.arg("--no-notify");
    }
    if cfg.cursor {
        cmd.arg("--cursor");
    }
    if c.active("extensions") && c.hooks.contains_key("after_capture") {
        cmd.arg("--hook");
    }
    if args.iter().any(|x| x == "--serve") {
        let launch: Vec<_> = env::args_os()
            .skip(1)
            .map(|x| x.to_string_lossy().into_owned())
            .collect();
        let files = [config::path(App::Solar)?, config::path(App::Lunar)?];
        cmd.env(
            "SOLAR_RELOAD",
            json!({"launch": launch, "files": files}).to_string(),
        );
    }
    cmd.args(args);
    Ok(cmd)
}
fn info(file: &str, json: bool) -> Result<()> {
    let mut cmd = Command::new("ffprobe");
    cmd.args([
        "-v",
        "error",
        "-show_format",
        "-show_streams",
        "-show_chapters",
    ]);
    if json {
        cmd.args(["-of", "json"]);
    } else {
        cmd.args(["-show_entries","format=filename,duration,bit_rate,size,format_name:stream=index,codec_type,codec_name,width,height,avg_frame_rate,color_transfer,pix_fmt,sample_rate,channels:stream_tags=language,title:stream_side_data=rotation","-of","default=nokey=0:noprint_wrappers=1"]);
    }
    execute(cmd.arg("-i").arg(file))
}
fn status(c: &Settings, op: Option<Modules>) -> Result<()> {
    match op {
        Some(Modules::Enable { names }) => config::set_modules(names, true),
        Some(Modules::Disable { names }) => config::set_modules(names, false),
        _ => {
            let json = matches!(op, Some(Modules::List { json: true }));
            let mut items = Vec::new();
            for &(name, app) in MODULES {
                let built = installed(c, name)?;
                let state = if !c.active(name) {
                    "disabled"
                } else if name == "transcribe" && !built {
                    "needs provider"
                } else if !built {
                    "not installed"
                } else {
                    "enabled"
                };
                if json {
                    items.push(json!({"module":name,"state":state,"installed":built,
                        "app":app.map_or("both", App::name)}));
                } else {
                    println!("{name:<16} {:<8} {state}", app.map_or("both", App::name));
                }
            }
            if json {
                println!("{}", serde_json::to_string_pretty(&items)?)
            }
            Ok(())
        }
    }
}

pub fn dispatch(c: Settings, action: Action) -> Result<()> {
    match action {
        Action::Open(v) => open(&c, v, false, false, false),
        Action::Edit(v) => open(&c, v, true, false, false),
        Action::Play(v) => open(&c, v, false, false, true),
        Action::Compare { left, right } => open(
            &c,
            View {
                files: vec![left, right],
                ..Default::default()
            },
            false,
            true,
            false,
        ),
        Action::Modules { op } => status(&c, op),
        Action::Info { file, json } => {
            c.require("metadata")?;
            if remote(&file) {
                c.require("streaming")?;
            }
            if let Some(mut cmd) = c.provider("metadata")? {
                return execute(cmd.arg(file));
            }
            info(&media_path(&file)?, json)
        }
        #[cfg(feature = "terminal")]
        Action::Tui(v) => {
            c.require("terminal")?;
            if let Some(mut cmd) = c.provider("terminal")? {
                return execute(cmd.args(v.files));
            }
            crate::terminal::run(&c, v)
        }
        #[cfg(feature = "export")]
        Action::Export(e) => {
            c.require("export")?;
            if let Some(mut cmd) = c.provider("export")? {
                return execute(cmd.args(env::args_os().skip(2)));
            }
            crate::export::run(&c, e)
        }
        Action::Shot { args } => capture(&c, &args),
        Action::Record { args } => crate::record::run(&c, args),
        Action::Screen => crate::record::run(&c, vec!["setup".into()]),
        Action::Voice | Action::Camera => {
            c.require("record")?;
            let mut cmd = component("capture")?;
            record_settings(&mut cmd, &c);
            execute(cmd.arg(if matches!(action, Action::Voice) {
                "--voice"
            } else {
                "--camera"
            }))
        }
        Action::Preferences => {
            let role = if App::here() == App::Solar {
                "capture"
            } else {
                "gui"
            };
            execute(component(role)?.arg("--preferences"))
        }
        Action::Color => {
            c.require("color")?;
            if let Some(mut cmd) = c.provider("color")? {
                return execute(&mut cmd);
            }
            execute(component("capture")?.arg("--color"))
        }
        Action::Ocr {
            file,
            live,
            json,
            at,
            page,
            region,
            model,
        } => {
            c.require("text")?;
            let mut cmd = match c.provider("ocr")? {
                Some(cmd) => cmd,
                None => {
                    let mut helper = component("text")?;
                    if env::var_os("OMP_THREAD_LIMIT").is_none() {
                        helper.env("OMP_THREAD_LIMIT", "1");
                    }
                    helper
                }
            };
            if live && !c.providers.contains_key("ocr") {
                cmd.arg("--live");
            } else if json || live {
                cmd.arg("--json");
            }
            if let Some(t) = at {
                cmd.arg("--at").arg(seconds(&t)?.to_string());
            }
            if let Some(n) = page {
                cmd.arg("--page").arg(n.to_string());
            }
            if let Some(s) = region {
                cmd.arg("--region").arg(s);
            }
            if let Some(s) = model {
                cmd.arg("--model").arg(s);
            }
            if remote(&file) {
                c.require("streaming")?;
            }
            execute(cmd.arg(media_path(&file)?))
        }
        Action::Transcribe { file } => {
            c.require("transcribe")?;
            execute(
                c.provider("transcribe")?
                    .context("configure providers.transcribe")?
                    .arg(media_path(&file)?),
            )
        }
        Action::Run { name, args } => execute(c.extension(&name)?.args(args)),
        Action::Hook { event, args } => c.hook(&event, &args),
        Action::Config { .. } | Action::Completions { .. } => bail!("handled before settings load"),
    }
}
