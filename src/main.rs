#![forbid(unsafe_code)]
mod cli;
mod config;
#[cfg(feature = "export")]
mod export;
mod host;
mod record;
mod schema;
#[cfg(feature = "terminal")]
mod terminal;

use anyhow::Result;
use clap::FromArgMatches;
use cli::{Action, Cli};
use schema::App;
use std::ffi::OsString;

fn main() -> std::process::ExitCode {
    match run() {
        Ok(()) => std::process::ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("{}: {error:#}", App::here().name());
            std::process::ExitCode::FAILURE
        }
    }
}

fn arguments(tree: &clap::Command) -> Result<Vec<OsString>> {
    let mut args: Vec<_> = std::env::args_os().collect();
    let first = args.get(1).map(|s| s.to_string_lossy().into_owned());
    let known = matches!(
        first.as_deref(),
        Some("--help" | "-h" | "help" | "--version" | "-V")
    );
    match (App::here(), first) {
        _ if known => (),
        (App::Solar, None) => args.extend(["shot".into(), "--region".into(), "--edit".into()]),
        (App::Solar, Some(s)) if s.starts_with('-') => args.insert(1, "shot".into()),
        (App::Solar, Some(s)) if matches!(&*s, "start" | "stop" | "pause" | "resume") => {
            args.insert(1, "record".into())
        }
        (App::Lunar, None) => args.push("open".into()),
        (App::Lunar, Some(s))
            if s == "-"
                || !s.starts_with('-')
                    && !tree
                        .get_subcommands()
                        .any(|c| c.get_name() == s || c.get_all_aliases().any(|a| a == s)) =>
        {
            args.insert(1, "open".into())
        }
        _ => (),
    }
    if args.get(1).is_some_and(|s| s == "help") {
        args.remove(1);
        args.push("--help".into());
    }
    Ok(args)
}

fn run() -> Result<()> {
    let here = App::here();
    let tree = cli::command(here, App::installed);
    let args = arguments(&tree)?;
    let matches = tree.get_matches_from(args);
    match Cli::from_arg_matches(&matches)?.action {
        Action::Config { op } => config::manage(op),
        Action::Completions { shell } => {
            let mut tree = cli::command(here, App::installed);
            clap_complete::generate(shell, &mut tree, here.name(), &mut std::io::stdout());
            Ok(())
        }
        action => host::dispatch(config::read()?, action),
    }
}
