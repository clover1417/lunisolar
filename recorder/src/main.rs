mod camera;
mod clock;
mod control;
mod desktop;
mod device;
mod grab;
mod inventory;
mod options;
mod pace;
mod pipeline;
mod portal;
mod pulse;
mod session;
mod shape;
mod sound;
mod studio;
mod wayland;
mod writer;
mod x11;

use std::process::ExitCode;

use clap::Parser;
use log::{LevelFilter, Log, Metadata, Record};

struct Printer;

impl Log for Printer {
    fn enabled(&self, _: &Metadata) -> bool {
        true
    }

    fn log(&self, record: &Record) {
        if record.target().starts_with("solar") {
            eprintln!(
                "{}: {}",
                record.level().as_str().to_lowercase(),
                record.args()
            );
        }
    }

    fn flush(&self) {}
}

fn main() -> ExitCode {
    unsafe { libc::umask(0o077) };
    let args = options::Args::parse();
    let level = std::env::var("SOLAR_LOG")
        .ok()
        .and_then(|l| l.parse().ok())
        .unwrap_or(LevelFilter::Off);
    if log::set_logger(&Printer).is_ok() {
        log::set_max_level(level);
    }
    let chatty = if level >= LevelFilter::Debug {
        ffmpeg_next::log::Level::Info
    } else {
        ffmpeg_next::log::Level::Quiet
    };
    ffmpeg_next::log::set_level(chatty);
    match args.command.first().map(String::as_str) {
        None => session::record(&args),
        Some("list") if args.command.len() == 1 => {
            inventory::show(&args);
            ExitCode::SUCCESS
        }
        Some("start") if args.command.len() == 1 => {
            if session::already_running() {
                ExitCode::SUCCESS
            } else {
                session::record(&args)
            }
        }
        Some(_) => control::send(&args.command.join(" ")),
    }
}
