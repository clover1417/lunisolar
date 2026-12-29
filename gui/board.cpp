#include "board.h"
#include "stroke.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <cmath>

namespace {
constexpr qreal touch = 7, gripReach = 10, gripRadius = 4.5, turnGap = 20, slack = 4, least = 3,
                roomy = 48; // Below this a side has no room for a handle in its middle.

const QStringList shapes{"line", "arrow", "rect", "ellipse", "triangle", "diamond"};

const QStringList brushed{"pen", "highlight", "blur", "pixelate", "redact"};

bool inked(const QString& tool) {
    return tool != "eraser" && !Implements::covers(tool);
}
bool fillable(const QString& tool) {
    return tool == "rect" || tool == "ellipse" || tool == "triangle" || tool == "diamond";
}

qreal length(QPointF a, QPointF b = {}) {
    return QLineF(a, b).length();
}
qreal heading(QPointF from, QPointF to) {
    return qRadiansToDegrees(std::atan2(to.y() - from.y(), to.x() - from.x()));
}
QTransform turned(QPointF centre, qreal angle) {
    return QTransform::fromTranslate(-centre.x(), -centre.y()) * QTransform().rotate(angle) *
           QTransform::fromTranslate(centre.x(), centre.y());
}
QPointF stepped(QPointF from, QPointF to) {
    const qreal angle = qDegreesToRadians(std::round(heading(from, to) / 15) * 15);
    return from + length(from, to) * QPointF(std::cos(angle), std::sin(angle));
}
const Edit* among(const QList<Edit>& marks, int id) {
    const auto found =
        std::find_if(marks.begin(), marks.end(), [id](const Edit& mark) { return mark.id == id; });
    return found == marks.end() ? nullptr : &*found;
}
} // namespace

QTransform Board::Frame::turn() const {
    return qFuzzyIsNull(angle) ? QTransform() : turned(box.center(), angle);
}

void Board::look(qreal scale, const QRectF& visible) {
    view = visible;
    if (scale <= 0 || scale == zoom)
        return;
    zoom = scale;
    if (chosen && (count() || writing))
        chosen();
}

const Edit* Board::find(int id) const {
    return among(marks(), id);
}
const Edit* Board::only() const {
    return count() == 1 ? find(picks.first()) : nullptr;
}

int Board::hit(QPointF at) const {
    qreal nearest = touch / zoom;
    int found = 0;
    const auto& list = marks();
    for (auto mark = list.crbegin(); mark != list.crend() && (!found || nearest > 0); ++mark) {
        if (!mark->bounds().adjusted(-nearest, -nearest, nearest, nearest).contains(at))
            continue;
        const qreal distance = mark->distance(at);
        if (found ? distance < nearest : distance <= nearest) {
            nearest = distance;
            found = mark->id;
        }
    }
    return found;
}

std::optional<Board::Frame> Board::frame() const {
    if (act == Act::Rotate && count() > 1)
        return held;
    if (const auto* mark = only()) {
        if (mark->linear())
            return {};
        const bool stroked = mark->freehand() || mark->shape();
        return Frame{mark->box(), mark->angle, (stroked ? mark->width / 2 : 0) + slack / zoom};
    }
    QRectF all;
    for (int id : picks)
        if (const auto* mark = find(id))
            all |= mark->bounds();
    if (all.isEmpty())
        return {};
    return Frame{all, 0, slack / zoom};
}

QList<Board::Point> Board::grips() const {
    const auto* mark = only();
    if (mark && mark->linear()) {
        const auto a = mark->points.front(), b = mark->points.back();
        QList<Point> ends{{First, a}, {Last, b}};
        if (length(a, b) * zoom > 44 || mark->points.size() == 3)
            ends.append({Middle, mark->middle()});
        return ends;
    }
    const auto around = frame();
    if (!around)
        return {};
    const auto turn = around->turn();
    const auto box = around->box.adjusted(-around->pad, -around->pad, around->pad, around->pad);
    const auto centre = box.center();
    QList<Point> points{{NorthWest, box.topLeft()},
                        {NorthEast, box.topRight()},
                        {SouthEast, box.bottomRight()},
                        {SouthWest, box.bottomLeft()}};
    const bool text = mark && mark->tool == "text";
    if (box.height() * zoom > roomy || text)
        points << Point{East, {box.right(), centre.y()}} << Point{West, {box.left(), centre.y()}};
    if (box.width() * zoom > roomy && !text)
        points << Point{North, {centre.x(), box.top()}} << Point{South, {centre.x(), box.bottom()}};
    for (auto& point : points)
        point.at = turn.map(point.at);
    auto top = turn.map(QPointF(centre.x(), box.top() - turnGap / zoom));
    if (!view.isEmpty() && !view.contains(top))
        top = turn.map(QPointF(centre.x(), box.bottom() + turnGap / zoom));
    return points << Point{Turn, top};
}

std::optional<Board::Point> Board::grab(QPointF at) const {
    if (picks.isEmpty())
        return {};
    const auto around = frame();
    const qreal small = around ? std::min(around->box.width(), around->box.height()) * zoom : 40;
    const qreal reach = std::clamp(small / 4, 5.5, gripReach) / zoom;
    std::optional<Point> nearest;
    const auto all = grips();
    for (const auto& point : all)
        if (length(at, point.at) <= (point.grip == Turn ? gripReach / zoom : reach) &&
            (!nearest || length(at, point.at) < length(at, nearest->at)))
            nearest = point;
    if (nearest || !around)
        return nearest;
    const auto local = around->turn().inverted().map(at);
    const qreal edge = 3 / zoom;
    const auto box = around->box.adjusted(-around->pad, -around->pad, around->pad, around->pad);
    if (!box.adjusted(-edge, -edge, edge, edge).contains(local))
        return {};
    const auto* mark = only();
    const bool text = mark && mark->tool == "text";
    for (const auto& [side, distance] : {std::pair{East, local.x() - box.right()},
                                         {West, local.x() - box.left()},
                                         {North, local.y() - box.top()},
                                         {South, local.y() - box.bottom()}})
        if (std::abs(distance) <= edge && !(text && (side == North || side == South)))
            return Point{side, at};
    return {};
}

