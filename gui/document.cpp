#include "document.h"
#include "stroke.h"
#include <QCache>
#include <QColorSpace>
#include <QFontMetricsF>
#include <QPainter>
#include <QTextLayout>
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace {
struct Type {
    QPainterPath path;
    QSizeF size;
};
// Letters are kept as outlines of one size (Edit::typeSize), so text looks the same at every zoom and in the export.
const Type& typeset(const QString& label, qreal limit) {
    static QCache<QString, Type> cache(128);
    const auto key = QString::number(limit, 'f', 2) + u'\n' + label;
    if (const auto* known = cache.object(key))
        return *known;
    auto* type = new Type;
    const auto font = Edit::face();
    const QFontMetricsF metrics(font);
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    qreal y = 0, width = 0;
    const auto paragraphs = label.split(u'\n');
    for (const auto& paragraph : paragraphs) {
        QTextLayout layout(paragraph, font);
        layout.setTextOption(option);
        layout.beginLayout();
        for (auto line = layout.createLine(); line.isValid(); line = layout.createLine()) {
            line.setLineWidth(limit > 0 ? limit : 1e7);
            const auto text = paragraph.mid(line.textStart(), line.textLength());
            type->path.addText(QPointF(0, y + metrics.ascent()), font, text);
            width = std::max(width, line.naturalTextWidth());
            y += metrics.height();
        }
        layout.endLayout();
    }
    type->path.setFillRule(Qt::WindingFill);
    type->size = {limit > 0 ? limit : width, y};
    cache.insert(key, type);
    return *type;
}

qreal separation(QPointF p, QPointF a, QPointF b) {
    const auto line = b - a;
    const qreal length = QPointF::dotProduct(line, line);
    const qreal t = length > 0 ? std::clamp(QPointF::dotProduct(p - a, line) / length, 0., 1.) : 0;
    return QLineF(p, a + line * t).length();
}

void average(QImage& image, bool vertical) {
    constexpr int reach = 2;
    const int count = vertical ? image.width() : image.height();
    const int length = vertical ? image.height() : image.width();
    const auto stride = vertical ? image.bytesPerLine() / 4 : 1;
    std::vector<QRgb> line(length);
    for (int i = 0; i < count; ++i) {
        auto* pixels = reinterpret_cast<QRgb*>(image.bits() + (vertical ? 0 : i * image.bytesPerLine())) +
                       (vertical ? i : 0);
        for (int j = 0; j < length; ++j)
            line[j] = pixels[j * stride];
        int sum[4]{};
        auto take = [&](int at, int sign) {
            const auto value = line[std::clamp(at, 0, length - 1)];
            sum[0] += sign * qAlpha(value);
            sum[1] += sign * qRed(value);
            sum[2] += sign * qGreen(value);
            sum[3] += sign * qBlue(value);
        };
        for (int j = -reach; j <= reach; ++j)
            take(j, 1);
        constexpr int size = 2 * reach + 1;
        for (int j = 0; j < length; ++j) {
            auto mean = [&](int channel) { return (sum[channel] + size / 2) / size; };
            pixels[j * stride] = qRgba(mean(1), mean(2), mean(3), mean(0));
            take(j - reach, -1);
            take(j + reach + 1, 1);
        }
    }
}

size_t digest(const Edit& mark, size_t seed) {
    seed = qHashBits(mark.points.constData(), mark.points.size() * sizeof(QPointF), seed);
    for (int i = 0; i < mark.cuts.elementCount(); ++i) {
        const auto el = mark.cuts.elementAt(i);
        seed = qHashMulti(seed, el.x, el.y, int(el.type));
    }
    return qHashMulti(seed, mark.rounding, mark.heads, mark.dash, mark.fill.rgba(), mark.tool,
                      mark.color.rgba(), mark.width, mark.label, mark.angle, mark.filled, mark.sharp,
                      mark.wrapped, mark.strength, mark.unit);
}

bool paintable(const QImage& image) {
    return image.format() != QImage::Format_Indexed8 && image.depth() >= 16;
}

QImage mosaic(QImage image, qreal size) {
    image.convertTo(QImage::Format_ARGB32_Premultiplied);
    const auto count = [&](int length) { return std::max(1, int(std::ceil(length / size - 1e-6))); };
    QImage cells(count(image.width()), count(image.height()), image.format());
    const auto edge = [&](int index, int length) { return std::min(length, qRound(index * size)); };
    for (int row = 0; row < cells.height(); ++row) {
        auto* out = reinterpret_cast<QRgb*>(cells.scanLine(row));
        const int top = std::min(image.height() - 1, edge(row, image.height()));
        const int bottom = std::max(top + 1, edge(row + 1, image.height()));
        for (int column = 0; column < cells.width(); ++column) {
            const int left = std::min(image.width() - 1, edge(column, image.width()));
            const int right = std::max(left + 1, edge(column + 1, image.width()));
            quint64 sum[4]{};
            for (int y = top; y < bottom; ++y) {
                const auto* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
                for (int x = left; x < right; ++x) {
                    sum[0] += qAlpha(line[x]);
                    sum[1] += qRed(line[x]);
                    sum[2] += qGreen(line[x]);
                    sum[3] += qBlue(line[x]);
                }
            }
            const quint64 pixels = quint64(bottom - top) * (right - left);
            const auto mean = [&](int channel) { return int((sum[channel] + pixels / 2) / pixels); };
            out[column] = qRgba(mean(1), mean(2), mean(3), mean(0));
        }
    }
    return cells;
}

QTransform level(QImage& picture, qreal degrees) {
    const QSizeF size = picture.size();
    const qreal scale = Edit::cover(size, degrees);
    const QSize kept(std::max(1, qRound(size.width() / scale)), std::max(1, qRound(size.height() / scale)));
    const auto map = QTransform::fromTranslate(-size.width() / 2, -size.height() / 2) *
                     QTransform().rotate(degrees) *
                     QTransform::fromTranslate(kept.width() / 2., kept.height() / 2.);
    if (!paintable(picture))
        picture.convertTo(QImage::Format_ARGB32_Premultiplied);
    QImage turned(kept, picture.format());
    turned.setColorSpace(picture.colorSpace());
    turned.fill(Qt::transparent);
    QPainter painter(&turned);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setTransform(map);
    painter.drawImage(0, 0, picture);
    painter.end();
    picture = turned;
    return map;
}

QTransform revise(QImage& picture, const Edit& change) {
    QTransform map;
    if (change.tool == "crop") {
        auto wanted = change.points.boundingRect();
        if (!qFuzzyIsNull(change.angle)) {
            const auto before = picture.size();
            map = level(picture, change.angle);
            wanted = QTransform::fromScale(qreal(picture.width()) / before.width(),
                                           qreal(picture.height()) / before.height())
                         .mapRect(wanted);
        }
        const auto area = wanted.toAlignedRect().intersected(picture.rect());
        picture = picture.copy(area);
        map *= QTransform::fromTranslate(-area.x(), -area.y());
    } else if (change.tool == "resize") {
        const QSize size(qRound(change.points.front().x()), qRound(change.points.front().y()));
        map.scale(double(size.width()) / picture.width(), double(size.height()) / picture.height());
        picture = picture.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    } else {
        if (change.tool == "flip")
            map.scale(-1, 1);
        else if (change.tool == "flop")
            map.scale(1, -1);
        else
            map.rotate(change.tool == "left" ? -90 : 90);
        map = QImage::trueMatrix(map, picture.width(), picture.height());
        picture = picture.transformed(map);
    }
    return map;
}
} // namespace

