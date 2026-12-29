#[derive(Clone, Copy, Debug, PartialEq)]
pub(crate) struct Rect {
    pub x0: i32,
    pub y0: i32,
    pub x1: i32,
    pub y1: i32,
}

impl Rect {
    pub fn width(&self) -> i32 {
        self.x1 - self.x0
    }
    pub fn height(&self) -> i32 {
        self.y1 - self.y0
    }
    fn join(&mut self, other: &Rect) {
        self.x0 = self.x0.min(other.x0);
        self.y0 = self.y0.min(other.y0);
        self.x1 = self.x1.max(other.x1);
        self.y1 = self.y1.max(other.y1);
    }
    fn contains(&self, other: &Rect) -> bool {
        self.x0 <= other.x0 && self.x1 >= other.x1 && self.y0 <= other.y0 && self.y1 >= other.y1
    }
    fn beside(&self, other: &Rect) -> f32 {
        let shared = self.y1.min(other.y1) - self.y0.max(other.y0);
        shared as f32 / self.height().min(other.height()).max(1) as f32
    }
}

pub(crate) struct Gray {
    pub width: usize,
    pub height: usize,
    pub data: Vec<u8>,
}

impl Gray {
    fn slope(&self, x: usize, y: usize) -> i32 {
        let at = |x: usize, y: usize| i32::from(self.data[y * self.width + x]);
        let across = (at(x + 1, y) - at(x - 1, y)).abs();
        let down = (at(x, y + 1) - at(x, y - 1)).abs();
        across.max(down)
    }

    // Isolated flecks of texture have much the same contrast as their surroundings.
    fn distinct(&self, a: Rect) -> bool {
        if a.height() > 64
            || a.width() > 4 * a.height()
            || a.y0 < 3
            || a.y1 + 2 >= self.height as i32
        {
            return true;
        }
        let mean = |top, bottom| {
            let mut sum = 0;
            for y in top..bottom {
                for x in a.x0..a.x1 {
                    sum += self.slope(x as usize, y as usize);
                }
            }
            sum / ((bottom - top) * a.width())
        };
        let background = (mean(a.y0 - 2, a.y0) + mean(a.y1, a.y1 + 2)) / 2;
        background < 7 || mean(a.y0, a.y1) >= (3 * background).min(40)
    }

    fn half(&self) -> Gray {
        let (width, height) = (self.width / 2, self.height / 2);
        let mut data = Vec::with_capacity(width * height);
        for y in 0..height {
            let top = &self.data[2 * y * self.width..][..self.width];
            let low = &self.data[(2 * y + 1) * self.width..][..self.width];
            data.extend((0..width).map(|x| {
                let sum = [top[2 * x], top[2 * x + 1], low[2 * x], low[2 * x + 1]];
                (sum.iter().map(|&v| u16::from(v)).sum::<u16>() / 4) as u8
            }));
        }
        Gray {
            width,
            height,
            data,
        }
    }
}

struct Part {
    area: Rect,
    pixels: u32,
    rim: u32,
}

fn find(parent: &mut [u32], mut n: u32) -> u32 {
    while parent[n as usize] != n {
        parent[n as usize] = parent[parent[n as usize] as usize];
        n = parent[n as usize];
    }
    n
}

fn unite(parent: &mut [u32], a: u32, b: u32) {
    let (a, b) = (find(parent, a), find(parent, b));
    if a != b {
        parent[a.max(b) as usize] = a.min(b);
    }
}