bool Board::takes(QPointF at) const {
    if (grab(at) || hit(at))
        return true;
    const auto around = frame();
    return around && around->box.contains(around->turn().inverted().map(at));
}

void Board::pick(QList<int> ids, bool fresh) {
    const bool same = ids == picks && fresh == drawn;
    picks = std::move(ids);
    drawn = fresh;
    if (!same && chosen)
        chosen();
}

bool Board::commit(const QList<Edit>& marks, const QString& kind) {
    return submit ? submit(marks, kind) : doc.commit(marks, kind);
}

void Board::use(const QString& tool) {
    if (tool == current)
        return;
    cancel();
    finish(true);
    current = tool;
    hovered = 0;
    if (shapes.contains(tool) || brushed.contains(tool) || tool == "text" || tool == "eraser") {
        brushTool = tool;
        brushes.remember(tool);
    }
    if (tool != "select" && tool != "picker")
        picks.clear();
    drawn = false;
    if (chosen)
        chosen();
}

void Board::press(QPointF at, Qt::KeyboardModifiers keys, bool twice) {
    cancel();
    if (writing) {
        finish(true);
        return;
    }
    start = last = at;
    moved = toggled = false;
    hovered = 0;
    clones.clear();
    before = live = doc.marks();
    const auto style = brushes.get(current);
    const qreal width = style.size / zoom;
    if (current == "eraser") {
        act = Act::Erase;
        draft.width = width;
        sweep(at, style.whole != bool(keys & Qt::ShiftModifier));
        return;
    }
    if (current == "text") {
        const auto* mark = among(before, hit(at));
        if (mark && mark->tool == "text") {
            write(*mark);
            return;
        }
        Edit text{"text", {at}, style.ink, width, {}};
        text.fit();
        text.points.translate(0, -text.box().height() / 2);
        write(text);
        return;
    }
    if (brushed.contains(current) || shapes.contains(current)) {
        pick({});
        act = Act::Draw;
        samples = {at};
        draft = {current, {at}, style.ink, width, {}};
        draft.filled = style.filled;
        draft.sharp = style.sharp;
        draft.strength = style.strength;
        draft.unit = 1 / zoom;
        draft.dash = style.dash;
        draft.heads = style.heads;
        draft.fill = style.fill;
        draft.rounding = style.rounding;
        draft.id = doc.mint();
        draw(at, keys);
        return;
    }
    if (current != "select")
        return;
    if (const auto handle = grab(at)) {
        grip = handle->grip;
        if (grip >= First) {
            act = Act::Bend;
            offset = at - handle->at;
            return;
        }
        held = *frame();
        act = grip == Turn ? Act::Rotate : Act::Resize;
        const auto box = held.box;
        const auto local = held.turn().inverted().map(at);
        const bool west = grip == NorthWest || grip == West || grip == SouthWest;
        const bool north = grip == NorthWest || grip == North || grip == NorthEast;
        offset = local - QPointF(west ? box.left() : box.right(), north ? box.top() : box.bottom());
        return;
    }
    const int id = hit(at);
    const auto* mark = among(before, id);
    if (twice && mark && mark->tool == "text") {
        write(*mark);
        return;
    }
    const bool more = keys & Qt::ShiftModifier;
    const auto around = frame();
    const bool inside = around && around->box.contains(around->turn().inverted().map(at));
    if (id && !picks.contains(id))
        pick(more ? picks + QList{id} : QList{id});
    else if (id)
        toggled = more;
    else if (more || !inside) {
        if (!more)
            pick({});
        kept = picks;
        act = Act::Area;
        return;
    }
    act = Act::Move;
}

void Board::drag(QPointF at, Qt::KeyboardModifiers keys) {
    switch (act) {
    case Act::None:
        return;
    case Act::Draw:
        draw(at, keys);
        break;
    case Act::Erase:
        sweep(at, brushes.get(current).whole != bool(keys & Qt::ShiftModifier));
        break;
    case Act::Area: {
        const auto area = QRectF(start, at).normalized();
        auto ids = kept;
        for (const auto& mark : std::as_const(before))
            if (area.contains(mark.bounds()) && !ids.contains(mark.id))
                ids << mark.id;
        last = at;
        pick(ids);
        break;
    }
    default:
        if (!moved && length(start, at) * zoom < (act == Act::Move ? least : .5))
            return;
        if (!moved)
            kept = picks;
        moved = true;
        if (act == Act::Move)
            shift(at, keys);
        else if (act == Act::Resize)
            resize(at, keys);
        else if (act == Act::Rotate)
            rotate(at, keys);
        else
            bend(at, keys);
    }
    last = at;
}

void Board::release(QPointF at, Qt::KeyboardModifiers keys) {
    if (act == Act::None)
        return;
    drag(at, keys);
    const auto done = std::exchange(act, Act::None);
    const auto result = std::exchange(live, {});
    if (done == Act::Draw) {
        const auto size = draft.box().size() * zoom;
        const bool seen = draft.freehand() || (draft.linear() ? length({size.width(), size.height()}) >= least
                                                              : std::min(size.width(), size.height()) >= least);
        if (!seen || !draft.bounds().intersects(doc.area())) {
            if (chosen)
                chosen();
            return;
        }
        if (!draft.freehand()) {
            if (!locked)
                current = "select";
            picks = {draft.id};
            drawn = true;
        }
        commit(result);
        if (chosen)
            chosen();
    } else if (done == Act::Erase) {
        QList<Edit> rest;
        for (const auto& mark : result)
            if (!doomed.contains(mark.id))
                rest << mark;
        doomed.clear();
        commit(rest);
    } else if (moved) {
        commit(result);
        if (chosen)
            chosen();
    } else if (done == Act::Move) {
        const int id = hit(at);
        if (toggled) {
            auto rest = picks;
            rest.removeOne(id);
            pick(rest);
        } else if (!(keys & Qt::ShiftModifier) && (!id || count() > 1))
            pick(id ? QList{id} : QList<int>{});
    }
}

