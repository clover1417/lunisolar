#include "words.h"
#include "insight.h"
#include <QClipboard>
#include <QDir>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QProcess>
#include <QRegularExpression>
#include <QTextBoundaryFinder>
#include <QtConcurrentRun>
#include <algorithm>
#include <cmath>
#include <numeric>

namespace Words {
namespace {
constexpr qreal End = 1e9;

qreal middle(QList<qreal> values, qreal fallback = 0) {
    if (values.isEmpty())
        return fallback;
    auto at = values.begin() + values.size() / 2;
    std::nth_element(values.begin(), at, values.end());
    return *at;
}
qreal shared(qreal a, qreal b, qreal c, qreal d) {
    return qMin(b, d) - qMax(a, c);
}
bool above(const QRectF& a, const QRectF& b) {
    return shared(a.left(), a.right(), b.left(), b.right()) > 0;
}
bool beside(const QRectF& a, const QRectF& b) {
    return qAbs(a.center().y() - b.center().y()) <= .4 * qMin(a.height(), b.height());
}
qreal distance(const QRectF& r, QPointF p) {
    const qreal x = std::max({r.left() - p.x(), p.x() - r.right(), 0.});
    const qreal y = std::max({r.top() - p.y(), p.y() - r.bottom(), 0.});
    return std::hypot(x, y);
}
bool bullet(const QString& word) {
    static const QRegularExpression mark(R"(^([•·▪◦‣*+\-\x{2013}]|\(?[0-9]{1,3}[.)]|\(?[a-zA-Z][.)])$)");
    return mark.match(word).hasMatch();
}

class Order {
    const QList<Line>& lines;
    using Set = QList<int>;
    int part = 0, last = 0;

    qreal height(const Set& set) const {
        QList<qreal> all;
        for (int n : set)
            all.append(lines[n].area.height());
        return qMax(1., middle(all));
    }
    QRectF extent(const Set& set) const {
        QRectF r;
        for (int n : set)
            r |= lines[n].area;
        return r;
    }
    QList<Set> split(Set set, bool rows, qreal gap) const {
        auto low = [&](int n) { return rows ? lines[n].area.top() : lines[n].area.left(); };
        auto high = [&](int n) { return rows ? lines[n].area.bottom() : lines[n].area.right(); };
        std::stable_sort(set.begin(), set.end(), [&](int a, int b) { return low(a) < low(b); });
        QList<Set> parts;
        qreal reach = -End;
        for (int n : set) {
            if (parts.isEmpty() || low(n) > reach + gap)
                parts.append(Set());
            parts.last().append(n);
            reach = qMax(reach, high(n));
        }
        return parts;
    }
    bool prose(const Set& set) const {
        const QRectF area = extent(set);
        if (set.size() < 3 || area.width() < 10 * height(set))
            return false;
        int full = 0;
        QList<qreal> tops;
        for (int n : set) {
            full += lines[n].area.width() > .82 * area.width();
            tops.append(lines[n].area.top());
        }
        std::sort(tops.begin(), tops.end());
        QList<qreal> steps;
        for (int i = 1; i < tops.size(); i++)
            steps.append(tops[i] - tops[i - 1]);
        return full * 2 >= set.size() && middle(steps) < 2.2 * height(set);
    }
    bool tied(const Set& a, const Set& b) const {
        auto level = [&](const Set& from, const Set& to) {
            const QRectF span = extent(to);
            int all = 0, met = 0;
            for (int n : from) {
                const QRectF& r = lines[n].area;
                if (r.center().y() < span.top() || r.center().y() > span.bottom())
                    continue;
                all++;
                met += std::any_of(to.begin(), to.end(), [&](int m) {
                    return qAbs(r.center().y() - lines[m].area.center().y()) <=
                           .3 * qMin(r.height(), lines[m].area.height());
                });
            }
            return std::pair{all, met};
        };
        const Set& few = a.size() <= b.size() ? a : b;
        const Set& many = a.size() <= b.size() ? b : a;
        const auto [all, met] = level(few, many);
        if (!met || met < .8 * few.size())
            return false;
        if (extent(few).width() < 3 * height(few))
            return true;
        const auto [others, matched] = level(many, few);
        return matched >= .75 * others && !(prose(a) || prose(b));
    }
    bool column(const Set& set) const {
        return set.size() >= 3 || (set.size() == 2 && extent(set).width() > 8 * height(set));
    }
    QList<QList<Set>> columns(const Set& set) const {
        const auto parts = split(set, false, .5 * height(set));
        QList<QList<Set>> groups;
        for (const Set& part : parts) {
            if (!groups.isEmpty() && tied(groups.last().last(), part))
                groups.last().append(part);
            else
                groups.append(QList<Set>{part});
        }
        for (const auto& group : groups)
            if (group.size() == 1 && groups.size() > 1 && !column(group.first()))
                return {};
        return groups.size() > 1 || (!groups.isEmpty() && groups.first().size() > 1)
                   ? groups
                   : QList<QList<Set>>{};
    }
    void across(const Set& set) {
        Set sorted = set;
        std::stable_sort(sorted.begin(), sorted.end(), [&](int a, int b) {
            return lines[a].area.center().y() < lines[b].area.center().y();
        });
        QList<Set> table;
        for (int n : sorted) {
            if (!table.isEmpty() && beside(lines[table.last().first()].area, lines[n].area))
                table.last().append(n);
            else
                table.append(Set{n});
        }
        for (Set& cells : table) {
            std::sort(cells.begin(), cells.end(),
                      [&](int a, int b) { return lines[a].area.left() < lines[b].area.left(); });
            add(cells);
        }
    }
    void add(const Set& cells) {
        rows.append(cells);
        parts.append(part);
    }
    void cut(const Set& set) {
        if (set.size() < 2) {
            if (!set.isEmpty())
                add(set);
            return;
        }
        const qreal h = height(set);
        const auto parts = split(set, true, 2.2 * h);
        if (parts.size() > 1) {
            for (const Set& part : parts)
                cut(part);
            return;
        }
        if (const auto groups = columns(set); !groups.isEmpty()) {
            for (const auto& group : groups) {
                part = ++last;
                if (group.size() == 1)
                    cut(group.first());
                else {
                    Set joined;
                    for (const Set& part : group)
                        joined += part;
                    across(joined);
                }
            }
            part = ++last;
            return;
        }
        const auto bands = split(set, true, -.2 * h);
        if (bands.size() < 2) {
            tangled(set);
            return;
        }
        int first = 0, last = -1, most = 0;
        for (int i = 0; i < bands.size(); i++) {
            Set run = bands[i];
            for (int j = i + 1; j < bands.size(); j++) {
                run += bands[j];
                if (split(run, false, .5 * h).size() < 2)
                    break;
                if (run.size() > most && !columns(run).isEmpty()) {
                    first = i;
                    last = j;
                    most = run.size();
                }
            }
        }
        if (last < 0) {
            for (const Set& band : bands)
                band.size() == set.size() ? tangled(band) : cut(band);
            return;
        }
        Set before, run, after;
        for (int i = 0; i < bands.size(); i++)
            (i < first ? before : i <= last ? run : after) += bands[i];
        cut(before);
        cut(run);
        cut(after);
    }
    void tangled(Set set) {
        std::stable_sort(set.begin(), set.end(), [&](int a, int b) {
            const QRectF &p = lines[a].area, &q = lines[b].area;
            return p.top() != q.top() ? p.top() < q.top() : p.left() < q.left();
        });
        if (set.size() > 250) {
            across(set);
            return;
        }
        auto precedes = [&](int a, int b) {
            const QRectF &p = lines[a].area, &q = lines[b].area;
            if (above(p, q))
                return p.top() < q.top();
            if (p.right() > q.left())
                return false;
            return std::none_of(set.begin(), set.end(), [&](int n) {
                const QRectF& r = lines[n].area;
                return n != a && n != b && above(r, p) && above(r, q) &&
                       r.center().y() > qMin(p.center().y(), q.center().y()) &&
                       r.center().y() < qMax(p.center().y(), q.center().y());
            });
        };
        QList<QList<int>> later(set.size());
        QList<int> waits(set.size(), 0);
        for (int i = 0; i < set.size(); i++)
            for (int j = 0; j < set.size(); j++)
                if (i != j && precedes(set[i], set[j])) {
                    later[i].append(j);
                    waits[j]++;
                }
        for (int left = set.size(); left; left--) {
            int next = -1;
            for (int i = 0; i < set.size(); i++)
                if (waits[i] >= 0 && (next < 0 || waits[i] < waits[next]))
                    next = i;
            waits[next] = -1;
            for (int j : std::as_const(later[next]))
                if (waits[j] > 0)
                    waits[j]--;
            const int n = set[next];
            if (!rows.isEmpty() && beside(lines[rows.last().last()].area, lines[n].area) &&
                lines[n].area.left() >= lines[rows.last().last()].area.right())
                rows.last().append(n);
            else
                add(Set{n});
        }
    }