fn parts(image: &Gray) -> Vec<Part> {
    let (w, h) = (image.width, image.height);
    if w < 3 || h < 3 {
        return vec![];
    }
    let slope = |x, y| image.slope(x, y);
    let mut histogram = [0_u32; 256];
    let step = ((w * h) as f64 / 60_000.0).sqrt().ceil().max(1.0) as usize;
    for y in (1..h - 1).step_by(step) {
        for x in (1..w - 1).step_by(step) {
            histogram[slope(x, y) as usize] += 1;
        }
    }
    let half = histogram.iter().sum::<u32>() / 2;
    let mut seen = 0;
    let median = histogram
        .iter()
        .position(|&n| {
            seen += n;
            seen > half
        })
        .unwrap_or(0) as i32;
    let threshold = (20 + 5 * median / 2).min(70);

    #[derive(Clone, Copy)]
    struct Run {
        x0: i32,
        x1: i32,
        y: i32,
    }
    let mut runs: Vec<Run> = vec![];
    let mut parent: Vec<u32> = vec![];
    let mut scan = vec![];
    let mut previous = 0..0;
    for y in 1..h - 1 {
        let begin = runs.len();
        let mut above = previous.start;
        scan.clear();
        let mut x = 1;
        while x < w - 1 {
            if slope(x, y) <= threshold {
                x += 1;
                continue;
            }
            let start = x;
            while x < w - 1 && slope(x, y) > threshold {
                x += 1;
            }
            scan.push(Run {
                x0: start as i32,
                x1: x as i32,
                y: y as i32,
            });
        }
        // Reject wide bands of texture before connecting them to the adjacent letters.
        // Require two more dense scanlines to distinguish a band from thin strokes.
        for group in scan.chunk_by(|a, b| b.x0 - a.x1 <= 6) {
            let xs = group[0].x0 as usize..group[group.len() - 1].x1 as usize;
            let dense = |row: usize| {
                row + 1 < h
                    && xs.clone().filter(|&x| slope(x, row) > threshold).count() * 100
                        >= xs.len() * 93
            };
            if xs.len() >= 128
                && group.iter().map(|r| (r.x1 - r.x0) as usize).sum::<usize>() * 4 >= xs.len() * 3
                && ((y >= 3 && dense(y - 1) && dense(y - 2)) || (dense(y + 1) && dense(y + 2)))
            {
                continue;
            }
            runs.extend_from_slice(group);
        }
        for n in begin..runs.len() {
            let id = n as u32;
            let (x0, x1) = (runs[n].x0, runs[n].x1);
            parent.push(id);
            while above < previous.end && runs[above].x1 < x0 {
                above += 1;
            }
            let mut touching = above;
            while touching < previous.end && runs[touching].x0 <= x1 {
                unite(&mut parent, touching as u32, id);
                touching += 1;
            }
        }
        previous = begin..runs.len();
    }

    let mut index = vec![u32::MAX; runs.len()];
    let mut result: Vec<Part> = vec![];
    for (n, run) in runs.iter().enumerate() {
        let root = find(&mut parent, n as u32) as usize;
        let area = Rect {
            x0: run.x0,
            y0: run.y,
            x1: run.x1,
            y1: run.y + 1,
        };
        if index[root] == u32::MAX {
            index[root] = result.len() as u32;
            result.push(Part {
                area,
                pixels: 0,
                rim: 0,
            });
        } else {
            result[index[root] as usize].area.join(&area);
        }
    }
    const RIM: i32 = 4;
    for (n, run) in runs.iter().enumerate() {
        let root = find(&mut parent, n as u32) as usize;
        let part = &mut result[index[root] as usize];
        let length = run.x1 - run.x0;
        part.pixels += length as u32;
        let a = part.area;
        part.rim += if run.y < a.y0 + RIM || run.y >= a.y1 - RIM {
            length
        } else {
            let left = (run.x1.min(a.x0 + RIM) - run.x0).max(0);
            let right = (run.x1 - run.x0.max(a.x1 - RIM)).max(0);
            (left + right).min(length)
        } as u32;
    }
    result
}

/// A text line. A photo taken at an angle gives a slope, in pixels down per pixel right.
/// The box is upright: rows are measured at the middle of the line.
#[derive(Clone, Copy, Debug)]
pub(crate) struct Line {
    pub area: Rect,
    pub slope: f32,
    pub bullet: Option<Rect>,
}

impl Line {
    fn at(&self, x: i32) -> Rect {
        let drop = self.drop_at(x as f32).round() as i32;
        Rect {
            y0: self.area.y0 + drop,
            y1: self.area.y1 + drop,
            ..self.area
        }
    }
    pub fn drop_at(&self, x: f32) -> f32 {
        self.slope * (x - (self.area.x0 + self.area.x1) as f32 / 2.0)
    }
    pub fn bounds(&self) -> Rect {
        let lean = (self.slope.abs() * self.area.width() as f32 / 2.0).round() as i32;
        Rect {
            y0: self.area.y0 - lean,
            y1: self.area.y1 + lean,
            ..self.area
        }
    }
}

struct Fragment {
    area: Rect,
    glyphs: Vec<Rect>,
    line: Line,
}