void Board::cancel() {
    if (act == Act::None)
        return;
    if (moved)
        picks = kept;
    act = Act::None;
    live.clear();
    doomed.clear();
    if (chosen)
        chosen();
}

bool Board::hover(QPointF at) {
    if (act != Act::None || writing)
        return false;
    int id = 0;
    if ((current == "select" || current == "text") && !grab(at)) {
        id = hit(at);
        if (picks.contains(id))
            id = 0;
        if (const auto* mark = find(id); current == "text" && mark && mark->tool != "text")
            id = 0;
    }
    return std::exchange(hovered, id) != id;
}
void Board::leave() {
    hovered = 0;
}

void Board::draw(QPointF at, Qt::KeyboardModifiers keys) {
    const bool even = keys & Qt::ShiftModifier;
    if (draft.freehand()) {
        if (even)
            draft.points = {start, stepped(start, at)};
        else {
            if (length(samples.last(), at) * zoom >= .5)
                samples << at;
            draft.points = Stroke::settle(samples, 1 / zoom);
        }
    } else {
        auto to = at;
        if (even && draft.linear())
            to = stepped(start, at);
        else if (even) {
            const auto size = at - start;
            const qreal side = std::max(std::abs(size.x()), std::abs(size.y()));
            to = start + QPointF(std::copysign(side, size.x()), std::copysign(side, size.y()));
        }
        draft.points = {keys & Qt::AltModifier ? 2 * start - to : start, to};
    }
    live = before;
    live << draft;
}

void Board::sweep(QPointF at, bool whole) {
    if (at == last && start != at)
        return;
    QPainterPath pass;
    if (at == last)
        pass.addEllipse(at, draft.width / 2, draft.width / 2);
    else {
        QPainterPath segment(last);
        segment.lineTo(at);
        pass = QPainterPathStroker(QPen(Qt::black, draft.width, Qt::SolidLine, Qt::RoundCap))
                   .createStroke(segment);
    }
    for (auto& mark : live) {
        if (doomed.contains(mark.id) || !mark.bounds().intersects(pass.boundingRect()))
            continue;
        const auto ink = mark.painted();
        if (!ink.intersects(pass))
            continue;
        if (whole || ink.subtracted(pass).isEmpty()) {
            doomed.insert(mark.id);
            continue;
        }
        const auto frame = mark.localFrame();
        const auto cut = frame.map(mark.cuts).united(pass);
        mark.cuts = frame.inverted().map(cut);
    }
}

void Board::shift(QPointF at, Qt::KeyboardModifiers keys) {
    auto delta = at - start;
    if (keys & Qt::ShiftModifier) {
        if (std::abs(delta.x()) > std::abs(delta.y()))
            delta.setY(0);
        else
            delta.setX(0);
    }
    live = before;
    if (!(keys & Qt::AltModifier)) {
        picks = kept;
        for (auto& mark : live)
            if (picks.contains(mark.id))
                mark.points.translate(delta);
        return;
    }
    if (clones.isEmpty())
        for (qsizetype i = 0; i < kept.size(); ++i)
            clones << doc.mint();
    qsizetype next = 0;
    for (const auto& mark : std::as_const(before))
        if (kept.contains(mark.id) && next < clones.size()) {
            auto copy = mark;
            copy.id = clones[next++];
            copy.points.translate(delta);
            live << copy;
        }
    picks = clones;
}

void Board::resize(QPointF at, Qt::KeyboardModifiers keys) {
    const auto box = held.box;
    const auto turn = held.turn();
    const int across = grip == NorthWest || grip == West || grip == SouthWest ? -1
                       : grip == North || grip == South                       ? 0
                                                                              : 1;
    const int down = grip == NorthWest || grip == North || grip == NorthEast ? -1
                     : grip == East || grip == West                          ? 0
                                                                             : 1;
    const auto centre = box.center();
    const QPointF corner(centre.x() + across * box.width() / 2, centre.y() + down * box.height() / 2);
    const auto anchor = keys & Qt::AltModifier ? centre : 2 * centre - corner;
    const auto span = corner - anchor, now = turn.inverted().map(at) - offset - anchor;
    auto scale = [&](int direction, qreal from, qreal to) {
        return !direction || std::abs(from) * zoom < .5 ? 1. : to / from;
    };
    qreal sx = scale(across, span.x(), now.x()), sy = scale(down, span.y(), now.y());

    const auto* single = count() == 1 ? among(before, picks.first()) : nullptr;
    const bool text = single && single->tool == "text";
    bool even = keys & Qt::ShiftModifier;
    if (single)
        even = (even && !text) || (text && across && down);
    else
        for (const auto& mark : std::as_const(before))
            even |= picks.contains(mark.id) && (mark.tool == "text" || !qFuzzyIsNull(mark.angle));
    if (even) {
        if (across && down) {
            const qreal most = std::max(std::abs(sx), std::abs(sy));
            sx = std::copysign(most, sx);
            sy = std::copysign(most, sy);
        } else if (across)
            sy = std::abs(sx);
        else
            sx = std::abs(sy);
    }
    auto keep = [&](qreal factor, qreal size) {
        const qreal limit = size > 0 ? 1 / (zoom * size) : 0;
        return std::abs(factor) < limit ? std::copysign(limit, factor) : factor;
    };
    sx = keep(sx, box.width());
    sy = keep(sy, box.height());

    live = before;
    if (!single) {
        const auto map = QTransform::fromTranslate(-anchor.x(), -anchor.y()) *
                         QTransform::fromScale(sx, sy) *
                         QTransform::fromTranslate(anchor.x(), anchor.y());
        for (auto& mark : live)
            if (picks.contains(mark.id))
                mark.transform(map, false);
        return;
    }
    auto map = [&](QPointF point) {
        return anchor + QPointF((point.x() - anchor.x()) * sx, (point.y() - anchor.y()) * sy);
    };
    auto next = QRectF(map(box.topLeft()), map(box.bottomRight())).normalized();
    for (auto& mark : live) {
        if (mark.id != single->id)
            continue;
        if (text) {
            if (across && down)
                mark.width = std::max(mark.width * std::abs(sx), 4 / zoom);
            else {
                mark.wrapped = true;
                if (next.width() < mark.width) {
                    if (across < 0)
                        next.setLeft(next.right() - mark.width);
                    else
                        next.setWidth(mark.width);
                }
            }
            mark.points = {next.topLeft(), next.bottomRight()};
        } else
            for (auto& point : mark.points)
                point = map(point);
        mark.points.translate(turn.map(next.center()) - next.center());
        if (text)
            mark.fit();
    }
}

