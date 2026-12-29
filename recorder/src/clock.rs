use std::sync::Mutex;

pub const MS: i64 = 1_000_000;

fn read(clock: libc::clockid_t) -> i64 {
    let mut t = libc::timespec {
        tv_sec: 0,
        tv_nsec: 0,
    };
    unsafe { libc::clock_gettime(clock, &mut t) };
    t.tv_sec * 1_000_000_000 + t.tv_nsec
}

pub fn now() -> i64 {
    read(libc::CLOCK_MONOTONIC)
}

/// Drivers stamp pictures in microseconds of either clock. Anything else counts as just now.
pub fn from_stamp(us: i64) -> i64 {
    let now = now();
    let near = |t: i64| (now - t).abs() < 1_000 * MS;
    let as_steady = us.saturating_mul(1000);
    let as_system = as_steady.saturating_sub(read(libc::CLOCK_REALTIME) - now);
    [as_steady, as_system]
        .into_iter()
        .find(|t| near(*t))
        .unwrap_or(now)
}

#[derive(Default)]
struct State {
    began: Option<i64>,
    ended: Option<i64>,
    base: i64,
}

#[derive(Default)]
pub struct Timeline(Mutex<State>);

impl Timeline {
    pub fn begin(&self, at: i64) {
        let mut s = self.0.lock().unwrap();
        s.began = Some(at);
        s.ended = None;
    }

    pub fn end(&self, at: i64) {
        self.0.lock().unwrap().ended = Some(at);
    }

    pub fn close(&self) {
        let mut s = self.0.lock().unwrap();
        if let (Some(began), Some(ended)) = (s.began, s.ended) {
            s.base += (ended - began).max(0) / 1000;
        }
        s.began = None;
        s.ended = None;
    }

    /// File position in microseconds, or nothing for moments outside the current stretch.
    pub fn place(&self, at: i64) -> Option<i64> {
        let s = self.0.lock().unwrap();
        let began = s.began?;
        (at >= began && s.ended.is_none_or(|end| at < end)).then(|| s.base + (at - began) / 1000)
    }

    pub fn start(&self) -> i64 {
        self.0.lock().unwrap().base
    }

    /// Position of any moment in 48 kHz sound samples, also outside the stretch.
    pub fn sample(&self, at: i64) -> i64 {
        let s = self.0.lock().unwrap();
        let within = s.began.map_or(0, |began| at - began);
        ((i128::from(s.base) * 1000 + i128::from(within)) * 48 / 1_000_000) as i64
    }

    pub fn moment(&self, place: i64) -> Option<i64> {
        let s = self.0.lock().unwrap();
        Some(s.began? + (place - s.base).max(0) * 1000)
    }

    pub fn length(&self) -> i64 {
        let s = self.0.lock().unwrap();
        s.base
            + s.began
                .map_or(0, |b| (s.ended.unwrap_or_else(now) - b).max(0) / 1000)
    }
}

#[cfg(test)]
mod test {
    use super::Timeline;

    #[test]
    fn pauses_take_no_room() {
        let t = Timeline::default();
        assert_eq!(t.place(5_000), None);
        t.begin(10_000_000);
        assert_eq!(t.place(9_000_000), None);
        assert_eq!(t.place(12_000_000), Some(2_000));
        assert_eq!(t.moment(2_000), Some(12_000_000));
        t.end(15_000_000);
        assert_eq!(t.place(15_000_000), None);
        t.close();
        assert_eq!(t.length(), 5_000);
        t.begin(80_000_000);
        assert_eq!(t.place(80_000_000), Some(5_000));
        assert_eq!(t.place(81_000_000), Some(6_000));
        assert_eq!(t.sample(81_000_000), 288);
    }
}
