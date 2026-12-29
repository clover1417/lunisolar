#include "place.h"
#include <algorithm>
#include <array>
#include <numeric>

namespace shutter {
namespace {
QRect within(QRect box, const QRect& area) {
    box.moveLeft(std::max(area.left(), std::min(box.left(), area.right() - box.width() + 1)));
    box.moveTop(std::max(area.top(), std::min(box.top(), area.bottom() - box.height() + 1)));
    return box;
}
qint64 shared(const QRect& a, const QRect& b) {
    const auto both = a.intersected(b);
    return both.isEmpty() ? 0 : qint64(both.width()) * both.height();
}
std::optional<QRect> beside(const QRect& area, const QRect& subject, Place::Spot spot, QSize size,
                            int gap) {
    QRect box({}, size);
    box.moveCenter(subject.intersected(area).center());
    const auto slid = within(box, area.adjusted(gap, gap, -gap, -gap));
    if (spot == Place::Below || spot == Place::Above) {
        box.moveLeft(slid.left());
        spot == Place::Below ? box.moveTop(subject.bottom() + 1 + gap)
                             : box.moveBottom(subject.top() - 1 - gap);
    } else {
        box.moveTop(slid.top());
        spot == Place::Right ? box.moveLeft(subject.right() + 1 + gap)
                             : box.moveRight(subject.left() - 1 - gap);
    }
    return area.contains(box) && !box.intersects(subject) ? std::optional(box) : std::nullopt;
}
} // namespace

int roomFor(const QList<Room>& rooms, const QRect& subject) {
    int best = 0;
    for (int i = 1; i < rooms.size(); ++i)
        if (shared(rooms[i].area, subject) > shared(rooms[best].area, subject))
            best = i;
    return best;
}

Place placeControls(const QList<Room>& rooms, const QRect& subject, const QList<Shape>& shapes) {
    if (rooms.isEmpty() || shapes.isEmpty())
        return {};
    QList<int> order(rooms.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        return shared(rooms[a].area, subject) > shared(rooms[b].area, subject);
    });
    for (const bool usable : {true, false})
        for (int i = 0; i < shapes.size(); ++i)
            for (int room : order) {
                const auto& area = usable ? rooms[room].usable : rooms[room].area;
                if (!shared(area, subject))
                    continue;
                for (auto spot : shapes[i].level ? std::array{Place::Below, Place::Above}
                                                 : std::array{Place::Right, Place::Left})
                    if (const auto box = beside(area, subject, spot, shapes[i].size, shapes[i].gap))
                        return {spot, room, *box, i};
            }
    const auto largest = [&](const QRect& area) {
        for (int i = 0; i < shapes.size(); ++i)
            if (shapes[i].level && shapes[i].size.width() <= area.width())
                return i;
        return int(shapes.size()) - 1;
    };
    const auto centered = [&](int room, bool low) {
        const auto& area = rooms[room].usable;
        const int shape = largest(area), gap = shapes[shape].gap;
        QRect box({}, shapes[shape].size);
        box.moveCenter(area.center());
        low ? box.moveBottom(area.bottom() - 2 * gap) : box.moveTop(area.top() + gap);
        return Place{low ? Place::Elsewhere : Place::Inside, room, within(box, area), shape};
    };
    for (int room : order)
        if (!shared(rooms[room].area, subject))
            return centered(room, true);
    return centered(order.first(), false);
}

QPointF shareOf(const Room& room, const QRect& box) {
    const auto free = room.area.size() - box.size();
    return {free.width() > 0 ? double(box.left() - room.area.left()) / free.width() : 0,
            free.height() > 0 ? double(box.top() - room.area.top()) / free.height() : 0};
}
std::optional<Place> keepControls(const QList<Room>& rooms, const QRect& subject, QSize size,
                                  const QString& room, QPointF share) {
    for (int i = 0; i < rooms.size(); ++i) {
        const auto& area = rooms[i].area;
        const auto free = area.size() - size;
        if (rooms[i].name != room || free.width() < 0 || free.height() < 0)
            continue;
        const QRect box(area.topLeft() +
                            QPoint(qRound(std::clamp(share.x(), 0., 1.) * free.width()),
                                   qRound(std::clamp(share.y(), 0., 1.) * free.height())),
                        size);
        if (!box.intersects(subject))
            return Place{Place::Kept, i, box, 0};
    }
    return {};
}

QList<QRect> screenEdges(const QRect& screen, int thickness) {
    if (screen.isEmpty() || thickness < 1)
        return {};
    if (screen.width() <= thickness * 2 || screen.height() <= thickness * 2)
        return {screen};
    const int w = screen.width(), h = screen.height();
    return {QRect(screen.topLeft(), QSize(w, thickness)),
            QRect(screen.left(), screen.bottom() + 1 - thickness, w, thickness),
            QRect(screen.left(), screen.top() + thickness, thickness, h - 2 * thickness),
            QRect(screen.right() + 1 - thickness, screen.top() + thickness, thickness, h - 2 * thickness)};
}

QList<QRect> cornerMarks(const QList<Room>& rooms, const QRect& subject, int length, int width,
                         int gap) {
    QList<QRect> marks;
    const int out = gap + width;
    const auto frame = subject.adjusted(-out, -out, out, out);
    length = std::min({length, frame.width() / 2, frame.height() / 2});
    for (const bool right : {false, true})
        for (const bool bottom : {false, true}) {
            const int x = right ? frame.right() + 1 : frame.left();
            const int y = bottom ? frame.bottom() + 1 : frame.top();
            const QRect level(right ? x - length : x, bottom ? y - width : y, length, width);
            const QRect upright(right ? x - width : x, bottom ? y - length : y, width, length);
            for (const auto& mark : {level, upright})
                for (const auto& room : rooms)
                    if (const auto seen = mark.intersected(room.area); !seen.isEmpty())
                        marks << seen;
        }
    return marks;
}
} // namespace shutter
