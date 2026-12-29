#[derive(Debug, PartialEq)]
pub enum Step<T> {
    Show(T, i64),
    Repeat(i64),
}

/// Sorts pictures into the slots of a fixed frame grid, at most one per slot. The grid never moves,
/// so a late picture cannot push out the punctual one after it. The newest rejected picture is held
/// back and fills the next slot if nothing else does, which keeps the final state of a screen that
/// stops changing.
pub struct Grid<T> {
    fps: i64,
    constant: bool,
    last: Option<i64>,
    held: Option<(T, i64)>,
}

impl<T> Grid<T> {
    pub fn new(fps: u32, constant: bool) -> Self {
        Self {
            fps: i64::from(fps),
            constant,
            last: None,
            held: None,
        }
    }

    pub fn time(&self, slot: i64) -> i64 {
        (slot * 1_000_000 + self.fps / 2) / self.fps
    }

    fn slot(&self, at: i64) -> i64 {
        (at * self.fps + 500_000).div_euclid(1_000_000)
    }

    fn position(&self, slot: i64, at: i64) -> i64 {
        if self.constant { self.time(slot) } else { at }
    }

    fn fill(&mut self, before: i64, steps: &mut Vec<Step<T>>) {
        let Some(last) = self.last else {
            return;
        };
        let mut next = last + 1;
        if next < before
            && let Some((held, at)) = self.held.take()
        {
            steps.push(Step::Show(held, self.position(next, at)));
            self.last = Some(next);
            next += 1;
        }
        if self.constant && next < before {
            steps.extend((next..before).map(|slot| Step::Repeat(self.time(slot))));
            self.last = Some(before - 1);
        }
    }

    pub fn arrive(&mut self, picture: T, at: i64) -> Vec<Step<T>> {
        let mut steps = Vec::new();
        let slot = self.slot(at);
        if self.last.is_some_and(|last| slot <= last) {
            self.held = Some((picture, at));
            return steps;
        }
        self.fill(slot, &mut steps);
        self.held = None;
        steps.push(Step::Show(picture, self.position(slot, at)));
        self.last = Some(slot);
        steps
    }

    pub fn settle(&mut self, before: i64) -> Vec<Step<T>> {
        let mut steps = Vec::new();
        self.fill(self.slot(before), &mut steps);
        steps
    }
}

#[cfg(test)]
mod test {
    use super::{Grid, Step};

    fn shown(steps: Vec<Step<u32>>) -> Vec<(Option<u32>, i64)> {
        steps
            .into_iter()
            .map(|s| match s {
                Step::Show(p, at) => (Some(p), at),
                Step::Repeat(at) => (None, at),
            })
            .collect()
    }

    #[test]
    fn a_quiet_screen_keeps_its_final_state() {
        let mut g = Grid::new(1, false);
        let mut out = vec![];
        for (picture, at) in [
            (0, 0),
            (1, 400_000),
            (2, 1_100_000),
            (3, 1_200_000),
            (4, 1_300_000),
            (5, 5_000_000),
        ] {
            out.extend(shown(g.arrive(picture, at)));
        }
        let only: Vec<_> = out.iter().map(|(p, _)| p.unwrap()).collect();
        assert_eq!(only, [0, 2, 4, 5]);
        g.arrive(6, 5_100_000);
        assert_eq!(shown(g.settle(9_000_000)), [(Some(6), 5_100_000)]);
    }

    #[test]
    fn a_constant_rate_has_no_holes() {
        let mut g = Grid::new(4, true);
        let mut out = vec![];
        for (picture, at) in [(0, 0), (1, 240_000), (2, 260_000), (3, 1_010_000)] {
            out.extend(shown(g.arrive(picture, at)));
        }
        out.extend(shown(g.settle(2_000_000)));
        let times: Vec<_> = out.iter().map(|(_, at)| *at).collect();
        assert_eq!(times, (0..8).map(|i| i * 250_000).collect::<Vec<_>>());
        let pictures: Vec<_> = out.iter().map(|(p, _)| *p).collect();
        assert_eq!(pictures[..5], [Some(0), Some(1), Some(2), None, Some(3)]);
    }

    #[test]
    fn keeps_every_picture_of_a_jittery_source() {
        for (fps, jitter) in [(60, 4_000.), (165, 2_000.)] {
            let mut g = Grid::new(fps, false);
            let mut kept = 0;
            for i in 0..10_000u32 {
                let wobble = jitter * f64::from(i.wrapping_mul(2_654_435_761) >> 16) / 65_536.;
                let at = f64::from(i) * 1e6 / f64::from(fps) + wobble;
                kept += g.arrive(i, at as i64).len();
            }
            kept += g.settle(i64::MAX / 1_000_000).len();
            assert!(kept >= 9_999, "{fps} fps kept {kept}");
        }
    }
}