void Board::rotate(QPointF at, Qt::KeyboardModifiers keys) {
    const auto centre = held.box.center();
    const bool even = keys & Qt::ShiftModifier;
    auto tidy = [&](qreal angle) {
        return std::remainder(even ? std::round(angle / 15) * 15 : angle, 360.);
    };
    qreal delta = heading(centre, at) - heading(centre, start);
    live = before;
    if (count() == 1) {
        for (auto& mark : live)
            if (picks.contains(mark.id))
                mark.angle = tidy(mark.angle + delta);
        return;
    }
    delta = tidy(delta);
    held.angle = delta;
    const auto turn = turned(centre, delta);
    for (auto& mark : live) {
        if (!picks.contains(mark.id))
            continue;
        if (mark.linear())
            mark.points = turn.map(mark.points);
        else {
            const auto from = mark.box().center();
            mark.points.translate(turn.map(from) - from);
            mark.angle = std::remainder(mark.angle + delta, 360.);
        }
    }
}

void Board::bend(QPointF at, Qt::KeyboardModifiers keys) {
    live = before;
    for (auto& mark : live) {
        if (!picks.contains(mark.id))
            continue;
        auto to = at - offset;
        const auto a = mark.points.front(), b = mark.points.back();
        if (grip == Middle) {
            const auto line = b - a;
            const qreal size = length(line);
            const qreal off = size > 0 ? std::abs(line.x() * (to.y() - a.y()) - line.y() * (to.x() - a.x())) / size
                                       : length(a, to);
            mark.points = off * zoom < 5 ? QPolygonF{a, b} : QPolygonF{a, to, b};
            continue;
        }
        const auto fixed = grip == First ? b : a, from = grip == First ? a : b;
        if (keys & Qt::ShiftModifier)
            to = stepped(fixed, to);
        if (mark.points.size() == 3 && length(from, fixed) > 0) {
            const qreal ratio = length(to, fixed) / length(from, fixed);
            const auto carry = QTransform::fromTranslate(-fixed.x(), -fixed.y()) *
                               QTransform::fromScale(ratio, ratio) *
                               QTransform().rotate(heading(fixed, to) - heading(fixed, from)) *
                               QTransform::fromTranslate(fixed.x(), fixed.y());
            mark.points[1] = carry.map(mark.points[1]);
        }
        mark.points[grip == First ? 0 : mark.points.size() - 1] = to;
    }
}

Qt::CursorShape Board::cursor(QPointF at, bool pressed) const {
    auto along = [](Grip side, qreal angle) {
        static const QHash<int, int> base{{East, 0},  {SouthEast, 45}, {South, 90}, {SouthWest, 135},
                                          {West, 0},  {NorthWest, 45}, {North, 90}, {NorthEast, 135}};
        static constexpr Qt::CursorShape shapes[]{Qt::SizeHorCursor, Qt::SizeFDiagCursor,
                                                  Qt::SizeVerCursor, Qt::SizeBDiagCursor};
        const int turns = qRound((base.value(side) + angle) / 45) % 4;
        return shapes[(turns + 4) % 4];
    };
    switch (act) {
    case Act::Move:
        return Qt::SizeAllCursor;
    case Act::Resize:
        return along(grip, held.angle);
    case Act::Rotate:
        return Qt::ClosedHandCursor;
    case Act::Bend:
        return Qt::PointingHandCursor;
    default:
        break;
    }
    if (current == "eraser" || Implements::covers(current))
        return Qt::BlankCursor;
    if (current == "text")
        return Qt::IBeamCursor;
    if (brushed.contains(current) || shapes.contains(current))
        return Qt::CrossCursor;
    if (current != "select")
        return Qt::ArrowCursor;
    if (pressed)
        return Qt::ArrowCursor;
    if (const auto handle = grab(at)) {
        if (handle->grip == Turn)
            return Qt::OpenHandCursor;
        if (handle->grip >= First)
            return Qt::PointingHandCursor;
        return along(handle->grip, frame()->angle);
    }
    return takes(at) ? Qt::SizeAllCursor : Qt::ArrowCursor;
}

