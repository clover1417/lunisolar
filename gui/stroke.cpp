#include "stroke.h"
#include <QLineF>
#include <algorithm>
#include <vector>

namespace {
qreal gap(QPointF a, QPointF b) {
    return QLineF(a, b).length();
}

// Mouse positions are whole pixels, so a slow line arrives as a staircase. Average both neighbours
// within a few pixels. The window closes towards the ends to hold them in place.
QPolygonF level(const QPolygonF& samples, qreal grain) {
    QPolygonF points;
    for (const auto& sample : samples)
        if (points.isEmpty() || gap(sample, points.last()) > grain * 1e-3)
            points << sample;
    const auto count = points.size();
    if (count < 3)
        return points;
    std::vector<qreal> run(count, 0);
    for (qsizetype i = 1; i < count; ++i)
        run[i] = run[i - 1] + gap(points[i], points[i - 1]);
    const qreal total = run.back(), reach = 7 * grain, step = 2 * grain;
    QPolygonF result{points.first()};
    qreal next = step;
    for (qsizetype i = 1; i + 1 < count; ++i) {
        if (run[i] < next || total - run[i] < step / 2)
            continue;
        const qreal window = std::min({reach, run[i], total - run[i]});
        QPointF sum = points[i];
        qreal weight = 1;
        auto add = [&](qsizetype j, qreal distance) {
            const qreal share = 1 - distance / window;
            sum += points[j] * share;
            weight += share;
        };
        for (qsizetype j = i - 1; j >= 0 && run[i] - run[j] < window; --j)
            add(j, run[i] - run[j]);
        for (qsizetype j = i + 1; j < count && run[j] - run[i] < window; ++j)
            add(j, run[j] - run[i]);
        result << sum / weight;
        next = run[i] + step;
    }
    return result << points.last();
}
} // namespace

QPolygonF Stroke::settle(const QPolygonF& samples, qreal grain) {
    const auto points = level(samples, grain);
    if (points.size() < 3)
        return points;
    // Filter between both neighbours so a pause or change of direction does not pull
    // the stroke behind the pointer. Distant samples get short tangent guides instead.
    const qreal reach = 4 * grain;
    QPolygonF centre{points.first()};
    for (qsizetype i = 1; i < points.size(); ++i) {
        const auto from = points[i - 1], at = points[i];
        const qreal span = gap(from, at);
        if (span > 2 * reach) {
            const auto guide = (at - from) * (reach / span);
            centre << from + guide << at - guide;
        }
        if (i + 1 < points.size() && span > 0 && span <= reach) {
            const auto next = points[i + 1];
            const qreal after = gap(at, next);
            if (after > 0 && after <= reach) {
                const auto chord = from + (next - from) * (span / (span + after));
                centre << at + .35 * (chord - at);
                continue;
            }
        }
        centre << at;
    }
    return centre;
}

QPainterPath Stroke::curve(const QPolygonF& centre) {
    QPainterPath path;
    if (centre.isEmpty())
        return path;
    path.moveTo(centre.first());
    const auto count = centre.size();
    if (count < 3) {
        path.lineTo(centre.last());
        return path;
    }
    for (qsizetype i = 1; i + 1 < count; ++i)
        path.quadTo(centre[i], i + 2 == count ? centre[i + 1] : (centre[i] + centre[i + 1]) / 2);
    return path;
}