QFont Edit::face(int pixels) {
    QFont font("Adwaita Sans");
    font.setPixelSize(std::max(1, pixels));
    font.setWeight(QFont::Bold);
    return font;
}

qreal Edit::cover(QSizeF size, qreal degrees) {
    const qreal turn = qDegreesToRadians(std::abs(degrees));
    if (size.isEmpty())
        return 1;
    return std::cos(turn) +
           std::sin(turn) * std::max(size.width() / size.height(), size.height() / size.width());
}

// Whole picture units, so the blocks of a pixelation keep their place while the stroke grows.
int Edit::cell() const {
    return std::max(2, qRound(unit * (3 + .45 * strength)));
}

bool Edit::operator==(const Edit& other) const {
    return id == other.id && tool == other.tool && points == other.points && color == other.color &&
           width == other.width && label == other.label && angle == other.angle &&
           filled == other.filled && sharp == other.sharp && wrapped == other.wrapped &&
           dash == other.dash && heads == other.heads && fill == other.fill &&
           rounding == other.rounding && cuts == other.cuts && strength == other.strength &&
           unit == other.unit;
}

bool Edit::valid() const {
    static const QSet<QString> tools = {"pen",     "highlight", "line",   "arrow", "rect",
                                        "ellipse", "diamond", "triangle", "text",      "redact", "blur",  "pixelate"};
    constexpr qreal limit = 1e6;
    if (!tools.contains(tool) || points.isEmpty() || points.size() > 200000 || !(width > 0) ||
        width > limit || !std::isfinite(angle) || strength < 1 || strength > 100 || !(unit > 0) ||
        unit > limit)
        return false;
    for (const auto& point : points)
        if (!(std::abs(point.x()) < limit && std::abs(point.y()) < limit))
            return false;
    if (tool == "text")
        return !label.trimmed().isEmpty();
    return freehand() || points.size() == 2 || (linear() && points.size() == 3);
}