bool Board::key(int key, Qt::KeyboardModifiers keys) {
    if (busy() || writing)
        return false;
    const bool shift = keys & Qt::ShiftModifier;
    if (keys & (Qt::AltModifier | Qt::MetaModifier))
        return false;
    if (keys & Qt::ControlModifier) {
        if (key == Qt::Key_A && count() < doc.marks().size()) {
            selectAll();
            return true;
        }
        if (!count())
            return false;
        if (key == Qt::Key_D)
            duplicate();
        else if (key == Qt::Key_BracketRight || key == Qt::Key_BraceRight)
            raise(shift ? INT_MAX : 1);
        else if (key == Qt::Key_BracketLeft || key == Qt::Key_BraceLeft)
            raise(shift ? INT_MIN : -1);
        else
            return false;
        return true;
    }
    if (key == Qt::Key_Q && !shift) {
        locked = !locked;
        if (notice)
            notice(locked ? "Tools stay active after drawing" : "Tools return to Select after drawing");
        return true;
    }
    if (!count())
        return false;
    QPointF step;
    switch (key) {
    case Qt::Key_Delete:
    case Qt::Key_Backspace:
        remove();
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (const auto* mark = only(); mark && mark->tool == "text") {
            write(*mark);
            return true;
        }
        return false;
    case Qt::Key_Left:
        step = {-1, 0};
        break;
    case Qt::Key_Right:
        step = {1, 0};
        break;
    case Qt::Key_Up:
        step = {0, -1};
        break;
    case Qt::Key_Down:
        step = {0, 1};
        break;
    default:
        return false;
    }
    if (nudged.isValid() && nudged.elapsed() > 800)
        doc.seal();
    nudged.start();
    change("nudge", [&](Edit& mark) { mark.points.translate(step * (shift ? 10 : 1)); });
    return true;
}

Board::Look Board::style() const {
    Look look;
    look.count = count();
    const auto measure = [&](qreal width) {
        const auto brush = brushes.get(look.tool.isEmpty() ? "pen" : look.tool);
        if (!look.inked)
            look.ink = brush.ink;
        look.size = std::round(width * zoom);
        look.minimum = brush.minimum;
        look.maximum = std::max(brush.maximum, int(look.size));
    };
    if (writing) {
        look.tool = "text";
        look.ink = writing->color;
        look.inked = look.sized = true;
        measure(writing->width);
        return look;
    }
    if (picks.isEmpty()) {
        const auto brush = brushes.get(brushTool);
        look.tool = brushTool;
        look.ink = brush.ink;
        look.size = brush.size;
        look.minimum = brush.minimum;
        look.maximum = brush.maximum;
        look.filled = brush.filled;
        look.sharp = brush.sharp;
        look.strength = brush.strength;
        look.strong = brushTool == "blur" || brushTool == "pixelate";
        look.whole = brush.whole;
        look.dash = brush.dash;
        look.heads = brush.heads;
        look.rounding = brush.rounding;
        look.fill = brush.fill;
        look.inked = inked(brushTool);
        look.sized = true;
        look.fillable = fillable(brushTool);
        look.cornered = brushTool == "rect";
        return look;
    }
    bool first = true;
    qreal width = 0;
    for (int id : picks) {
        const auto* mark = find(id);
        if (!mark)
            continue;
        if (first) {
            look.strength = mark->strength;
            look.dash = mark->dash;
            look.heads = mark->heads;
            look.rounding = mark->rounding;
            look.fill = mark->fill.isValid() ? mark->fill : mark->color;
        }
        look.tool = first || look.tool == mark->tool ? mark->tool : QString();
        first = false;
        if (inked(mark->tool) && !std::exchange(look.inked, true))
            look.ink = mark->color;
        look.strong |= mark->filter();
        if (!std::exchange(look.sized, true))
            width = mark->width;
        if (fillable(mark->tool) && !std::exchange(look.fillable, true))
            look.filled = mark->filled;
        const bool corner = mark->tool == "rect" || (mark->linear() && mark->points.size() == 3);
        if (corner && !std::exchange(look.cornered, true))
            look.sharp = mark->sharp;
    }
    measure(width);
    return look;
}

