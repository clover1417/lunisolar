use std::{
    collections::HashMap,
    os::unix::process::CommandExt,
    path::PathBuf,
    process::{Child, Command, Stdio},
};

use log::warn;
use zbus::{Connection, Variant};

fn program(name: &str) -> PathBuf {
    std::env::current_exe()
        .ok()
        .and_then(|p| Some(p.parent()?.join(name)))
        .filter(|p| p.exists())
        .unwrap_or_else(|| name.into())
}

pub fn launch(name: &str, args: &[&str]) {
    if let Some(mut child) = spawn(name, args) {
        std::thread::spawn(move || child.wait());
    }
}

fn spawn(name: &str, args: &[&str]) -> Option<Child> {
    let mut command = Command::new(program(name));
    // SIGINT and SIGTERM belong to this recorder's signalfd, not to its children.
    unsafe {
        command.pre_exec(|| {
            let mut signals = std::mem::zeroed();
            libc::sigemptyset(&mut signals);
            for signal in [libc::SIGINT, libc::SIGTERM, libc::SIGHUP] {
                libc::sigaddset(&mut signals, signal);
            }
            let error = libc::pthread_sigmask(libc::SIG_UNBLOCK, &signals, std::ptr::null_mut());
            if error != 0 {
                return Err(std::io::Error::from_raw_os_error(error));
            }
            Ok(())
        });
    }
    command
        .args(args)
        .stdin(Stdio::null())
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .process_group(0)
        .spawn()
        .inspect_err(|e| warn!("{name} did not start: {e}"))
        .ok()
}

pub fn notify(title: &str, text: &str) {
    let hints: HashMap<&str, Variant> =
        HashMap::from([("desktop-entry", "org.lunarsolar.Solar".into())]);
    let actions: [&str; 0] = [];
    let message = (
        "Solar",
        0u32,
        "org.lunarsolar.Solar",
        title,
        text,
        actions.as_slice(),
        hints,
        -1i32,
    );
    let sent = zbus::block_on(async {
        let bus = Connection::session().await?;
        let (name, path) = (
            "org.freedesktop.Notifications",
            "/org/freedesktop/Notifications",
        );
        bus.call_method(Some(name), path, Some(name), "Notify", &message)
            .await
    });
    if let Err(e) = sent {
        warn!("no notification: {e}");
    }
}

/// Lifetime of the bus connection determines how long the desktop holds this request.
pub fn inhibit() -> zbus::Result<Connection> {
    zbus::block_on(async {
        let bus = Connection::session().await?;
        let options: HashMap<&str, Variant> =
            HashMap::from([("reason", "Recording with Solar".into())]);
        let name = "org.freedesktop.portal.Desktop";
        let path = "/org/freedesktop/portal/desktop";
        let idle_and_suspend = 8u32 | 4u32;
        bus.call_method(
            Some(name),
            path,
            Some("org.freedesktop.portal.Inhibit"),
            "Inhibit",
            &("", idle_and_suspend, options),
        )
        .await?;
        Ok(bus)
    })
}

pub struct Indicator {
    child: Option<Child>,
    tries: u8,
}

impl Indicator {
    pub fn start() -> Self {
        let mut indicator = Self {
            child: None,
            tries: 0,
        };
        indicator.poll();
        indicator
    }

    pub fn poll(&mut self) {
        if let Some(child) = &mut self.child {
            match child.try_wait() {
                Ok(None) => return,
                Ok(Some(status)) if status.success() => self.tries = 3,
                _ => {}
            }
            self.child = None;
        }
        if self.tries < 3 {
            let args = if self.tries < 2 {
                &["--indicator"][..]
            } else {
                &["--indicator", "--plain"]
            };
            self.tries += 1;
            self.child = spawn("solar-capture", args);
        }
    }
}