QPointF Edit::middle() const {
    return points.size() == 3 ? points[1] : (points.front() + points.back()) / 2;
}

QPainterPath Edit::spine() const {
    QPainterPath line;
    line.moveTo(points.front());
    if (points.size() == 3 && sharp)
        line.lineTo(points[1]);
    if (points.size() == 3 && !sharp)
        line.quadTo(2 * points[1] - (points.front() + points.back()) / 2, points.back());
    else
        line.lineTo(points.back());
    return line;
}

QRectF Edit::box() const {
    if (points.isEmpty())
        return {};
    if (linear())
        return spine().boundingRect();
    return freehand() ? points.boundingRect() : QRectF(points.front(), points.back()).normalized();
}

QTransform Edit::spin() const {
    if (qFuzzyIsNull(angle))
        return {};
    const auto centre = box().center();
    return QTransform::fromTranslate(-centre.x(), -centre.y()) * QTransform().rotate(angle) *
           QTransform::fromTranslate(centre.x(), centre.y());
}

QPainterPath Edit::path() const {
    QPainterPath path;
    if (points.isEmpty())
        return path;
    const auto area = box();
    if (freehand())
        return Stroke::curve(points);
    if (linear()) {
        path = spine();
        path.addPath(arrows());
        return path;
    }
    if (tool == "text") {
        const qreal scale = width / typeSize;
        const auto& type = typeset(label, wrapped ? area.width() / scale : 0);
        return QTransform(scale, 0, 0, scale, area.x(), area.y()).map(type.path);
    }
    if (tool == "ellipse")
        path.addEllipse(area);
    else if (tool == "triangle") {
        path.addPolygon(QPolygonF{{area.center().x(),area.top()},area.bottomRight(),area.bottomLeft()});
        path.closeSubpath();
    } else if (tool == "diamond") {
        const auto c = area.center();
        path.addPolygon(QPolygonF{{c.x(),area.top()}, {area.right(),c.y()}, {c.x(),area.bottom()}, {area.left(),c.y()}});
        path.closeSubpath();
    } else if (tool == "rect" && !sharp && rounding > 0) {
        const qreal radius = std::min(area.width(), area.height()) * rounding / 200;
        path.addRoundedRect(area, radius, radius);
    } else
        path.addRect(area);
    return path;
}

QPainterPath Edit::arrows() const {
    QPainterPath result;
    if (!linear() || heads == "none")
        return result;
    const auto line = spine();
    const qreal length = line.length(), head = std::min(length * .45, width * 3.2 + 5);
    if (length <= 0)
        return result;
    auto add = [&](QPointF at, qreal offset) {
        const auto tail = line.pointAtPercent(line.percentAtLength(offset));
        QLineF wing(at, tail);
        wing.setLength(head);
        wing.setAngle(wing.angle() + 30);
        result.moveTo(wing.p2());
        result.lineTo(at);
        wing.setAngle(wing.angle() - 60);
        result.lineTo(wing.p2());
    };
    if (heads == "both" || heads == "end")
        add(points.back(), length - head);
    if (heads == "both" || heads == "start")
        add(points.front(), head);
    return result;
}