void Board::change(const QString& kind, const std::function<void(Edit&)>& edit) {
    if (writing) {
        edit(*writing);
        if (written)
            written();
        return;
    }
    if (!busy() && !picks.isEmpty()) {
        auto list = doc.marks();
        for (auto& mark : list)
            if (picks.contains(mark.id))
                edit(mark);
        commit(list, kind);
    }
    if (chosen)
        chosen();
}
void Board::setInk(const QColor& ink) {
    if (!ink.isValid())
        return;
    const auto tool = style().tool;
    if (!tool.isEmpty() && inked(tool))
        brushes.set(tool, ink, brushes.get(tool).size);
    change("ink", [&](Edit& mark) {
        if (inked(mark.tool))
            mark.color = ink;
    });
}
void Board::setSize(int pixels) {
    const auto look = style();
    pixels = std::clamp(pixels, look.minimum, look.maximum);
    if (!look.tool.isEmpty())
        brushes.set(look.tool, brushes.get(look.tool).ink, pixels);
    change("width", [&](Edit& mark) {
        mark.width = pixels / zoom;
        if (mark.tool == "text")
            mark.fit();
    });
}
void Board::setFilled(bool filled) {
    const auto tool = style().tool;
    if (fillable(tool))
        brushes.setShape(tool, filled, brushes.get(tool).sharp);
    change({}, [&](Edit& mark) {
        if (fillable(mark.tool))
            mark.filled = filled;
    });
}
void Board::setSharp(bool sharp) {
    const auto tool = style().tool;
    if (tool == "rect")
        brushes.setShape(tool, brushes.get(tool).filled, sharp);
    change({}, [&](Edit& mark) {
        if (mark.tool == "rect" || mark.linear())
            mark.sharp = sharp;
    });
}
void Board::setVariant(const QString& tool) {
    const bool cover = Implements::covers(tool);
    if (!cover && !shapes.contains(tool))
        return;
    const auto sameFamily = [&](const QString& old) {
        return cover ? Implements::covers(old) : shapes.contains(old) && fillable(old) == fillable(tool);
    };
    if (!count() || !sameFamily(style().tool)) {
        if (!count() && current != tool && sameFamily(current))
            brushes.carryStyle(current, tool);
        use(tool);
        return;
    }
    brushTool = tool;
    brushes.remember(tool);
    change({}, [&](Edit& mark) {
        if (!sameFamily(mark.tool))
            return;
        mark.tool = tool;
        if (mark.linear())
            mark.heads = tool == "line" ? "none" : "end";
    });
}
void Board::setStrength(int percent) {
    percent = std::clamp(percent, 1, 100);
    auto b = brushes.get("blur");
    b.strength = percent;
    brushes.customize("blur", b);
    change("strength", [&](Edit& mark) {
        if (mark.filter())
            mark.strength = percent;
    });
}
void Board::setWhole(bool whole) {
    auto b = brushes.get("eraser");
    b.whole = whole;
    brushes.customize("eraser", b);
    if (chosen)
        chosen();
}
void Board::clear() {
    if (busy() || doc.marks().isEmpty())
        return;
    finish(false);
    commit({});
    pick({});
}
void Board::setDash(const QString& dash) {
    if (dash != "solid" && dash != "dash" && dash != "dot")
        return;
    const auto tool = style().tool;
    if (fillable(tool) || tool == "line" || tool == "arrow") {
        auto b = brushes.get(tool);
        b.dash = dash;
        brushes.customize(tool, b);
    }
    change({}, [&](Edit& mark) {
        if (mark.shape() || mark.linear())
            mark.dash = dash;
    });
}
void Board::setHeads(const QString& heads) {
    if (heads != "none" && heads != "start" && heads != "end" && heads != "both")
        return;
    const auto tool = heads == "none" ? QString("line") : QString("arrow");
    if (!count() && (current == "line" || current == "arrow") && current != tool)
        brushes.carryStyle(current, tool);
    auto b = brushes.get(tool);
    b.heads = heads;
    brushes.customize(tool, b);
    if (!count()) {
        if (current == "line" || current == "arrow") {
            use(tool);
            if (chosen)
                chosen();
        }
        return;
    }
    change({}, [&](Edit& mark) {
        if (mark.linear()) {
            mark.tool = tool;
            mark.heads = heads;
        }
    });
}
void Board::setRounding(int percent) {
    percent = std::clamp(percent, 0, 100);
    auto b = brushes.get("rect");
    b.rounding = percent;
    brushes.customize("rect", b);
    brushes.setShape("rect", b.filled, percent == 0);
    change("rounding", [&](Edit& mark) {
        if (mark.tool == "rect") {
            mark.sharp = percent == 0;
            mark.rounding = percent;
        }
    });
}
void Board::setFill(const QColor& fill) {
    if (!fill.isValid())
        return;
    const auto tool = style().tool;
    if (fillable(tool)) {
        auto b = brushes.get(tool);
        b.fill = fill;
        brushes.customize(tool, b);
        brushes.setShape(tool, true, b.sharp);
    }
    change("fill", [&](Edit& mark) {
        if (mark.shape()) {
            mark.fill = fill;
            mark.filled = true;
        }
    });
}
void Board::settle() {
    doc.seal();
}

void Board::selectAll() {
    if (busy() || writing)
        return;
    QList<int> ids;
    for (const auto& mark : doc.marks())
        ids << mark.id;
    if (ids.isEmpty())
        return;
    current = "select";
    picks.clear();
    pick(ids);
}
void Board::deselect() {
    pick({});
}
void Board::remove() {
    if (busy() || picks.isEmpty())
        return;
    QList<Edit> rest;
    for (const auto& mark : doc.marks())
        if (!picks.contains(mark.id))
            rest << mark;
    commit(rest);
    pick({});
}
void Board::duplicate() {
    if (busy() || picks.isEmpty())
        return;
    auto list = doc.marks();
    QList<int> ids;
    for (const auto& mark : doc.marks())
        if (picks.contains(mark.id)) {
            auto copy = mark;
            copy.id = doc.mint();
            copy.points.translate(QPointF(12, 12) / zoom);
            ids << copy.id;
            list << copy;
        }
    commit(list);
    pick(ids);
}
void Board::raise(int steps) {
    if (busy() || picks.isEmpty())
        return;
    auto list = doc.marks();
    auto chosenMark = [&](const Edit& mark) { return picks.contains(mark.id); };
    if (steps == INT_MAX)
        std::stable_partition(list.begin(), list.end(), std::not_fn(chosenMark));
    else if (steps == INT_MIN)
        std::stable_partition(list.begin(), list.end(), chosenMark);
    else if (steps > 0) {
        for (auto i = list.size() - 1; i-- > 0;)
            if (chosenMark(list[i]) && !chosenMark(list[i + 1]))
                list.swapItemsAt(i, i + 1);
    } else
        for (qsizetype i = 1; i < list.size(); ++i)
            if (chosenMark(list[i]) && !chosenMark(list[i - 1]))
                list.swapItemsAt(i, i - 1);
    commit(list);
}