impl Fragment {
    fn add(&mut self, area: &Rect, glyphs: impl IntoIterator<Item = Rect>) {
        self.area.join(area);
        self.glyphs.extend(glyphs);
        self.line = self.fit();
    }
    fn height(&self, tenth: usize) -> i32 {
        let mut heights: Vec<_> = self.glyphs.iter().map(Rect::height).collect();
        heights.sort_unstable();
        heights[(heights.len() * tenth / 10).min(heights.len() - 1)]
    }
    fn size(&self) -> i32 {
        self.height(7)
    }
    fn fit(&self) -> Line {
        let level = Line {
            area: self.area,
            slope: 0.0,
            bullet: None,
        };
        let (width, size) = (self.area.width(), self.size());
        if self.area.height() * 10 < size * 15 || width < size * 4 || self.glyphs.len() < 4 {
            return level;
        }
        let step = self.glyphs.len().div_ceil(80);
        let some: Vec<_> = self.glyphs.iter().step_by(step).collect();
        let mut slopes = vec![];
        for (n, a) in some.iter().enumerate() {
            for b in &some[n + 1..] {
                let across = (b.x0 + b.x1 - a.x0 - a.x1) as f32 / 2.0;
                if across.abs() * 3.0 > width as f32 {
                    let down = (b.y0 + b.y1 - a.y0 - a.y1) as f32 / 2.0;
                    slopes.push(down / across);
                }
            }
        }
        if slopes.is_empty() {
            return level;
        }
        slopes.sort_by(f32::total_cmp);
        let slope = slopes[slopes.len() / 2];
        if slope.abs() * (width as f32) < size as f32 * 0.35 || slope.abs() > 0.4 {
            return level;
        }
        let mut line = Line {
            area: self.area,
            slope,
            bullet: None,
        };
        let edge = |g: &Rect, y: i32| y as f32 - line.drop_at((g.x0 + g.x1) as f32 / 2.0);
        let top = self
            .glyphs
            .iter()
            .map(|g| edge(g, g.y0))
            .fold(f32::MAX, f32::min);
        let low = self
            .glyphs
            .iter()
            .map(|g| edge(g, g.y1))
            .fold(f32::MIN, f32::max);
        line.area.y0 = top.floor() as i32;
        line.area.y1 = low.ceil() as i32;
        line
    }
    /// Takes interface icons off both ends, and keeps a list dot apart from the letters.
    fn trim(&mut self, image: &Gray) {
        if self.line.slope != 0.0 {
            return;
        }
        let mut columns: Vec<Rect> = vec![];
        self.glyphs.sort_by_key(|g| g.x0);
        for g in &self.glyphs {
            match columns.last_mut() {
                Some(last) if g.x0 < last.x1 => last.join(g),
                _ => columns.push(*g),
            }
        }
        let mut bullet = None;
        for front in [true, false] {
            if columns.len() < 2 {
                break;
            }
            if !front {
                columns.reverse();
            }
            let gap = |a: &Rect, b: &Rect| (b.x0 - a.x1).max(a.x0 - b.x1);
            let (mark, rest) = (columns[0], &columns[1..]);
            let mut text = rest[0];
            rest.iter().for_each(|column| text.join(column));
            let (base, tall) = letters(image, text);
            let mut spaces: Vec<_> = rest
                .windows(2)
                .map(|pair| gap(&pair[0], &pair[1]))
                .filter(|space| space * 4 > tall)
                .collect();
            spaces.sort_unstable();
            let space = spaces.get(spaces.len() / 2).copied().unwrap_or(0);
            let apart = gap(&mark, &rest[0]);
            let (w, h) = (mark.width(), mark.height());
            let round = w * 2 >= h && w * 10 <= h * 17;
            if round && apart * 10 >= tall * 6 && apart * 10 >= space * 14 {
                let rise = base - (mark.y0 + mark.y1) / 2;
                let dot = h * 20 <= tall * 13 && rise * 5 > tall && rise * 5 < tall * 4;
                if h * 100 >= tall * 112 || (dot && front) {
                    bullet = bullet.or(dot.then_some(mark));
                    columns.remove(0);
                }
            }
            if !front {
                columns.reverse();
            }
        }
        let (left, right) = (columns[0].x0, columns[columns.len() - 1].x1);
        self.glyphs.retain(|g| g.x0 >= left && g.x1 <= right);
        self.area = self.glyphs[0];
        for g in &self.glyphs {
            self.area.join(g);
        }
        self.line = self.fit();
        self.line.bullet = bullet;
    }
}

fn ink(image: &Gray, x0: i32, x1: i32, y: i32) -> i32 {
    let row = &image.data[y as usize * image.width..][..image.width];
    (x0.max(1)..x1.min(image.width as i32 - 1))
        .filter(|&x| (i32::from(row[x as usize + 1]) - i32::from(row[x as usize - 1])).abs() > 24)
        .count() as i32
}