QPen Edit::pen() const {
    QPen pen(tool == "redact" ? QColor(Qt::black) : color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    if (dash == "dash")
        pen.setDashPattern({4., 2.5});
    else if (dash == "dot")
        pen.setDashPattern({.01, 2.4});
    return pen;
}

QTransform Edit::localFrame() const {
    const auto rect = box();
    const auto centre = rect.center();
    return QTransform(std::max(width, rect.width()), 0, 0, std::max(width, rect.height()),
                      centre.x(), centre.y()) * spin();
}

QPainterPath Edit::painted() const {
    QPainterPath outline;
    outline.setFillRule(Qt::WindingFill);
    if (solid())
        outline.addPath(path());
    if (freehand() && points.boundingRect().size().isNull())
        outline.addEllipse(points.front(), width / 2, width / 2);
    else if (!solid() || shape()) {
        outline.addPath(QPainterPathStroker(pen()).createStroke(linear() ? spine() : path()));
        if (linear()) {
            auto solidPen = pen();
            solidPen.setStyle(Qt::SolidLine);
            outline.addPath(QPainterPathStroker(solidPen).createStroke(arrows()));
        }
    }
    outline = spin().map(outline);
    return cuts.isEmpty() ? outline : outline.subtracted(localFrame().map(cuts));
}

QRectF Edit::bounds() const {
    const qreal pad = solid() && !shape() ? 0 : width / 2;
    const auto shape = tool == "text" ? QRectF(box()) : path().boundingRect();
    return spin().mapRect(shape).adjusted(-pad, -pad, pad, pad);
}

qreal Edit::distance(QPointF point) const {
    if (!cuts.isEmpty() && localFrame().map(cuts).contains(point))
        return std::numeric_limits<qreal>::max();
    point = spin().inverted().map(point);
    QPainterPath shape;
    if (tool == "text")
        shape.addRect(box());
    else
        shape = path();
    if (solid() && shape.contains(point))
        return 0;
    qreal nearest = std::numeric_limits<qreal>::max();
    const auto outlines = shape.toSubpathPolygons();
    for (const auto& line : outlines) {
        for (qsizetype i = 1; i < line.size(); ++i)
            nearest = std::min(nearest, separation(point, line[i - 1], line[i]));
        if (line.size() == 1)
            nearest = std::min(nearest, separation(point, line[0], line[0]));
    }
    if (outlines.isEmpty())
        nearest = separation(point, points.front(), points.back());
    return std::max(0., solid() ? nearest : nearest - width / 2);
}

void Edit::fit() {
    const auto old = box();
    const auto corner = spin().map(old.topLeft());
    const qreal scale = width / typeSize;
    const auto size = typeset(label, wrapped ? old.width() / scale : 0).size * scale;
    points = {old.topLeft(), old.topLeft() + QPointF(size.width(), size.height())};
    points.translate(corner - spin().map(old.topLeft()));
}

void Edit::transform(const QTransform& map, bool weight) {
    const auto oldCuts = cuts.isEmpty() ? QPainterPath() : map.map(localFrame().map(cuts));
    const auto fitCuts = [&] {
        if (!oldCuts.isEmpty())
            cuts = localFrame().inverted().map(oldCuts);
    };
    const qreal turn = map.determinant(), scale = std::sqrt(std::abs(turn));
    if (weight && tool != "text") {
        width *= scale;
        unit *= scale;
    }
    if (linear()) {
        points = map.map(points);
        fitCuts();
        return;
    }
    const auto from = box().center(), to = map.map(from);
    const QTransform linear(map.m11(), map.m12(), map.m21(), map.m22(), 0, 0);
    const qreal radians = qDegreesToRadians(angle);
    const auto across = linear.map(QPointF(std::cos(radians), std::sin(radians)));
    const auto down = linear.map(QPointF(-std::sin(radians), std::cos(radians)));
    qreal sx = std::hypot(across.x(), across.y()), sy = std::hypot(down.x(), down.y());
    qreal next = qRadiansToDegrees(std::atan2(across.y(), across.x()));
    if (turn < 0) {
        if (std::abs(std::remainder(next + angle, 360.)) > 90) {
            next += 180;
            sx = -sx;
        } else
            sy = -sy;
    }
    angle = std::remainder(next, 360.);
    if (tool == "text") {
        width *= scale;
        const auto half = QPointF(box().width(), box().height()) * scale / 2;
        points = {to - half, to + half};
        fit();
        fitCuts();
        return;
    }
    for (auto& point : points)
        point = to + QPointF((point.x() - from.x()) * sx, (point.y() - from.y()) * sy);
    if (tool != "triangle" && std::abs(std::remainder(angle, 90.)) < 1e-6) {
        points = spin().map(points);
        angle = 0;
    }
    fitCuts();
}

void Edit::draw(QPainter& p) const {
    if (points.isEmpty() || filter())
        return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    if (!cuts.isEmpty()) {
        QPainterPath keep;
        keep.addRect(bounds().adjusted(-1,-1,1,1));
        p.setClipPath(keep.subtracted(localFrame().map(cuts)), Qt::IntersectClip);
    }
    p.setTransform(spin(), true);
    if (shape() && filled && fill.isValid())
        p.fillPath(path(), fill);
    if (solid() && !(shape() && fill.isValid()))
        p.fillPath(path(), color);
    else {
        p.setBrush(Qt::NoBrush);
        p.setPen(pen());
        if (freehand() && points.boundingRect().size().isNull())
            p.drawPoint(points.front());
        else if (linear() && dash != "solid") {
            p.drawPath(spine());
            p.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPath(arrows());
        } else
            p.drawPath(path());
    }
    p.restore();
}

void Document::reset(QImage picture) {
    original = rendered = std::move(picture);
    extent = rendered.rect();
    ground = {};
    changes.clear();
    steps = {Step{}};
    cursor = exported = 0;
    composite = toned = {};
    patches.clear();
}

void Document::reset(Ground source, const QRect& area) {
    reset(QImage());
    ground = std::move(source);
    extent = area;
}

void Document::push(Step step) {
    if (exported > cursor)
        exported = 0;
    steps.resize(cursor + 1);
    steps.append(std::move(step));
    ++cursor;
    composite = {};
}
bool Document::extends(const QString& kind) const {
    return !kind.isEmpty() && kind == steps[cursor].kind && cursor > 0 && cursor != exported && !canRedo();
}

bool Document::commit(QList<Edit> marks, const QString& kind) {
    auto& now = steps[cursor];
    if (marks == now.marks)
        return false;
    if (extends(kind)) {
        now.marks = std::move(marks);
        composite = {};
    } else
        push({std::move(marks), now.changes, kind, now.frame, now.grade});
    return true;
}

bool Document::setGrade(const Grade& grade, const QString& kind) {
    auto& now = steps[cursor];
    if (rendered.isNull() || grade == now.grade)
        return false;
    if (extends(kind))
        now.grade = grade;
    else
        push({now.marks, now.changes, kind, now.frame, grade});
    composite = toned = {};
    return true;
}

bool Document::setFrame(QRect area) {
    if (area.isEmpty() || area == frame())
        return false;
    push({marks(), steps[cursor].changes, {}, area, grade()});
    return true;
}

bool Document::apply(Edit edit) {
    static const QSet<QString> pictures = {"rotate", "left", "flip", "flop", "resize", "crop"};
    if (rendered.isNull() || edit.points.isEmpty())
        return false;
    if (!pictures.contains(edit.tool)) {
        if (!edit.valid())
            return false;
        edit.id = mint();
        if (edit.tool == "text")
            edit.fit();
        return commit(marks() + QList{edit});
    }
    if (edit.tool == "resize") {
        const auto size = edit.points.front();
        if (!(size.x() >= 1 && size.y() >= 1 && size.x() <= 65535 && size.y() <= 65535) ||
            qint64(qRound(size.x())) * qRound(size.y()) > 100000000 ||
            size.toPoint() == QPoint(rendered.width(), rendered.height()))
            return false;
    }
    if (edit.tool == "crop") {
        const auto area = edit.points.boundingRect().toAlignedRect().intersected(rendered.rect());
        if (area.isEmpty() || !(std::abs(edit.angle) <= 45) ||
            (area == rendered.rect() && qFuzzyIsNull(edit.angle)))
            return false;
    }
    Step next{marks(), steps[cursor].changes + 1, {}, {}, grade()};
    changes.resize(steps[cursor].changes);
    const auto map = revise(rendered, edit);
    extent = rendered.rect();
    toned = {};
    for (auto& mark : next.marks)
        mark.transform(map, true);
    changes.append(std::move(edit));
    push(std::move(next));
    return true;
}

void Document::move(qsizetype to) {
    const auto before = steps[cursor].changes, after = steps[to].changes;
    if (before != after || steps[cursor].grade != steps[to].grade)
        toned = {};
    seal();
    cursor = to;
    seal();
    composite = {};
    if (after == before)
        return;
    if (after < before)
        rendered = original;
    for (auto i = after < before ? 0 : before; i < after; ++i)
        revise(rendered, changes[i]);
    extent = rendered.rect();
}
bool Document::undo() {
    if (!canUndo())
        return false;
    move(cursor - 1);
    return true;
}
bool Document::redo() {
    if (!canRedo())
        return false;
    move(cursor + 1);
    return true;
}

const QImage& Document::developed() const {
    if (grade().neutral())
        return rendered;
    if (toned.isNull())
        toned = grade().apply(rendered);
    return toned;
}

const QImage& Document::image() const {
    const auto& picture = developed();
    if (marks().isEmpty())
        return picture;
    if (composite.isNull()) {
        composite = paintable(picture) ? picture
                                       : picture.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QPainter painter(&composite);
        draw(painter, marks());
    }
    return composite;
}

void Document::draw(QPainter& painter, const QList<Edit>& marks, int hidden,
                    const QSet<int>& faded) const {
    QHash<size_t, Patch> used;
    paint(painter, marks, marks.size(), hidden, faded, used);
    patches = std::move(used);
}

void Document::paint(QPainter& painter, const QList<Edit>& marks, qsizetype count, int hidden,
                     const QSet<int>& faded, QHash<size_t, Patch>& used) const {
    for (qsizetype i = 0; i < count; ++i) {
        const auto& mark = marks[i];
        if (hidden && mark.id == hidden)
            continue;
        const qreal opacity = painter.opacity();
        if (faded.contains(mark.id))
            painter.setOpacity(opacity * .25);
        if (mark.filter())
            cover(painter, marks, i, hidden, used);
        else
            mark.draw(painter);
        painter.setOpacity(opacity);
    }
}

void Document::cover(QPainter& painter, const QList<Edit>& marks, qsizetype index, int hidden,
                     QHash<size_t, Patch>& used) const {
    const auto& mark = marks[index];
    const auto shape = mark.painted();
    const int cell = mark.cell();
    const bool soft = mark.tool == "blur";
    const int tile = (255 / cell + 1) * cell, margin = soft ? 2 * cell : 0;
    const auto touched = shape.boundingRect().adjusted(-margin, -margin, margin, margin).intersected(extent);
    if (touched.isEmpty())
        return;
    const auto snap = [tile](qreal value, int from, bool up) {
        const qreal tiles = (value - from) / tile;
        return from + int(up ? std::ceil(tiles) : std::floor(tiles)) * tile;
    };
    const QPoint first(snap(touched.left(), extent.left(), false), snap(touched.top(), extent.top(), false));
    const QPoint last(snap(touched.right(), extent.left(), true), snap(touched.bottom(), extent.top(), true));
    const auto area = QRect(first, last - QPoint(1, 1)).intersected(extent);
    auto key = qHashMulti(0, ground ? 0 : developed().cacheKey(), area.x(), area.y(), area.width(),
                          area.height(), hidden, soft, cell);
    QRectF reach = area;
    for (auto i = index; i-- > 0;) {
        const auto& lower = marks[i];
        const auto extent = lower.bounds();
        if (!extent.intersects(reach))
            continue;
        key = digest(lower, key);
        if (lower.filter())
            reach |= extent;
    }
    auto patch = used.constFind(key);
    if (patch == used.constEnd()) {
        if (const auto known = patches.constFind(key); known != patches.constEnd())
            patch = used.insert(key, *known);
        else {
            auto below = ground ? ground(area) : developed().copy(area);
            if (below.isNull())
                return;
            if (!paintable(below))
                below.convertTo(QImage::Format_ARGB32_Premultiplied);
            const qreal density = qreal(below.width()) / area.width();
            {
                QPainter under(&below);
                under.scale(density, qreal(below.height()) / area.height());
                under.translate(-area.topLeft());
                paint(under, marks, index, hidden, {}, used);
            }
            const qreal step = soft ? std::max(1., cell / 3.) : cell;
            auto cells = mosaic(std::move(below), step * density);
            for (int pass = 0; soft && pass < 3; ++pass)
                for (bool vertical : {false, true})
                    average(cells, vertical);
            const QRectF spread(area.topLeft(), QSizeF(cells.size()) * step);
            patch = used.insert(key, {std::move(cells), spread});
        }
    }
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setClipPath(shape, Qt::IntersectClip);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, soft);
    painter.drawImage(patch->area, patch->image);
    painter.restore();
}