QByteArray Board::pack() const {
    QJsonArray list;
    for (const auto& mark : doc.marks()) {
        if (!picks.contains(mark.id))
            continue;
        QJsonArray points;
        for (const auto& point : mark.points)
            points << point.x() << point.y();
        QJsonArray cuts;
        for (const auto& polygon : mark.cuts.toSubpathPolygons()) {
            QJsonArray ring;
            for (const auto& point : polygon)
                ring << point.x() << point.y();
            cuts.append(ring);
        }
        list << QJsonObject{{"tool", mark.tool},     {"points", points},
                            {"color", mark.color.name(QColor::HexArgb)},
                            {"width", mark.width},   {"label", mark.label},
                            {"angle", mark.angle},   {"filled", mark.filled},
                            {"strength", mark.strength}, {"unit", mark.unit}, {"dash", mark.dash}, {"heads", mark.heads},
                            {"rounding", mark.rounding}, {"cuts", cuts},
                            {"fill",mark.fill.isValid() ? mark.fill.name(QColor::HexArgb) : QString()},
                            {"sharp", mark.sharp},   {"wrapped", mark.wrapped}};
    }
    return QJsonDocument(list).toJson(QJsonDocument::Compact);
}
bool Board::unpack(const QByteArray& data, std::optional<QPointF> centre) {
    if (busy() || data.size() > 32 * 1024 * 1024)
        return false;
    finish(true);
    QList<Edit> marks;
    QRectF all;
    const auto list = QJsonDocument::fromJson(data).array();
    for (const auto& value : list) {
        const auto item = value.toObject();
        Edit mark{item["tool"].toString(), {}, QColor(item["color"].toString()),
                  item["width"].toDouble(), item["label"].toString()};
        const auto points = item["points"].toArray();
        for (qsizetype i = 0; i + 1 < points.size(); i += 2)
            mark.points << QPointF(points[i].toDouble(), points[i + 1].toDouble());
        mark.angle = mark.linear() ? 0 : item["angle"].toDouble();
        mark.filled = item["filled"].toBool();
        mark.sharp = item["sharp"].toBool();
        mark.wrapped = item["wrapped"].toBool();
        mark.strength = item["strength"].toInt(35);
        mark.unit = item["unit"].toDouble(1);
        mark.dash = item["dash"].toString("solid");
        mark.heads = item["heads"].toString(mark.heads);
        mark.rounding = qBound(0, item["rounding"].toInt(20), 100);
        mark.fill = QColor(item["fill"].toString());
        for (const auto& value : item["cuts"].toArray()) {
            QPolygonF polygon;
            const auto ring = value.toArray();
            for (qsizetype i = 0; i + 1 < ring.size(); i += 2)
                if (std::abs(ring[i].toDouble()) < 1e6 && std::abs(ring[i+1].toDouble()) < 1e6)
                    polygon << QPointF(ring[i].toDouble(), ring[i+1].toDouble());
            mark.cuts.addPolygon(polygon);
        }
        if (!mark.color.isValid() || !mark.valid())
            continue;
        if (mark.tool == "text")
            mark.fit();
        mark.id = doc.mint();
        all |= mark.bounds();
        marks << mark;
    }
    if (marks.isEmpty())
        return false;
    const auto delta = centre ? *centre - all.center() : QPointF(12, 12) / zoom;
    QList<int> ids;
    for (auto& mark : marks) {
        mark.points.translate(delta);
        ids << mark.id;
    }
    current = "select";
    commit(doc.marks() + marks);
    picks.clear();
    pick(ids);
    return true;
}

void Board::write(Edit mark) {
    act = Act::None;
    live.clear();
    hovered = 0;
    writing = std::move(mark);
    picks.clear();
    drawn = false;
    if (chosen)
        chosen();
    if (written)
        written();
}
void Board::type(const QString& text) {
    if (!writing || writing->label == text)
        return;
    writing->label = text;
    writing->fit();
    if (written)
        written();
}
void Board::finish(bool keep) {
    if (!writing)
        return;
    auto mark = *std::exchange(writing, std::nullopt);
    while (mark.label.endsWith(u'\n'))
        mark.label.chop(1);
    auto list = doc.marks();
    const bool empty = mark.label.trimmed().isEmpty();
    const auto old = std::find_if(list.begin(), list.end(), [&](const Edit& e) { return e.id == mark.id; });
    if (old != list.end()) {
        if (keep && empty) {
            list.erase(old);
            mark.id = 0;
        } else if (keep) {
            mark.fit();
            *old = mark;
        }
    } else if (keep && !empty) {
        mark.id = doc.mint();
        mark.fit();
        list << mark;
    }
    if (!locked)
        current = "select";
    if (mark.id) {
        picks = {mark.id};
        drawn = true;
    }
    commit(list);
    if (written)
        written();
    if (chosen)
        chosen();
}

void Board::sync() {
    if (act != Act::None) {
        act = Act::None;
        live.clear();
        doomed.clear();
    }
    hovered = 0;
    auto rest = picks;
    rest.removeIf([&](int id) { return !among(doc.marks(), id); });
    pick(rest, drawn && rest == picks);
}

void Board::paint(QPainter& p, const QRectF& picture, const QRectF& seen, bool editing) const {
    const auto& list = marks();
    p.save();
    p.setClipRect(picture.intersected(seen), Qt::IntersectClip);
    doc.draw(p, list, writing ? writing->id : 0, doomed);
    p.restore();
    if (!editing)
        return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    bool clipped = false;
    for (const auto& mark : list) {
        if (picture.contains(mark.bounds()) || mark.filter() || (writing && writing->id == mark.id))
            continue;
        if (!std::exchange(clipped, true)) {
            QPainterPath outside;
            outside.addRect(view.isEmpty() ? mark.bounds().united(picture) : view.united(picture));
            outside.addRect(picture);
            p.save();
            p.setClipPath(outside, Qt::IntersectClip);
            p.setOpacity(p.opacity() * .3);
        }
        mark.draw(p);
    }
    if (clipped)
        p.restore();

    const auto line = [&](const QPainterPath& path, qreal width) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(12, 24, 37, 110), (width + 1.4) / zoom));
        p.drawPath(path);
        p.setPen(QPen(Implements::accent, width / zoom));
        p.drawPath(path);
    };
    const auto border = [](const Frame& frame) {
        QPainterPath path;
        path.addPolygon(frame.turn().map(
            QPolygonF(frame.box.adjusted(-frame.pad, -frame.pad, frame.pad, frame.pad))));
        return path;
    };
    const auto outline = [&](const Edit& mark, qreal width) {
        if (mark.linear())
            line(mark.path(), width);
        else {
            const bool stroked = !mark.solid() || mark.shape();
            line(border({mark.box(), mark.angle, (stroked ? mark.width / 2 : 0) + slack / zoom}), width);
        }
    };
    if (const auto* mark = hovered ? find(hovered) : nullptr)
        outline(*mark, 1.2);
    if (act == Act::Draw || act == Act::Erase || writing) {
        p.restore();
        return;
    }
    if (count() > 1)
        for (int id : picks)
            if (const auto* mark = find(id))
                outline(*mark, .8);
    if (const auto around = frame())
        line(border(*around), 1.4);
    if (act == Act::Area) {
        const auto area = QRectF(start, last).normalized();
        auto tint = Implements::accent;
        tint.setAlpha(34);
        p.fillRect(area, tint);
        QPainterPath path;
        path.addRect(area);
        line(path, 1);
    } else if (act != Act::Move) {
        const auto points = grips();
        for (const auto& point : points) {
            const bool centre = point.grip == Middle || point.grip == Turn;
            p.setPen(QPen(QColor("#0c1825"), 1.4 / zoom));
            p.setBrush(centre ? Implements::accent : Implements::paper);
            const qreal radius = (centre ? gripRadius - .5 : gripRadius) / zoom;
            if (centre)
                p.drawEllipse(point.at, radius, radius);
            else
                p.drawRect(QRectF(point.at.x() - radius, point.at.y() - radius, radius * 2, radius * 2));
        }
    }
    p.restore();
}

