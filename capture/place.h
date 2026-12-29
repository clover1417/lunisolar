#pragma once
#include <QList>
#include <QPointF>
#include <QRect>
#include <QString>
#include <optional>

namespace shutter {

struct Room {
    QString name;
    QRect area, usable;
};
struct Shape {
    QSize size;
    bool level = true;
    int gap = 0;
};
struct Place {
    enum Spot { Below, Above, Right, Left, Elsewhere, Kept, Inside };
    Spot spot = Inside;
    int room = 0;
    QRect box;
    int shape = 0;
};

int roomFor(const QList<Room>& rooms, const QRect& subject);
Place placeControls(const QList<Room>& rooms, const QRect& subject, const QList<Shape>& shapes);
std::optional<Place> keepControls(const QList<Room>& rooms, const QRect& subject, QSize size,
                                  const QString& room, QPointF share);
QPointF shareOf(const Room& room, const QRect& box);
QList<QRect> screenEdges(const QRect& screen, int thickness);
QList<QRect> cornerMarks(const QList<Room>& rooms, const QRect& subject, int length, int width,
                         int gap);

} // namespace shutter
