#pragma once

#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QStringList>

namespace Implements {
inline const QColor accent("#8bd5ff");
inline const QColor paper("#f7faff");
inline const QStringList tools{"select", "pen",  "eraser", "highlight",
                               "arrow",  "rect", "text",   "redact"};
inline const QColor inkBlue("#61c2ff");
inline const QList<QColor> pigments{inkBlue,           QColor("#a998ff"), QColor("#f092c1"),
                                    QColor("#697eff"), QColor("#32c7bf"), QColor("#ffe776"),
                                    QColor("#65dfb4"), Qt::white,         QColor("#181818")};

struct Brush {
    QColor ink;
    int size;   // Screen pixels.
    int minimum;
    int maximum;
    bool filled = false;
    bool sharp = false;
    QString dash = "solid", heads = "none";
    QColor fill = inkBlue;
    int rounding = 20;
    int strength = 35;
    bool whole = false;
};
inline bool covers(const QString& tool) {
    return tool == "blur" || tool == "pixelate" || tool == "redact";
}
inline QString family(const QString& tool) {
    if (covers(tool))
        return "covers";
    if (tool == "line" || tool == "arrow")
        return "lines";
    if (tool == "rect" || tool == "ellipse" || tool == "triangle" || tool == "diamond")
        return "shapes";
    return tool;
}

class Brushes {
    QSettings settings{QSettings::IniFormat, QSettings::UserScope, "lunar-solar", "brushes"};
    QHash<QString, Brush> cache;