  public:
    QList<QList<int>> rows;
    QList<int> parts;
    explicit Order(const QList<Line>& lines) : lines(lines) {
        Set set(lines.size());
        std::iota(set.begin(), set.end(), 0);
        cut(set);
    }
};
} // namespace

QPolygonF Line::shape(qreal left, qreal right) const {
    const qreal top = area.top() - up, bottom = area.bottom() + down;
    return {{left, top + rise(left)},
            {right, top + rise(right)},
            {right, bottom + rise(right)},
            {left, bottom + rise(left)},
            {left, top + rise(left)}};
}

QUrl address(QString word) {
    static const QString open = "([{<\"'“‘«", close = ")]}>\"'”’».,;:!?…";
    while (!word.isEmpty() && open.contains(word.front()))
        word.remove(0, 1);
    while (!word.isEmpty() && close.contains(word.back())) {
        if (word.back() == ')' && word.count('(') >= word.count(')'))
            break;
        word.chop(1);
    }
    static const QRegularExpression mail(
        R"(^(mailto:)?[\w.+-]+@[a-z0-9-]+(\.[a-z0-9-]+)*\.[a-z]{2,24}$)",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression full(R"(^https?://[^\s/]+\.?[^\s]*$)",
                                         QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression www(R"(^www\.[a-z0-9-]+(\.[a-z0-9-]+)+(:\d+)?([/?#]\S*)?$)",
                                        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression bare(
        R"(^([a-z0-9][a-z0-9-]*\.)+(com|org|net|edu|gov|io|dev|app|ai|info|xyz|wiki|blog|shop|site|online|tech|cloud|page|tv|gg|vn|uk|de|fr|jp|kr|cn|tw|ru|nl|eu|ca|au|es|pl|cz|se|fi|dk|br|ch)(:\d+)?([/?#]\S*)?$)",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression path(R"(^([a-z0-9][a-z0-9-]*\.)+[a-z]{2,3}/\S*$)");
    if (mail.match(word).hasMatch())
        return QUrl(word.startsWith("mailto:", Qt::CaseInsensitive) ? word : "mailto:" + word);
    if (full.match(word).hasMatch())
        return Insight::web(word);
    if (www.match(word).hasMatch() || bare.match(word).hasMatch() || path.match(word).hasMatch())
        return Insight::web("https://" + word);
    return {};
}

void Page::lay(QList<Line> found) {
    auto previous = std::move(links);
    reset();
    for (auto& link : previous)
        if (link.code)
            links.append(std::move(link));
    all = std::move(found);
    arrange();
}

void Page::arrange() {
    const Order order(all);
    const auto& rows = order.rows;
    QList<Line> sorted;
    sorted.reserve(all.size());
    for (int r = 0; r < rows.size(); r++)
        for (int n : rows[r]) {
            sorted.append(all[n]);
            sorted.last().row = r;
            sorted.last().part = order.parts[r];
        }
    QHash<int, int> wide;
    for (const auto& cells : rows)
        if (cells.size() > 1)
            wide[order.parts[&cells - rows.data()]]++;
    for (Line& line : sorted)
        line.table = wide.value(line.part) > 2;
    all = std::move(sorted);
    connect();
}

void Page::connect() {
    places.clear();
    blocks.clear();
    QList<int> heads;
    for (int n = 0; n < all.size(); n++) {
        places.insert(all[n].found, n);
        if (n == 0 || all[n].row != all[n - 1].row)
            heads.append(n);
    }
    auto gap = [&](int i) {
        if (i < 1 || i >= heads.size())
            return End;
        const QRectF &a = all[heads[i - 1]].area, &b = all[heads[i]].area;
        const bool aligned = qAbs(a.left() - b.left()) <= 3 * b.height() ||
                             qAbs(a.center().x() - b.center().x()) <= 1.5 * b.height();
        if (!aligned || all[heads[i - 1]].part != all[heads[i]].part)
            return End;
        const qreal ratio = a.height() / qMax(1., b.height());
        if (ratio > 1.45 || ratio < .69 || b.top() < a.top() || !above(a, b))
            return End;
        return qMax(0., b.top() - a.bottom());
    };
    for (int n = 0, head = -1; n < all.size(); n++) {
        Line& line = all[n];
        const bool first = head + 1 < heads.size() && heads[head + 1] == n;
        if (first)
            head++;
        const qreal here = first ? gap(head) : End;
        const qreal near = qMin(gap(head - 1), gap(head + 1));
        const qreal h = line.area.height();
        const bool even = near < End && qAbs(here - near) <= .3 * h;
        if (first && here <= (even ? 1.6 : 1.) * h &&
            (even || near == End || here <= near * 1.5 + .35 * h)) {
            Line& before = all[heads[head - 1]];
            line.block = before.block;
            before.down = line.up = qMin(.5 * here, .3 * h);
        } else {
            line.block = blocks.size();
            blocks.append(QRectF());
            line.up = .14 * h;
        }
        line.down = .14 * h;
        blocks[line.block] |= line.area;
    }
    paint();
}

void Page::paint() {
    shade = {};
    shade.setFillRule(Qt::WindingFill);
    for (const Line& line : std::as_const(all)) {
        if (line.ready && line.words.isEmpty())
            continue;
        const qreal pad = .22 * line.area.height();
        shade.addPolygon(line.shape(line.area.left() - pad, line.area.right() + pad));
        shade.closeSubpath();
    }
    shade = shade.simplified();
}

void Page::settle() {
    for (Line& line : all)
        line.ready = true;
    paint();
}

void Page::addLinks(const Line& line) {
    for (const Word& word : line.words)
        if (const QUrl url = address(word.text); !url.isEmpty())
            links.append({url, word.text, line.shape(word.box.left(), word.box.right()), false});
}

void Page::fill(int found, QList<Word> words) {
    const int n = places.value(found, -1);
    if (n < 0)
        return;
    Line& line = all[n];
    words.removeIf([](const Word& word) { return word.box.isEmpty() || word.text.trimmed().isEmpty(); });
    line.words = std::move(words);
    line.ready = true;
    addLinks(line);
}

bool Page::load(const QJsonObject& document) {
    const auto pages = document["pages"].toArray();
    const auto rows = pages.isEmpty() ? QJsonArray{} : pages.first().toObject()["words"].toArray();
    QList<Line> found;
    int number = -1;
    for (const auto& value : rows) {
        const auto o = value.toObject();
        const QRectF box(o["x"].toDouble(), o["y"].toDouble(), o["width"].toDouble(),
                         o["height"].toDouble());
        const Word word{o["text"].toString().trimmed(), box};
        if (word.text.isEmpty() || box.isEmpty())
            continue;
        const int line = o["line"].toInt(-1);
        bool joins = !found.isEmpty();
        if (joins) {
            const QRectF& area = found.last().area;
            joins = box.left() >= area.right() - .5 * box.height() &&
                    box.left() - area.right() < 3 * box.height() &&
                    shared(box.top(), box.bottom(), area.top(), area.bottom()) >
                        .4 * qMin(box.height(), area.height()) &&
                    (line < 0 || line == number);
        }
        if (!joins) {
            Line next;
            next.found = found.size();
            next.ready = true;
            found.append(next);
        }
        number = line;
        found.last().words.append(word);
        found.last().area |= box;
    }
    lay(std::move(found));
    for (const Line& line : std::as_const(all))
        addLinks(line);
    return !all.isEmpty();
}

int Page::hit(QPointF at, qreal reach) const {
    for (int n = 0; n < all.size(); n++) {
        const Line& line = all[n];
        if (line.ready && line.words.isEmpty())
            continue;
        const QPointF flat(at.x(), at.y() - line.rise(at.x()));
        const QRectF area =
            line.area.adjusted(-reach, -qMax(reach, line.up), reach, qMax(reach, line.down));
        if (area.contains(flat))
            return n;
    }
    return -1;
}

const Link* Page::linkAt(QPointF at, qreal reach) const {
    const Link* nearest = nullptr;
    qreal best = reach * reach;
    for (const Link& link : links) {
        const auto& shape = link.shape;
        if (!shape.boundingRect().adjusted(-reach, -reach, reach, reach).contains(at))
            continue;
        if (shape.containsPoint(at, Qt::OddEvenFill))
            return &link;
        for (int i = 0; i < shape.size(); ++i) {
            const QPointF edge = shape[(i + 1) % shape.size()] - shape[i];
            const auto length2 = QPointF::dotProduct(edge, edge);
            if (length2 == 0)
                continue;
            const QPointF offset = at - shape[i];
            const qreal t = qBound(0., QPointF::dotProduct(offset, edge) / length2, 1.);
            const auto delta = offset - edge * t;
            const auto d2 = QPointF::dotProduct(delta, delta);
            if (d2 <= best) {
                best = d2;
                nearest = &link;
            }
        }
    }
    return nearest;
}

int Page::nearest(QPointF at) const {
    if (all.isEmpty())
        return -1;
    if (const int n = hit(at); n >= 0)
        return n;
    int block = 0;
    for (int b = 1; b < blocks.size(); b++)
        if (distance(blocks[b], at) < distance(blocks[block], at))
            block = b;
    int best = -1;
    qreal least = End;
    for (int n = 0; n < all.size(); n++) {
        if (all[n].block != block || (all[n].ready && all[n].words.isEmpty()))
            continue;
        const QRectF& r = all[n].area;
        const qreal y = at.y() - all[n].rise(at.x());
        const qreal far = std::max({r.top() - y, y - r.bottom(), 0.});
        if (far < least) {
            least = far;
            best = n;
        }
    }
    if (best < 0) {
        for (int n = 0; n < all.size(); ++n) {
            if (all[n].ready && all[n].words.isEmpty())
                continue;
            if (const auto d = distance(all[n].area, at); d < least) {
                best = n;
                least = d;
            }
        }
    }
    return best;
}

void Page::press(QPointF at, int clicks, bool extend, qreal reach) {
    if (extend && from.line >= 0) {
        drag(at);
        return;
    }
    const Caret caret{nearest(at), at.x()};
    from = until = tip = caret;
    unit = clicks > 2 ? Unit::Line : clicks == 2 ? Unit::Word : Unit::Character;
    ranged = clicks > 1 && caret.line >= 0 && hit(at, reach) >= 0;
    if (ranged) {
        std::tie(from, until) = grown(caret);
        tip = until;
    }
}

void Page::drag(QPointF at) {
    if (from.line < 0)
        return;
    const int line = nearest(at);
    if (line >= 0) {
        ranged = true;
        tip = {line, at.x()};
    }
}

std::pair<Page::Caret, Page::Caret> Page::grown(const Caret& at) const {
    const Line& line = all[at.line];
    if (unit == Unit::Line)
        return {{at.line, -End}, {at.line, End}};
    for (const Word& word : line.words)
        if (at.x >= word.box.left() && at.x <= word.box.right())
            return {{at.line, word.box.left() + .1}, {at.line, word.box.right() - .1}};
    const Word* best = nullptr;
    for (const Word& word : line.words)
        if (!best || distance(word.box, {at.x, word.box.center().y()}) <
                         distance(best->box, {at.x, best->box.center().y()}))
            best = &word;
    return best ? std::pair<Caret, Caret>{{at.line, best->box.left() + .1},
                                          {at.line, best->box.right() - .1}}
                : std::pair{at, at};
}

std::pair<Page::Caret, Page::Caret> Page::range() const {
    Caret low = tip, high = tip;
    if (unit == Unit::Line && tip.line >= 0) {
        low.x = -End;
        high.x = End;
    }
    return {std::min(from, low), std::max(until, high)};
}

void Page::step(int words, int lines) {
    struct Place {
        int line;
        QRectF box;
    };
    QList<Place> spots;
    for (int n = 0; n < all.size(); n++)
        for (const Word& word : std::as_const(all[n].words))
            spots.append({n, word.box});
    if (spots.isEmpty())
        return;
    if (tip.line < 0) {
        const auto& [line, box] = spots.first();
        from = {line, box.left() + .1};
        until = tip = {line, box.right() - .1};
        ranged = true;
        unit = Unit::Word;
        return;
    }
    ranged = true;
    unit = Unit::Word;
    const bool back = tip < from;
    int now = back ? spots.size() - 1 : 0;
    for (int i = 0; i < spots.size(); i++) {
        const auto& [line, box] = spots[i];
        if (back && Caret{line, box.right()} >= tip) {
            now = i;
            break;
        }
        if (!back && Caret{line, box.left()} <= tip)
            now = i;
    }
    int to = qBound(0, now + words, int(spots.size()) - 1);
    if (lines) {
        const int row = all[spots[now].line].row;
        const qreal x = spots[now].box.center().x();
        int target = row;
        for (int i = now; i >= 0 && i < spots.size() && target == row; i += lines > 0 ? 1 : -1)
            target = all[spots[i].line].row;
        to = lines > 0 ? spots.size() - 1 : 0;
        qreal least = End;
        for (int i = 0; i < spots.size(); i++)
            if (all[spots[i].line].row == target && target != row)
                if (const qreal far = qAbs(spots[i].box.center().x() - x); far < least) {
                    least = far;
                    to = i;
                }
    }
    tip = {spots[to].line, spots[to].box.center().x()};
}

void Page::selectAll() {
    if (all.isEmpty())
        return;
    ranged = true;
    unit = Unit::Word;
    from = until = {0, -End};
    tip = {int(all.size()) - 1, End};
}

QList<Page::Run> Page::runs() const {
    QList<Run> result;
    if (!ranged || from.line < 0)
        return result;
    const auto [low, high] = range();
    for (int n = low.line; n <= high.line && n < all.size(); n++) {
        const auto& words = all[n].words;
        Run run{n, -1, -1, 0, 0, 0, 0};
        for (int w = 0; w < words.size(); w++) {
            const Word& word = words[w];
            const auto& box = word.box;
            if ((n == low.line && box.right() < low.x) || (n == high.line && box.left() > high.x) ||
                box.isEmpty())
                continue;
            qreal left = box.left(), right = box.right();
            int begin = 0, end = int(word.text.size());
            if (unit == Unit::Character &&
                ((n == low.line && low.x > left) || (n == high.line && high.x < right))) {
                // OCR provides word boxes only. Snap to the nearest whole grapheme inside each box.
                QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, word.text);
                QList<int> stops{0};
                while (finder.toNextBoundary() >= 0)
                    stops.append(int(finder.position()));
                const int count = int(stops.size()) - 1;
                if (!count)
                    continue;
                const auto caret = [&](qreal x) {
                    return qRound(qBound(0., (x - box.left()) / box.width(), 1.) * count);
                };
                const int l = n == low.line ? caret(low.x) : 0;
                const int r = n == high.line ? caret(high.x) : count;
                if (r <= l)
                    continue;
                left += box.width() * l / count;
                right = box.left() + box.width() * r / count;
                const bool rtl = word.text.isRightToLeft();
                begin = stops[rtl ? count - r : l];
                end = stops[rtl ? count - l : r];
            }
            if (run.first < 0) {
                run.first = w;
                run.begin = begin;
                run.left = left;
            }
            run.last = w;
            run.end = end;
            run.right = right;
        }
        if (run.first >= 0)
            result.append(run);
    }
    return result;
}

bool Page::waiting() const {
    if (!ranged || from.line < 0)
        return false;
    const auto [low, high] = range();
    for (int n = low.line; n <= high.line && n < all.size(); n++)
        if (!all[n].ready)
            return true;
    return false;
}

bool Page::selected() const {
    return !runs().isEmpty() || waiting();
}

QList<QPolygonF> Page::marks() const {
    QList<QPolygonF> shapes;
    for (const Run& run : runs()) {
        const Line& line = all[run.line];
        shapes.append(line.shape(run.left - 1, run.right + 1));
    }
    if (!ranged || from.line < 0)
        return shapes;
    const auto [low, high] = range();
    for (int n = low.line; n <= high.line && n < all.size(); n++)
        if (const Line& line = all[n]; !line.ready) {
            const qreal left = n == low.line ? qMax(low.x, line.area.left()) : line.area.left();
            const qreal right = n == high.line ? qMin(high.x, line.area.right()) : line.area.right();
            if (right > left)
                shapes.append(line.shape(left, right));
        }
    return shapes;
}

QPainterPath Page::highlight() const {
    QPainterPath path;
    path.setFillRule(Qt::WindingFill);
    for (const QPolygonF& shape : marks())
        path.addPolygon(shape);
    return path.simplified();
}

QRectF Page::bounds() const {
    QRectF area;
    for (const QPolygonF& shape : marks())
        area |= shape.boundingRect();
    return area;
}

QRectF Page::wish() const {
    if (from.line < 0)
        return {};
    const auto [low, high] = range();
    return all[low.line].area | all[high.line].area;
}

qreal Page::advance(const Line& line) const {
    QList<qreal> steps;
    for (const Line& other : all) {
        const qreal ratio = other.area.height() / qMax(1., line.area.height());
        if (qAbs(other.row - line.row) > 40 || other.part != line.part || ratio > 1.45 || ratio < .6)
            continue;
        for (int w = 1; w < other.words.size(); w++)
            if (const int size = other.words[w - 1].text.size(); size > 1)
                steps.append((other.words[w].box.left() - other.words[w - 1].box.left()) / (size + 1));
    }
    if (steps.size() < 10)
        return 0;
    const qreal step = middle(steps);
    const auto near = std::count_if(steps.begin(), steps.end(),
                                    [&](qreal s) { return qAbs(s - step) <= .03 * step; });
    return near >= .5 * steps.size() ? step : 0;
}

QString Page::between(const Run& before, const Run& after) const {
    const Line &a = all[before.line], &b = all[after.line];
    const qreal cell = advance(b);
    if (a.row == b.row) {
        if (cell > 0)
            return QString(qMax(1, qRound((b.area.left() - a.area.right()) / cell)), ' ');
        return b.table && !(a.words.size() == 1 && bullet(a.words.first().text)) ? "\t" : " ";
    }
    int head = before.line, foot = after.line;
    while (head > 0 && all[head - 1].row == a.row)
        head--;
    while (foot > 0 && all[foot - 1].row == b.row)
        foot--;
    const QRectF &p = all[head].area, &q = all[foot].area;
    if (cell > 0) {
        QList<qreal> steps;
        qreal left = End;
        for (int n = 0; n < all.size(); n++) {
            const Line& line = all[n];
            if (qAbs(line.row - b.row) > 40 || line.part != b.part)
                continue;
            if (n == 0 || all[n - 1].row != line.row)
                left = qMin(left, line.area.left());
            if (n > 0 && all[n - 1].row == line.row - 1 && line.area.top() > all[n - 1].area.top())
                steps.append(line.area.center().y() - all[n - 1].area.center().y());
        }
        const qreal pitch = middle(steps, 1.6 * q.height());
        const int breaks = qBound(1, qRound((q.center().y() - p.center().y()) / qMax(1., pitch)), 3);
        const int indent =
            after.first == 0 && after.line == foot ? qRound((b.area.left() - left) / cell) : 0;
        return QString(breaks, '\n') + QString(qBound(0, indent, 120), ' ');
    }
    const bool whole =
        before.last == a.words.size() - 1 && after.first == 0 && after.line == before.line + 1;
    if (a.block != b.block || !whole) {
        const bool apart = a.block != b.block && !a.table && !b.table &&
                           (q.top() - p.bottom() > p.height() || q.bottom() < p.top());
        const auto lines = std::count_if(all.begin(), all.end(), [&](const Line& line) {
            return line.block == a.block || line.block == b.block;
        });
        return apart && lines > 2 ? "\n\n" : "\n";
    }
    qreal own = 0, near = 0;
    int count = 0;
    for (const Line& line : all) {
        const qreal ratio = line.area.height() / qMax(1., a.area.height());
        if (line.block == a.block) {
            own = qMax(own, line.area.right());
            count++;
        } else if (line.part == a.part && ratio < 1.3 && ratio > .75 &&
                   qAbs(blocks[line.block].left() - blocks[a.block].left()) < 1.5 * a.area.height())
            near = qMax(near, line.area.right());
    }
    const qreal edge = count > 2 ? own : qMax(own, near);
    const Word& last = a.words.last();
    const Word& first = b.words.first();
    const qreal h = a.area.height();
    const bool lower = first.text.front().isLower();
    const bool stops = QStringLiteral(".!?:").contains(last.text.back());
    const bool full = edge - a.area.right() < first.box.width() + .35 * h;
    const bool wide = edge - blocks[a.block].left() > 12 * h && (count > 2 || !stops);
    const qreal left = blocks[a.block].left();
    const bool indented =
        b.area.left() - left > .8 * h && a.area.left() - left < .4 * h && !bullet(a.words.first().text);
    // The reader often leaves out the dot of a list, but its place in the line stays.
    const bool item = bullet(first.text) || first.box.left() - b.area.left() > .7 * h;
    if (!full || item || indented || !(wide || lower))
        return "\n";
    return last.text.endsWith('-') && last.text.size() > 1 && lower ? "" : " ";
}

QString Page::text() const {
    const auto parts = runs();
    QString out;
    for (int i = 0; i < parts.size(); i++) {
        const Run& run = parts[i];
        const Line& line = all[run.line];
        const qreal cell = advance(line);
        if (i)
            out += between(parts[i - 1], run);
        for (int w = run.first; w <= run.last; w++) {
            const Word& word = line.words[w];
            if (w > run.first) {
                int spaces = 1;
                if (cell > 0) {
                    const Word& before = line.words[w - 1];
                    const qreal step = (word.box.left() - before.box.left()) / cell;
                    spaces = qBound(1, qRound(step - before.text.size()), 60);
                }
                out += QString(spaces, ' ');
            }
            const int begin = w == run.first ? run.begin : 0;
            const int end = w == run.last ? run.end : int(word.text.size());
            out += QStringView(word.text).sliced(begin, end - begin);
        }
    }
    return out;
}

Picker::Picker(QString program, QObject* parent) : QObject(parent), program(std::move(program)) {}
Picker::~Picker() {
    halt();
}

void Picker::halt() {
    ++turn;
    if (job) {
        job->disconnect(this);
        job->kill();
        job->waitForFinished(200);
        delete job;
    }
    file.reset();
    partial.clear();
    plain.clear();
    wished.clear();
    fallback.clear();
    busy = broken = settled = false;
    pixels = {};
    glyphs.clear();
}

void Picker::forget() {
    if (source.isEmpty())
        return;
    halt();
    source.clear();
    sheet.reset();
    emit laid();
    emit pageChanged();
    emit selectionChanged();
}

void Picker::read(const QString& key, std::function<QImage()> picture) {
    if (key == source && (busy || (settled && !broken)))
        return;
    forget();
    source = key;
    busy = true;
    emit pageChanged();
    file = std::make_shared<QTemporaryFile>(QDir::tempPath() + "/lunar-text-XXXXXX.png");
    if (!file->open()) {
        finish(false);
        return;
    }
    auto* saved = new QFutureWatcher<QImage>(this);
    connect(saved, &QFutureWatcherBase::finished, this, [this, saved, id = turn] {
        saved->deleteLater();
        if (id != turn)
            return;
        const QImage image = saved->result();
        if (image.isNull()) {
            finish(false);
            return;
        }
        pixels = image;
        emit laid();
        launch();
        auto* scanned = new QFutureWatcher<QList<Insight::Code>>(this);
        connect(scanned, &QFutureWatcherBase::finished, this, [this, scanned, id] {
            scanned->deleteLater();
            if (id != turn)
                return;
            for (const auto& code : scanned->result())
                sheet.addCode({Insight::web(code.text), code.text, code.shape, true});
            emit pageChanged();
        });
        scanned->setFuture(QtConcurrent::run(Insight::codes, image));
    });
    saved->setFuture(QtConcurrent::run([picture = std::move(picture), out = file]() -> QImage {
        const QImage image = picture();
        // Level 1 compression writes a screenshot in a fraction of the reading time.
        return !image.isNull() && image.save(out.get(), "PNG", 80) && out->flush() ? image : QImage();
    }));
}

void Picker::launch(bool live) {
    job = new QProcess(this);
    job->setStandardErrorFile(QProcess::nullDevice());
    connect(job, &QProcess::readyReadStandardOutput, this, &Picker::receive);
    connect(job, &QProcess::finished, this, [this, live](int code, QProcess::ExitStatus status) {
        receive();
        const bool good = status == QProcess::NormalExit && code == 0;
        if (live && !good && sheet.lines().isEmpty() && partial.isEmpty() && plain.isEmpty()) {
            job->deleteLater();
            launch(false);
            return;
        }
        finish(good);
    });
    connect(job, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finish(false);
    });
    job->start(program, {"ocr", live ? "--live" : "--json", file->fileName()});
    if (const QRectF area = sheet.wish(); !area.isEmpty())
        ask(area);
}

void Picker::receive() {
    partial += job->readAllStandardOutput();
    bool any = false, placed = false;
    for (int end; (end = partial.indexOf('\n')) >= 0;) {
        const QByteArray row = partial.first(end);
        partial.remove(0, end + 1);
        const auto data = QJsonDocument::fromJson(row).object();
        if (data.contains("words") && data.contains("line")) {
            QList<Word> words;
            for (const auto& value : data["words"].toArray()) {
                const auto o = value.toObject();
                words.append({o["text"].toString(),
                              {o["x"].toDouble(), o["y"].toDouble(), o["width"].toDouble(),
                               o["height"].toDouble()}});
            }
            sheet.fill(data["line"].toInt(), std::move(words));
            any = true;
        } else if (data.contains("lines")) {
            QList<Line> found;
            for (const auto& value : data["lines"].toArray()) {
                const auto a = value.toArray();
                Line line;
                line.area = {a[0].toDouble(), a[1].toDouble(), a[2].toDouble(), a[3].toDouble()};
                line.slope = a[4].toDouble();
                line.found = found.size();
                found.append(line);
            }
            sheet.lay(std::move(found));
            placed = true;
        } else if (!data.contains("done"))
            plain += row + '\n';
    }
    if (placed)
        emit laid();
    if (placed || any)
        emit pageChanged();
    if (any)
        emit selectionChanged();
}

void Picker::finish(bool good) {
    if (!busy)
        return;
    plain += partial;
    if (job)
        job->deleteLater();
    job = nullptr;
    file.reset();
    busy = false;
    settled = true;
    broken = !good;
    if (!good)
        sheet.lay({});
    else if (!plain.isEmpty()) {
        const auto document = QJsonDocument::fromJson(plain);
        if (!sheet.load(document.object())) {
            fallback = (document.isNull() ? QString::fromUtf8(plain)
                                          : document.object()["text"].toString()).trimmed();
            if (!fallback.isEmpty())
                emit unplaced(fallback);
        }
    } else
        sheet.settle();
    plain.clear();
    partial.clear();
    extractInk();
    emit laid();
    emit pageChanged();
    emit selectionChanged();
}

void Picker::ask(const QRectF& area) {
    if (!job || area.isNull())
        return;
    const QRect r = area.toAlignedRect();
    const QByteArray row =
        QByteArray::number(qMax(0, r.x())) + ',' + QByteArray::number(qMax(0, r.y())) + ',' +
        QByteArray::number(qMax(1, r.width())) + ',' + QByteArray::number(qMax(1, r.height())) + '\n';
    if (row != wished) {
        wished = row;
        job->write(row);
    }
}

QVariantList Picker::links() const {
    QVariantList list;
    for (const auto& link : sheet.targets())
        list << QVariantMap{{"box", link.shape.boundingRect()},
                            {"label", link.label},
                            {"url", link.url.toDisplayString()}};
    return list;
}

void Picker::extractInk() {
    glyphs.clear();
    if (broken || pixels.isNull())
        return;
    for (const auto& line : sheet.lines()) {
        for (const auto& word : line.words) {
            const QRect area = word.box.toAlignedRect().adjusted(-1, -1, 1, 1) & pixels.rect();
            if (area.isEmpty())
                continue;
            QList<qreal> edge;
            for (int x = area.left(); x <= area.right(); ++x) {
                edge.append(qGray(pixels.pixel(x, area.top())));
                edge.append(qGray(pixels.pixel(x, area.bottom())));
            }
            for (int y = area.top(); y <= area.bottom(); ++y) {
                edge.append(qGray(pixels.pixel(area.left(), y)));
                edge.append(qGray(pixels.pixel(area.right(), y)));
            }
            const int bg = qRound(middle(edge));
            if (std::count_if(edge.cbegin(), edge.cend(), [=](int v) { return qAbs(v - bg) > 24; }) >
                edge.size() / 3)
                continue;
            auto ink = pixels.copy(area).convertToFormat(QImage::Format_ARGB32);
            int light = bg, dark = bg;
            for (int y = 0; y < ink.height(); ++y) {
                auto* row = reinterpret_cast<const QRgb*>(ink.constScanLine(y));
                for (int x = 0; x < ink.width(); ++x) {
                    light = qMax(light, qGray(row[x]));
                    dark = qMin(dark, qGray(row[x]));
                }
            }
            const int contrast = light - bg > bg - dark ? light - bg : dark - bg;
            if (qAbs(contrast) < 21)
                continue;
            for (int y = 0; y < ink.height(); ++y) {
                auto* row = reinterpret_cast<QRgb*>(ink.scanLine(y));
                for (int x = 0; x < ink.width(); ++x) {
                    const auto color = row[x];
                    const int alpha = qBound(0, (qGray(color) - bg) * qAlpha(color) / contrast, 255);
                    row[x] = qRgba(qRed(color), qGreen(color), qBlue(color), alpha);
                }
            }
            glyphs.append({area.topLeft(), std::move(ink)});
        }
    }
}

void Picker::paint(QPainter& p, QPointF hover, qreal reach) const {
    if (pixels.isNull())
        return;
    p.save();
    p.setClipRect(pixels.rect(), Qt::IntersectClip);
    p.fillRect(pixels.rect(), QColor(6, 11, 18, 56));
    QPainterPath light, dark;
    for (const auto& shape : sheet.marks()) {
        const auto box = shape.boundingRect().toAlignedRect() & pixels.rect();
        if (box.isEmpty())
            continue;
        QList<qreal> luminance;
        for (int x = box.left(); x <= box.right(); x += qMax(1, box.width() / 16))
            luminance.append(qGray(pixels.pixel(x, box.top())));
        (middle(luminance) > 127 ? light : dark).addPolygon(shape);
    }
    light.setFillRule(Qt::WindingFill);
    dark.setFillRule(Qt::WindingFill);
    p.fillPath(dark, QColor(40, 157, 223, 125));
    p.fillPath(light, QColor(123, 210, 255, 133));
    p.setRenderHint(QPainter::SmoothPixmapTransform, p.combinedTransform().m11() < 3);
    const auto clip = p.clipBoundingRect();
    for (const auto& run : glyphs) {
        if (clip.intersects(QRect(run.position, run.ink.size())))
            p.drawImage(run.position, run.ink);
    }
    if (const auto* link = sheet.linkAt(hover, reach)) {
        if (link->code) {
            QPainterPath code;
            code.addPolygon(link->shape);
            p.setClipPath(code, Qt::IntersectClip);
            const auto area = link->shape.boundingRect();
            p.drawImage(area, pixels, area);
        } else if (link->shape.size() >= 4) {
            const qreal width = 1 / qMax(.01, p.combinedTransform().m11());
            p.setPen(QPen(QColor("#7bd2ff"), width));
            p.drawLine(link->shape[3] + QPointF(0, width), link->shape[2] + QPointF(0, width));
        }
    }
    p.restore();
}

void Picker::press(QPointF at, int clicks, bool extend, qreal reach) {
    sheet.press(at, clicks, extend, reach);
    ask(QRectF(at, QSizeF(1, 1)));
    emit selectionChanged();
}
void Picker::drag(QPointF at) {
    sheet.drag(at);
    ask(sheet.wish());
    emit selectionChanged();
}
void Picker::release() {
    if (!sheet.selected())
        clear();
}
void Picker::step(int words, int lines) {
    sheet.step(words, lines);
    emit selectionChanged();
}
void Picker::selectAll() {
    sheet.selectAll();
    emit selectionChanged();
}
void Picker::clear() {
    sheet.clear();
    emit selectionChanged();
}

int Picker::targetAt(QPointF at, qreal reach) const {
    const auto* link = sheet.linkAt(at, reach);
    return link ? int(link - sheet.targets().constData()) : -1;
}
bool Picker::follow(QPointF at, qreal reach) {
    return activate(targetAt(at, reach));
}
bool Picker::activate(int index) {
    if (index < 0 || index >= sheet.targets().size())
        return false;
    const auto& link = sheet.targets().at(index);
    if (link.url.isEmpty())
        emit copied(link.label);
    else
        emit opened(link.url);
    return true;
}

QString Picker::payload() const {
    if (!ready())
        return {};
    if (!fallback.isEmpty())
        return fallback;
    if (sheet.selected())
        return sheet.text();
    auto page = sheet;
    page.selectAll();
    return page.text();
}

void Picker::copy() {
    if (const auto data = payload(); !data.isEmpty())
        emit copied(data);
}

void Picker::translate() {
    if (const auto data = payload(); !data.isEmpty())
        emit translated(data);
}

void Picker::search() {
    if (const auto data = payload(); !data.isEmpty())
        emit opened(Insight::lookup(data));
}
} // namespace Words
