#pragma once
#include <QPainterPath>
#include <QPolygonF>

namespace Stroke {
// Turns pointer samples into the centre line of a pen stroke. The last sample is kept exactly, so the
// ink never trails the pointer. `grain` is the size of one screen pixel in the units of the samples.
QPolygonF settle(const QPolygonF& samples, qreal grain);
QPainterPath curve(const QPolygonF& centre);
} // namespace Stroke