void Board::sample(QPainter& p, const QRectF& area) const {
    const auto look = style();
    if (look.tool.isEmpty() || look.tool == "text")
        return;
    const bool dark = look.inked && look.ink.lightnessF() < .18;
    const qreal rim = look.tool == "redact" ? .5 : dark ? 1 : 0;
    const auto safe = area.marginsRemoved(QMarginsF(6 + rim, 6 + rim, 6 + rim, 6 + rim));
    if (safe.width() <= 1 || safe.height() <= 1)
        return;
    const auto middle = safe.center();
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    if (look.tool == "eraser" || Implements::covers(look.tool)) {
        const qreal limit = std::min(safe.height(), safe.width() - 1);
        qreal size = look.size;
        if (look.maximum > limit && size > limit / 2) {
            // Keep ordinary strokes at cursor size and leave room for the full slider range.
            const qreal actual = limit / 2;
            size = actual + (size - actual) * (limit - actual) / (look.maximum - actual);
        }
        const QPointF from(safe.left() + size / 2, middle.y()), to(safe.right() - size / 2, middle.y());
        QPainterPath path(from);
        path.lineTo(to);
        QPainterPathStroker pen;
        pen.setWidth(size);
        pen.setCapStyle(Qt::RoundCap);
        const auto shape = pen.createStroke(path);
        if (look.tool == "eraser") {
            p.fillPath(shape, QColor("#b3bec7"));
            p.setClipPath(shape, Qt::IntersectClip);
            constexpr int cell = 8;
            for (int y = 0; y * cell < safe.height(); ++y)
                for (int x = y % 2; x * cell < safe.width(); x += 2)
                    p.fillRect(QRectF(safe.left() + x * cell, safe.top() + y * cell, cell, cell),
                               QColor("#788590"));
        } else if (look.tool == "redact") {
            p.setPen(QPen(QColor(237, 242, 247, 90), 1));
            p.setBrush(Qt::black);
            p.drawPath(shape);
        } else {
            QImage scene(area.size().toSize(), QImage::Format_RGB32);
            scene.fill(QColor("#586679"));
            QPainter paint(&scene);
            paint.setRenderHint(QPainter::Antialiasing);
            const auto zigzag = [&](qreal start, qreal rise, qreal width, const QColor& color) {
                QPolygonF points;
                for (int i = 0; i < 5; ++i)
                    points << QPointF(i * scene.width() / 4.,
                                      scene.height() * (i % 2 ? start + rise : start));
                paint.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                paint.drawPolyline(points);
            };
            zigzag(.05, .9, 20, QColor("#acceea"));
            zigzag(.85, -.7, 8, QColor("#deebef"));
            paint.end();
            Document cover;
            cover.reset(scene);
            Edit mark{look.tool, {from - area.topLeft(), to - area.topLeft()}, look.ink, size, {}};
            mark.strength = look.strength;
            p.translate(area.topLeft());
            cover.draw(p, {mark});
        }
        p.restore();
        return;
    }
    Edit mark{look.tool, {}, look.ink, look.size, {}};
    mark.dash = look.dash;
    QPainterPath path, heads;
    if (mark.freehand()) {
        const bool marker = look.tool == "highlight";
        path.cubicTo(marker ? QPointF(61, -39) : QPointF(62, -87),
                     marker ? QPointF(65, 17) : QPointF(96, 55),
                     marker ? QPointF(126, -22) : QPointF(158, -32));
    } else if (mark.linear()) {
        path.lineTo(158, look.heads == "none" ? -42 : 0);
        if (look.heads == "start" || look.heads == "both") {
            heads.moveTo(34, -30);
            heads.lineTo(0, 0);
            heads.lineTo(34, 30);
        }
        if (look.heads == "end" || look.heads == "both") {
            heads.moveTo(124, -30);
            heads.lineTo(158, 0);
            heads.lineTo(124, 30);
        }
    } else {
        mark.points = {{0, 0}, look.tool == "ellipse" ? QPointF(124, 60) : QPointF(126, 58)};
        mark.sharp = look.sharp;
        mark.rounding = look.rounding;
        path = mark.path();
    }
    // Fit the entire stroke, including both heads and the true extrema of the cubic.
    auto outline = QPainterPathStroker(mark.pen()).createStroke(path);
    outline.setFillRule(Qt::WindingFill);
    if (!heads.isEmpty()) {
        mark.dash = "solid";
        outline.addPath(QPainterPathStroker(mark.pen()).createStroke(heads));
    }
    const auto bounds = path.boundingRect().united(outline.boundingRect());
    const qreal scale = std::min({1., safe.width() / bounds.width(), safe.height() / bounds.height()});
    p.translate(middle);
    p.scale(scale, scale);
    p.translate(-bounds.center());
    if (dark)
        p.strokePath(outline, QPen(QColor(237, 242, 247, 112), 2, Qt::SolidLine, Qt::RoundCap,
                                   Qt::RoundJoin));
    if (look.filled && mark.shape())
        p.fillPath(path, look.fill);
    p.fillPath(outline, look.ink);
    p.restore();
}