/// The baseline of a line of text and the height of its capitals.
fn letters(image: &Gray, area: Rect) -> (i32, i32) {
    let rows: Vec<_> = (area.y0..area.y1)
        .map(|y| ink(image, area.x0, area.x1, y))
        .collect();
    let most = rows.iter().copied().max().unwrap_or(0);
    let body = |&n: &i32| n * 5 >= most * 2;
    let top = rows.iter().position(body).unwrap_or(0) as i32;
    let base = rows
        .iter()
        .rposition(body)
        .map_or(area.height(), |n| n as i32 + 1);
    let tall = if base * 5 < (base - top) * 6 {
        (base - top) * 7 / 5
    } else {
        base
    };
    (area.y0 + base, tall)
}

fn cut(image: &Gray, area: Rect, usual: i32) -> Vec<Rect> {
    if area.height() * 10 <= usual * 17 {
        return vec![area];
    }
    let rows: Vec<_> = (area.y0..area.y1)
        .map(|y| ink(image, area.x0, area.x1, y))
        .collect();
    let mean = rows.iter().sum::<i32>() / area.height();
    let edge = (usual * 3 / 5) as usize;
    let Some((at, least)) = (edge..rows.len().saturating_sub(edge))
        .map(|n| (n, rows[n]))
        .min_by_key(|&(_, ink)| ink)
    else {
        return vec![];
    };
    if least * 100 > mean * 40 {
        return vec![];
    }
    let middle = area.y0 + at as i32;
    let above = Rect { y1: middle, ..area };
    let below = Rect {
        y0: middle + 1,
        ..area
    };
    [above, below]
        .into_iter()
        .flat_map(|half| cut(image, half, usual))
        .collect()
}

fn chain(glyphs: &[Rect], image: &Gray) -> Vec<Fragment> {
    const CELL: i32 = 32;
    let columns = image.width as i32 / CELL + 1;
    let rows = image.height as i32 / CELL + 1;
    let mut grid = vec![vec![]; (columns * rows) as usize];
    for (n, g) in glyphs.iter().enumerate() {
        for row in g.y0 / CELL..=(g.y1 - 1) / CELL {
            grid[(row * columns + g.x0 / CELL) as usize].push(n);
        }
    }
    let mut parent: Vec<u32> = (0..glyphs.len() as u32).collect();
    for (n, g) in glyphs.iter().enumerate() {
        for row in g.y0 / CELL..=(g.y1 - 1) / CELL {
            let reach = g.x1 + g.height() * 2;
            for column in g.x0 / CELL..=(reach / CELL).min(columns - 1) {
                for &m in &grid[(row * columns + column) as usize] {
                    let o = &glyphs[m];
                    if m == n || o.x0 < g.x0 {
                        continue;
                    }
                    let (low, high) = (g.height().min(o.height()), g.height().max(o.height()));
                    let gap = o.x0 - g.x1;
                    if high * 10 <= low * 24 && gap * 10 <= high * 8 && g.beside(o) >= 0.55 {
                        unite(&mut parent, n as u32, m as u32);
                    }
                }
            }
        }
    }
    let mut slot = vec![usize::MAX; glyphs.len()];
    let mut found: Vec<Fragment> = vec![];
    for (n, g) in glyphs.iter().enumerate() {
        let root = find(&mut parent, n as u32) as usize;
        if slot[root] == usize::MAX {
            slot[root] = found.len();
            found.push(Fragment {
                area: *g,
                glyphs: vec![*g],
                line: Line {
                    area: *g,
                    slope: 0.0,
                    bullet: None,
                },
            });
        } else {
            let f = &mut found[slot[root]];
            f.area.join(g);
            f.glyphs.push(*g);
        }
    }
    for f in &mut found {
        f.line = f.fit();
    }
    found
}

fn merge(found: &mut Vec<Fragment>) {
    found.sort_by_key(|f| f.area.x0);
    let mut n = 0;
    while n < found.len() {
        let (area, size) = (found[n].area, found[n].size());
        let next = (n + 1..found.len())
            .take_while(|&m| found[m].area.x0 <= area.x1 + size * 3)
            .find(|&m| {
                let (other, s) = (found[m].line.at(found[m].area.x0), found[m].size());
                let here = found[n].line.at(area.x1.min(other.x0));
                let em = here.height().max(other.height());
                let alike = size.max(s) * 10 <= size.min(s) * 22;
                alike && here.beside(&other) >= 0.6 && (other.x0 - area.x1) * 10 <= em * 9
            });
        if let Some(m) = next {
            let other = found.remove(m);
            found[n].add(&other.area, other.glyphs);
        } else {
            n += 1;
        }
    }
}