  public:
    static QString slot(const QString& tool) {
        return covers(tool) ? QString("cover") : tool;
    }
    Brush get(const QString& name) {
        const auto tool = slot(name);
        if (cache.contains(tool))
            return cache.value(tool);
        Brush b{inkBlue, 4, 1, 24};
        const bool marker = tool == "highlight";
        if (marker)
            b = {pigments[5], 22, 1, 80};
        else if (tool == "eraser")
            b = {paper, 20, 1, 80};
        else if (tool == "text")
            b = {Qt::white, 36, 10, 144};
        else if (tool == "cover")
            b = {inkBlue, 40, 6, 200};
        const auto color = settings.value(tool + "/color").toString();
        if (const QColor stored(color); stored.isValid())
            b.ink = stored;
        if (marker && color.size() < 9)
            b.ink.setAlpha(126);
        b.filled = settings.value(tool + "/filled", false).toBool();
        b.sharp = settings.value(tool + "/sharp", false).toBool();
        b.strength = qBound(1, settings.value(tool + "/strength", b.strength).toInt(), 100);
        b.whole = settings.value(tool + "/whole", false).toBool();
        b.heads = settings.value(tool + "/heads", tool == "arrow" ? "end" : "none").toString();
        b.dash = settings.value(tool + "/dash", "solid").toString();
        b.rounding = qBound(0, settings.value(tool + "/rounding", b.sharp ? 0 : 20).toInt(), 100);
        b.fill = QColor(settings.value(tool + "/fill", b.ink.name(QColor::HexArgb)).toString());
        b.size = qBound(b.minimum, settings.value(tool + "/size", b.size).toInt(), b.maximum);
        cache.insert(tool, b);
        return b;
    }
    QString latest(const QString& group) const {
        static const QHash<QString, QString> first{
            {"covers", "blur"}, {"lines", "arrow"}, {"shapes", "rect"}};
        const auto tool = settings.value("latest/" + group).toString();
        return family(tool) == group ? tool : first.value(group, group);
    }
    void remember(const QString& tool) {
        const auto group = family(tool);
        if (group != tool && latest(group) != tool)
            settings.setValue("latest/" + group, tool);
    }
    void carryStyle(const QString& from, const QString& to) {
        const auto source = get(from);
        auto b = get(to);
        b.ink = source.ink;
        b.size = qBound(b.minimum, source.size, b.maximum);
        b.dash = source.dash;
        b.filled = source.filled;
        b.fill = source.fill;
        cache.insert(to, b);
    }
    void set(const QString& name, const QColor& ink, int pixels) {
        const auto tool = slot(name);
        auto b = get(tool);
        if (ink.isValid() && ink != b.ink) {
            settings.setValue(tool + "/color", ink.name(QColor::HexArgb));
            b.ink = ink;
        }
        pixels = qBound(b.minimum, pixels, b.maximum);
        if (pixels != b.size) {
            settings.setValue(tool + "/size", pixels);
            b.size = pixels;
        }
        cache.insert(tool, b);
    }
    void customize(const QString& name, const Brush& b) {
        const auto tool = slot(name);
        const auto old = get(tool);
        if (b.strength != old.strength)
            settings.setValue(tool + "/strength", b.strength);
        if (b.whole != old.whole)
            settings.setValue(tool + "/whole", b.whole);
        if (b.heads != old.heads)
            settings.setValue(tool + "/heads", b.heads);
        if (b.dash != old.dash)
            settings.setValue(tool + "/dash", b.dash);
        if (b.rounding != old.rounding)
            settings.setValue(tool + "/rounding", b.rounding);
        if (b.fill != old.fill)
            settings.setValue(tool + "/fill", b.fill.name(QColor::HexArgb));
        cache.insert(tool, b);
    }
    void setShape(const QString& tool, bool filled, bool sharp) {
        auto b = get(tool);
        if (filled != b.filled)
            settings.setValue(tool + "/filled", b.filled = filled);
        if (sharp != b.sharp)
            settings.setValue(tool + "/sharp", b.sharp = sharp);
        cache.insert(tool, b);
    }
};

inline void draw(QPainter& p, QString id, QColor ink, QColor fg, qreal lift, qreal width = 4) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    if (id == "color") {
        p.setPen(QPen(QColor(255, 255, 255, 72), 1));
        p.setBrush(ink);
        p.drawEllipse(QPointF(), 11.5, 11.5);
    } else if (id == "size") {
        p.setBrush(fg);
        qreal r = qBound(1.5, width * .72, 10.);
        p.drawEllipse(QPointF(), r, r);
    } else {
        p.translate(0, -2 * lift);
        p.scale(1 + .08 * lift, 1 + .08 * lift);
        p.setPen(QPen(fg, 1.95, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        auto line = [&](int x, int y, int a, int b) { p.drawLine(x, y, a, b); };
        if (id == "record") {
            p.drawEllipse(QPointF(), 9, 9);
            p.setBrush(fg);
            p.drawEllipse(QPointF(), 3, 3);
        } else if (id == "screen" || id == "window") {
            p.drawRoundedRect(QRectF(-10, -8, 20, 14), 2, 2);
            if (id == "screen") {
                line(0, 6, 0, 9);
                line(-5, 9, 5, 9);
            } else
                line(-10, -4, 10, -4);
        } else if (id == "camera") {
            p.drawRoundedRect(QRectF(-10.5, -7, 14, 14), 2.5, 2.5);
            p.drawPolygon(QPolygonF{{3.5, -2}, {10.5, -6.5}, {10.5, 6.5}, {3.5, 2}});
        } else if (id == "shot") {
            QPainterPath camera;
            camera.moveTo(-8, -6);
            camera.lineTo(-5, -6);
            camera.lineTo(-3, -9);
            camera.lineTo(3, -9);
            camera.lineTo(5, -6);
            camera.lineTo(8, -6);
            camera.quadTo(10, -6, 10, -4);
            camera.lineTo(10, 6);
            camera.quadTo(10, 8, 8, 8);
            camera.lineTo(-8, 8);
            camera.quadTo(-10, 8, -10, 6);
            camera.lineTo(-10, -4);
            camera.quadTo(-10, -6, -8, -6);
            p.drawPath(camera);
            p.drawEllipse(QPointF(0, 1), 4, 4);
        } else if (id == "mic" || id == "muted") {
            p.drawRoundedRect(QRectF(-3.5, -10, 7, 13), 3.5, 3.5);
            p.drawArc(QRectF(-7, -7, 14, 14), 180 * 16, 180 * 16);
            line(0, 7, 0, 10);
            if (id == "muted")
                line(-9, -9, 9, 9);
        } else if (id == "region") {
            for (int i = 0; i < 4; i++) {
                line(-9, -4, -9, -9);
                line(-9, -9, -4, -9);
                p.rotate(90);
            }
        } else if (id == "pause") {
            line(-4, -7, -4, 7);
            line(4, -7, 4, 7);
        } else if (id == "resume") {
            QPainterPath path;
            path.moveTo(-5, -7);
            path.lineTo(7, 0);
            path.lineTo(-5, 7);
            path.closeSubpath();
            p.drawPath(path);
        } else if (id == "stop") {
            p.drawRoundedRect(QRectF(-7, -7, 14, 14), 2, 2);
        } else if (id == "next") {
            line(-2, -5, 3, 0);
            line(3, 0, -2, 5);
        } else if (id == "pen") {
            QPainterPath path;
            path.moveTo(-10, 10);
            path.lineTo(-8, 4);
            path.lineTo(5, -9);
            path.quadTo(6.5, -10.5, 8, -9);
            path.lineTo(9, -8);
            path.quadTo(10.5, -6.5, 9, -5);
            path.lineTo(-4, 8);
            path.closeSubpath();
            path.moveTo(2, -6);
            path.lineTo(6, -2);
            p.drawPath(path);
        } else if (id == "eraser") {
            QPainterPath path;
            path.moveTo(-4, 8);
            path.lineTo(-10, 2);
            path.quadTo(-11, 1, -10, 0);
            path.lineTo(0, -10);
            path.quadTo(1, -11, 2, -10);
            path.lineTo(9, -3);
            path.quadTo(10, -2, 9, -1);
            path.lineTo(0, 8);
            path.closeSubpath();
            path.moveTo(-5, -5);
            path.lineTo(4, 4);
            path.moveTo(0, 8);
            path.lineTo(10, 8);
            p.drawPath(path);
        } else if (id == "picker") {
            line(-6, -3, 3, 6);
            QPainterPath dropper;
            dropper.moveTo(-4, -1);
            dropper.lineTo(-10, 5);
            dropper.lineTo(-10, 10);
            dropper.lineTo(-5, 10);
            dropper.lineTo(1, 4);
            dropper.moveTo(-3, 0);
            dropper.lineTo(6, -9);
            dropper.cubicTo(9, -12, 12, -9, 9, -6);
            dropper.lineTo(0, 3);
            p.drawPath(dropper);
        } else if (id == "search") {
            p.drawEllipse(QPointF(-2, -2), 7.35, 7.35);
            line(4, 4, 10, 10);
        } else if (id == "highlight") {
            p.drawPolygon(QPolygonF{{-8, 0}, {2, -10}, {10, -2}, {3.5, 4.5}, {-2, 4.5}});
            p.drawPolyline(QPolygonF{{-8, 0}, {-10, 5}, {-4, 5}, {-2, 4.5}});
            line(-1, -7, 7, 1);
            p.setPen(QPen(ink.isValid() ? ink : pigments[5], 3, Qt::SolidLine, Qt::RoundCap));
            line(-9, 10, 9, 10);
        } else if (id == "select" || id == "move") {
            p.drawPolygon(QPolygonF{{-8, -10}, {8, 2}, {1, 2}, {-3, 10}});
        } else if (id == "triangle") {
            p.drawPolygon(QPolygonF{{0,-10},{10,8},{-10,8}});
        } else if (id == "diamond") {
            p.drawPolygon(QPolygonF{{0,-10},{10,0},{0,10},{-10,0}});
        } else if (id == "rect") {
            p.drawRoundedRect(QRectF(-10, -8, 20, 16), 3, 3);
        } else if (id == "arrow" || id == "lines" || id == "start" || id == "both") {
            line(-8, 8, 8, -8);
            if (id != "start") {
                line(-3, -8, 8, -8);
                line(8, -8, 8, 3);
            }
            if (id == "start" || id == "both") {
                line(-8, -3, -8, 8);
                line(-8, 8, 3, 8);
            }
        } else if (id == "solid") {
            line(-10, 0, 10, 0);
        } else if (id == "dash") {
            line(-10, 0, -6, 0);
            line(-2, 0, 2, 0);
            line(6, 0, 10, 0);
        } else if (id == "dot") {
            for (int x = -10; x <= 10; x += 5)
                p.drawPoint(x, 0);
        } else if (id == "redact") {
            p.drawRoundedRect(QRectF(-10, -6, 20, 12), 2, 2);
            p.setPen(QPen(fg, 4, Qt::SolidLine, Qt::RoundCap));
            line(-6, 0, 6, 0);
        } else if (id == "crop") {
            line(-6, -10, -6, 6);
            line(-6, 6, 10, 6);
            line(-10, -6, 6, -6);
            line(6, -6, 6, 10);
        } else if (id == "text") {
            line(-8, -8, 8, -8);
            line(0, -8, 0, 9);
            line(-4, 9, 4, 9);
        } else if (id == "shapes") {
            p.drawEllipse(QPointF(-4, -4), 6, 6);
            p.drawRoundedRect(QRectF(-1, -1, 11, 11), 1.5, 1.5);
        } else if (id == "blur" || id == "covers") {
            QPainterPath drop;
            drop.moveTo(0, -10);
            drop.cubicTo(-3, -5, -7, -1, -7, 3);
            drop.cubicTo(-7, 12.3, 7, 12.3, 7, 3);
            drop.cubicTo(7, -1, 3, -5, 0, -10);
            drop.moveTo(-3, 3);
            drop.quadTo(-3, 6, 0, 6);
            p.drawPath(drop);
        } else if (id == "pixelate") {
            p.drawRect(QRectF(-9, -9, 18, 18));
            for (int n : {-3, 3}) {
                line(n, -9, n, 9);
                line(-9, n, 9, n);
            }
        } else if (id == "line") {
            line(-9, 9, 9, -9);
        } else if (id == "ellipse") {
            p.drawEllipse(QPointF(), 10, 7);
        } else if (id == "undo" || id == "redo") {
            if (id == "redo")
                p.scale(-1, 1);
            QPainterPath path;
            path.moveTo(-3, -9);
            path.lineTo(-9, -3);
            path.lineTo(-3, 3);
            path.moveTo(-8, -3);
            path.lineTo(3, -3);
            path.cubicTo(11, -3, 11, 8, 3, 8);
            path.lineTo(0, 8);
            p.drawPath(path);
        } else if (id == "read" || id == "ocr") {
            for (int x : {-1, 1})
                for (int y : {-1, 1}) {
                    line(10 * x, 5 * y, 10 * x, 9 * y);
                    line(10 * x, 9 * y, 6 * x, 9 * y);
                }
            line(-5, -3, 5, -3);
            line(-5, 1, 5, 1);
            line(-5, 5, 1, 5);
        } else if (id == "copyText") {
            p.drawRoundedRect(QRectF(-8, -8, 16, 18), 2, 2);
            p.setBrush(QColor("#111820"));
            p.drawRoundedRect(QRectF(-4, -10, 8, 4), 1.5, 1.5);
            line(-4, -1, 4, -1);
            line(-4, 4, 1, 4);
        } else if (id == "copy") {
            p.drawRoundedRect(QRectF(-4, -4, 13, 14), 2, 2);
            QPainterPath edge;
            edge.moveTo(-8, 4);
            edge.lineTo(-9, 4);
            edge.lineTo(-9, -8);
            edge.quadTo(-9, -10, -7, -10);
            edge.lineTo(2, -10);
            p.drawPath(edge);
        } else if (id == "translate") {
            line(-10, -6, 2, -6);
            line(-4, -9, -4, -6);
            QPainterPath a;
            a.moveTo(0, -6);
            a.quadTo(-2, 3, -10, 6);
            a.moveTo(-8, -3);
            a.quadTo(-6, 1, -2, 3);
            p.drawPath(a);
            line(0, 9, 5, -2);
            line(5, -2, 10, 9);
            line(2, 5, 8, 5);
        } else if (id == "qr") {
            line(-4, 4, 8, -8);
            line(-1, -8, 8, -8);
            line(8, -8, 8, 1);
            QPainterPath u;
            u.moveTo(-5, -8);
            u.lineTo(-8, -8);
            u.quadTo(-10, -8, -10, -6);
            u.lineTo(-10, 7);
            u.quadTo(-10, 9, -8, 9);
            u.lineTo(6, 9);
            u.quadTo(8, 9, 8, 7);
            u.lineTo(8, 5);
            p.drawPath(u);
        } else if (id == "previous") {
            line(-9, 0, 9, 0);
            line(-9, 0, -2, -7);
            line(-9, 0, -2, 7);
        } else if (id == "cancel") {
            line(-6, -6, 6, 6);
            line(-6, 6, 6, -6);
        } else if (id == "fill") {
            p.drawRoundedRect(QRectF(-8, -8, 16, 16), 2, 2);
            line(-7, 1, 1, -7);
            line(-7, 7, 7, -7);
            line(-1, 7, 7, -1);
        } else if (id == "round") {
            QPainterPath corner;
            corner.moveTo(-8, 8);
            corner.lineTo(-8, 1);
            corner.quadTo(-8, -8, 1, -8);
            corner.lineTo(8, -8);
            p.drawPath(corner);
        } else if (id == "sharp") {
            line(-8, 8, -8, -8);
            line(-8, -8, 8, -8);
        } else if (id == "front" || id == "behind") {
            if (id == "behind")
                p.scale(1, -1);
            line(-8, -8, 8, -8);
            line(0, 8, 0, -3);
            line(-5, 2, 0, -3);
            line(0, -3, 5, 2);
        } else if (id == "duplicate") {
            p.drawRect(QRectF(-3, -3, 11, 11));
            p.drawPolyline(QPolygonF{{-7, 3}, {-8, 3}, {-8, -8}, {3, -8}, {3, -7}});
            line(3, 0, 3, 5);
            p.drawLine(QPointF(.5, 2.5), QPointF(5.5, 2.5));
        } else if (id == "trash") {
            line(-9, -6, 9, -6);
            p.drawPolyline(QPolygonF{{-6, -6}, {-5, 9}, {5, 9}, {6, -6}});
            p.drawPolyline(QPolygonF{{-3, -6}, {-3, -9}, {3, -9}, {3, -6}});
            line(-2, -2, -2, 5);
            line(2, -2, 2, 5);
        } else if (id == "save") {
            p.setPen(QPen(fg, 2.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            line(-8, 0, -2, 6);
            line(-2, 6, 8, -5);
        }
    }
    p.restore();
}
} // namespace Implements
