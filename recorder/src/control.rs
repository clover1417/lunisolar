use std::{
    fs::{self, File, OpenOptions},
    io::{self, BufRead, BufReader, Read, Write},
    os::{
        fd::{AsRawFd, RawFd},
        unix::{
            fs::OpenOptionsExt,
            net::{UnixListener, UnixStream},
        },
    },
    path::PathBuf,
    process::ExitCode,
    time::Duration,
};

use anyhow::{Context, Result};

pub fn socket() -> PathBuf {
    let folder = std::env::var_os("XDG_RUNTIME_DIR").map_or_else(std::env::temp_dir, PathBuf::from);
    folder.join("solar-record.sock")
}

struct Client {
    id: u64,
    stream: UnixStream,
    inbox: Vec<u8>,
    outbox: Vec<u8>,
    watching: bool,
    closing: bool,
}

pub struct Control {
    listener: UnixListener,
    clients: Vec<Client>,
    count: u64,
    _lock: File,
}

impl Control {
    pub fn open() -> Result<Option<Self>> {
        let path = socket();
        let mut lock = path.clone().into_os_string();
        lock.push(".lock");
        let lock = OpenOptions::new()
            .create(true)
            .truncate(false)
            .write(true)
            .mode(0o600)
            .open(&lock)
            .with_context(|| format!("Cannot use {}", PathBuf::from(&lock).display()))?;
        if unsafe { libc::flock(lock.as_raw_fd(), libc::LOCK_EX | libc::LOCK_NB) } != 0 {
            return Ok(None);
        }
        let _ = fs::remove_file(&path);
        let listener =
            UnixListener::bind(&path).with_context(|| format!("Cannot use {}", path.display()))?;
        listener.set_nonblocking(true)?;
        Ok(Some(Self {
            listener,
            clients: Vec::new(),
            count: 0,
            _lock: lock,
        }))
    }

    pub fn handles(&self) -> Vec<RawFd> {
        std::iter::once(self.listener.as_raw_fd())
            .chain(self.clients.iter().map(|c| c.stream.as_raw_fd()))
            .collect()
    }

    pub fn take(&mut self) -> Vec<(u64, String)> {
        while let Ok((stream, _)) = self.listener.accept() {
            if stream.set_nonblocking(true).is_ok() && self.clients.len() < 32 {
                self.count += 1;
                self.clients.push(Client {
                    id: self.count,
                    stream,
                    inbox: Vec::new(),
                    outbox: Vec::new(),
                    watching: false,
                    closing: false,
                });
            }
        }
        let mut lines = Vec::new();
        self.clients.retain_mut(|c| {
            let mut data = [0; 1024];
            let open = loop {
                match c.stream.read(&mut data) {
                    Ok(0) => break false,
                    Ok(n) => c.inbox.extend_from_slice(&data[..n]),
                    Err(e) if e.kind() == io::ErrorKind::Interrupted => {}
                    Err(e) => break e.kind() == io::ErrorKind::WouldBlock,
                }
            };
            while let Some(end) = c.inbox.iter().position(|b| *b == b'\n') {
                let line: Vec<u8> = c.inbox.drain(..=end).collect();
                lines.push((c.id, String::from_utf8_lossy(&line).trim().to_owned()));
            }
            // A client may close its side right after asking
            (open || lines.iter().any(|(id, _)| *id == c.id)) && c.inbox.len() < 4096
        });
        lines
    }

    pub fn watch(&mut self, id: u64) {
        for c in self.clients.iter_mut().filter(|c| c.id == id) {
            c.watching = true;
        }
    }

    pub fn watches(&self, id: u64) -> bool {
        self.clients.iter().any(|c| c.id == id && c.watching)
    }

    pub fn watched(&self) -> bool {
        self.clients.iter().any(|c| c.watching)
    }

    pub fn answer(&mut self, id: u64, line: &str) {
        for c in self.clients.iter_mut().filter(|c| c.id == id) {
            c.outbox.extend_from_slice(line.as_bytes());
            c.outbox.push(b'\n');
            c.closing = !c.watching;
        }
        self.flush();
    }

    pub fn tell(&mut self, line: &str) {
        for c in self.clients.iter_mut().filter(|c| c.watching) {
            c.outbox.extend_from_slice(line.as_bytes());
            c.outbox.push(b'\n');
        }
        self.flush();
    }

    pub fn flush(&mut self) {
        self.clients.retain_mut(|c| {
            while !c.outbox.is_empty() {
                match c.stream.write(&c.outbox) {
                    Ok(0) => return false,
                    Ok(n) => drop(c.outbox.drain(..n)),
                    Err(e) if e.kind() == io::ErrorKind::Interrupted => {}
                    // Someone who stops reading must not fill our memory
                    Err(e) if e.kind() == io::ErrorKind::WouldBlock => {
                        return c.outbox.len() < 1 << 18;
                    }
                    Err(_) => return false,
                }
            }
            !c.closing
        });
    }
}

impl Drop for Control {
    fn drop(&mut self) {
        let _ = fs::remove_file(socket());
    }
}

pub fn ask(command: &str) -> Option<String> {
    let mut stream = UnixStream::connect(socket()).ok()?;
    stream
        .set_read_timeout(Some(Duration::from_secs(20)))
        .ok()?;
    stream.write_all(format!("{command}\n").as_bytes()).ok()?;
    let mut line = String::new();
    BufReader::new(stream).read_line(&mut line).ok()?;
    Some(line.trim().to_owned())
}

pub fn send(command: &str) -> ExitCode {
    if command == "watch" {
        let Ok(mut stream) = UnixStream::connect(socket()) else {
            return nothing();
        };
        if stream.write_all(b"watch\n").is_ok() {
            let _ = io::copy(&mut stream, &mut io::stdout());
        }
        return ExitCode::SUCCESS;
    }
    if UnixStream::connect(socket()).is_err() {
        return nothing();
    }
    match ask(command) {
        Some(answer) if !answer.is_empty() => {
            println!("{answer}");
            if answer == "error" {
                ExitCode::FAILURE
            } else {
                ExitCode::SUCCESS
            }
        }
        _ => {
            eprintln!("The recording did not answer");
            ExitCode::FAILURE
        }
    }
}

fn nothing() -> ExitCode {
    eprintln!("Nothing is recording. Start with solar record start.");
    ExitCode::FAILURE
}