pub(crate) fn lines(image: &Gray) -> Vec<Line> {
    if image.width * image.height > 12_000_000 {
        let half = image.half();
        let mut found = lines(&half);
        for line in &mut found {
            let r = line.area;
            line.area = Rect {
                x0: r.x0 * 2,
                y0: r.y0 * 2,
                x1: (r.x1 * 2 + 1).min(image.width as i32),
                y1: (r.y1 * 2 + 1).min(image.height as i32),
            };
        }
        return found;
    }
    let tallest = (image.height as i32 * 3 / 5).clamp(24, 600);
    let mut glyphs = vec![];
    let mut marks = vec![];
    for part in parts(image) {
        let (w, h) = (part.area.width(), part.area.height());
        let frame = w >= 16 && h >= 16 && part.rim * 100 >= part.pixels * 90;
        let rule = (h <= 4 && w > 24) || (w <= 4 && h > 48) || w > h * 16 || h > w * 16;
        if frame || rule || h > tallest || part.pixels < 4 {
            continue;
        }
        if h >= 6 {
            glyphs.push(part.area);
        } else {
            marks.push(part.area);
        }
    }

    let mut found = chain(&glyphs, image);
    let mut loose = vec![];
    found.retain(|f| {
        let usual = f.height(5);
        let tall = f.line.area.height() * 10;
        let tied = tall > f.height(9) * 16 || (f.glyphs.len() > 2 && tall > usual * 23);
        if tied {
            loose.push((f.area, usual));
        }
        !tied
    });
    for (area, usual) in loose {
        let inside: Vec<_> = glyphs
            .iter()
            .filter(|g| g.x0 >= area.x0 && g.x1 <= area.x1 && g.y0 >= area.y0 && g.y1 <= area.y1)
            .flat_map(|&g| cut(image, g, usual))
            .collect();
        found.extend(chain(&inside, image));
    }

    merge(&mut found);
    // Textured frames and table grids can form a single connected component.
    // Remove the enclosing shape before short words are assigned to it as punctuation.
    let rows: Vec<_> = found
        .iter()
        .filter(|f| f.area.width() >= f.line.area.height() * 2)
        .map(|f| f.area)
        .collect();
    found.retain(|f| {
        !rows
            .iter()
            .any(|row| f.line.area.height() > 2 * row.height() && f.area.contains(row))
    });

    let sizes: Vec<_> = found.iter().map(|f| f.line).collect();
    found.retain(|f| {
        let small = f.glyphs.len() <= 2
            && sizes.iter().any(|o| {
                let o = o.at(f.area.x0);
                let reach = o.height();
                f.area.height() * 2 <= o.height()
                    && f.area.x0 >= o.x0 - reach
                    && f.area.x1 <= o.x1 + reach
                    && f.area.y0 >= o.y0 - reach / 5
                    && f.area.y1 <= o.y1 + reach / 3
            });
        if small {
            marks.push(f.area);
        }
        !small
    });

    // Fit only after assigning all marks. Otherwise each speck extends the row's reach.
    for mark in &marks {
        let best = found
            .iter_mut()
            .filter(|f| {
                let a = f.line.at(mark.x0);
                let reach = a.height();
                mark.x0 >= a.x0 - reach
                    && mark.x1 <= a.x1 + reach
                    && mark.y0 >= a.y0 - reach * 2 / 5
                    && mark.y1 <= a.y1 + reach * 2 / 5
            })
            .min_by_key(|f| {
                let a = f.line.at(mark.x0);
                (a.y0 - mark.y1)
                    .max(mark.y0 - a.y1)
                    .max(a.x0 - mark.x1)
                    .max(mark.x0 - a.x1)
            });
        if let Some(f) = best {
            f.area.join(mark);
            f.glyphs.push(*mark);
        }
    }
    for f in &mut found {
        f.line = f.fit();
        f.trim(image);
    }
    found.retain(|f| image.distinct(f.area));
    let mut lines: Vec<_> = found.iter().map(|f| f.line).collect();
    let all: Vec<_> = lines.iter().map(Line::bounds).collect();
    lines.retain(|line| {
        let a = line.bounds();
        !all.iter()
            .any(|o| *o != a && o.height() <= 2 * a.height() && o.contains(&a))
    });
    lines.sort_by_key(|line| (line.area.y0, line.area.x0));
    lines
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Rows of letter-like boxes. Every block is x, y, letter height, letters, slope.
    fn picture(blocks: &[(i32, i32, i32, i32, f32)]) -> Gray {
        let (width, height) = (900_usize, 400_usize);
        let mut data = vec![250; width * height];
        for &(x, y, size, letters, slope) in blocks {
            for n in 0..letters {
                if n % 6 == 5 {
                    continue;
                }
                let left = x + n * size * 7 / 10;
                let top = y + (slope * (left - x) as f32).round() as i32;
                for row in top..top + size {
                    for column in left..left + size / 2 {
                        let stroke = row < top + size / 6 || (column - left) < size / 6;
                        if stroke {
                            data[row as usize * width + column as usize] = 20;
                        }
                    }
                }
            }
        }
        Gray {
            width,
            height,
            data,
        }
    }

    #[test]
    fn columns_and_sizes_stay_apart() {
        let page = picture(&[
            (40, 20, 40, 14, 0.0),
            (40, 100, 14, 30, 0.0),
            (40, 124, 14, 30, 0.0),
            (420, 100, 14, 30, 0.0),
            (420, 124, 14, 30, 0.0),
        ]);
        let found = lines(&page);
        assert_eq!(found.len(), 5, "{found:?}");
        assert!(found.iter().all(|l| l.slope == 0.0));
        assert!(found[1].area.x1 < 400 && found[2].area.x0 >= 415);
        assert!((19..=20).contains(&found[0].area.y0) && (60..=61).contains(&found[0].area.y1));
    }

    #[test]
    fn a_tilted_line_is_level_after_its_slope() {
        let found = lines(&picture(&[(40, 60, 20, 50, 0.06), (40, 95, 20, 50, 0.06)]));
        assert_eq!(found.len(), 2, "{found:?}");
        for line in found {
            assert!((line.slope - 0.06).abs() < 0.01, "{line:?}");
            assert!(line.area.height() < 28, "{line:?}");
        }
    }

    #[test]
    fn frames_and_rules_are_not_text() {
        let mut page = picture(&[(60, 60, 16, 12, 0.0)]);
        for x in 30..300 {
            for y in [40, 100, 200] {
                page.data[y * page.width + x] = 0;
            }
        }
        for y in 40..100 {
            page.data[y * page.width + 30] = 0;
            page.data[y * page.width + 299] = 0;
        }
        let found = lines(&page);
        assert_eq!(found.len(), 1, "{found:?}");
        assert!(found[0].area.x0 >= 58 && found[0].area.y1 <= 78);
    }

    fn blot(page: &mut Gray, x: i32, y: i32, w: i32, h: i32) {
        for row in y..y + h {
            for column in x..x + w {
                page.data[row as usize * page.width + column as usize] = 20;
            }
        }
    }

    #[test]
    fn punctuation_does_not_bridge_columns() {
        let mut page = picture(&[(40, 60, 16, 10, 0.0), (300, 60, 16, 10, 0.0)]);
        for x in (156..294).step_by(8) {
            blot(&mut page, x, 72, 2, 2);
        }
        let found = lines(&page);
        assert_eq!(found.len(), 2, "{found:?}");
        assert!(
            found[0].area.x1 < 170 && found[1].area.x0 > 280,
            "{found:?}"
        );
    }

    #[test]
    fn icons_dots_and_tracks_are_told_from_letters() {
        let mut page = picture(&[]);
        for y in [40, 100, 160] {
            blot(&mut page, 80, y, 8, 16);
            for n in 1..9 {
                blot(&mut page, 80 + n * 12, y + 5, 8, 11);
            }
        }
        blot(&mut page, 48, 37, 22, 22);
        blot(&mut page, 59, 107, 7, 7);
        blot(&mut page, 64, 160, 7, 16);
        blot(&mut page, 80, 300, 500, 6);
        blot(&mut page, 300, 294, 18, 18);
        let found = lines(&page);
        assert_eq!(found.len(), 3, "{found:?}");
        assert!(
            found[0].area.x0 >= 78 && found[0].bullet.is_none(),
            "{found:?}"
        );
        assert!(
            found[1].area.x0 >= 78 && found[1].bullet.is_some(),
            "{found:?}"
        );
        assert!(
            found[2].area.x0 <= 64 && found[2].bullet.is_none(),
            "{found:?}"
        );
    }
}
