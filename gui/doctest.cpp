#include "board.h"
#include "stroke.h"
#include <QGuiApplication>
#include <QPainter>
#include <QTemporaryDir>
#include <QtMath>
#include <cmath>
#include <iostream>
#define CHECK(x)                                                                                       \
    do {                                                                                               \
        if (!(x)) {                                                                                    \
            std::cerr << "failed line " << __LINE__ << " : " << #x << "\n";                            \
            return 1;                                                                                  \
        }                                                                                              \
    } while (false)

namespace {
const QImage& canvas() {
    static const QImage image = [] {
        QImage white(230, 160, QImage::Format_RGB32);
        white.fill(Qt::white);
        return white;
    }();
    return image;
}
bool near(qreal a, qreal b, qreal by = .01) {
    return std::abs(a - b) <= by;
}
bool near(QPointF a, QPointF b, qreal by = .01) {
    return near(a.x(), b.x(), by) && near(a.y(), b.y(), by);
}

int brushSamples() {
    Document doc;
    Board board(doc);
    for (const QString tool : {"highlight", "pen", "line", "arrow", "rect", "ellipse", "diamond",
                               "triangle", "eraser", "blur", "pixelate", "redact"}) {
        board.use(tool);
        if (tool == "arrow")
            board.setHeads("both");
        const auto style = board.style();
        for (qreal dpr : {1., 1.25, 1.5, 2.}) {
            QImage image(QSize(198, 96) * dpr, QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(dpr);
            const int margin = qFloor(6 * dpr);
            qreal previous = 0;
            for (int size = style.minimum; size <= style.maximum; ++size) {
                board.setSize(size);
                image.fill(Qt::transparent);
                {
                    QPainter p(&image);
                    board.sample(p, {0, 0, 198, 96});
                }
                int count = 0;
                for (int y = 0; y < image.height(); ++y) {
                    auto row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
                    for (int x = 0; x < image.width(); ++x) {
                        if (!qAlpha(row[x]))
                            continue;
                        if (x < margin || x >= image.width() - margin ||
                            y < margin || y >= image.height() - margin) {
                            std::cerr << tool.toStdString() << " " << size << "px at " << dpr
                                      << "x reaches the preview edge: " << x << "," << y << "\n";
                            return 1;
                        }
                        ++count;
                    }
                }
                CHECK(count > 0);
                if (tool == "eraser" || Implements::covers(tool)) {
                    int alpha = 0;
                    for (int y = 0; y < image.height(); ++y)
                        alpha += qAlpha(image.pixel(image.width() / 2, y));
                    const qreal thickness = alpha / (255 * dpr);
                    CHECK(thickness >= previous);
                    if (size == 40 || size == style.maximum)
                        CHECK(near(thickness, qMin(size, 84), 1.));
                    previous = thickness;
                }
                if (tool == "rect" || tool == "ellipse")
                    CHECK(!qAlpha(image.pixel(image.width() / 2, image.height() / 2)));
            }
        }
    }
    return 0;
}

int pictures() {
    Document doc;
    const auto& img = canvas();
    doc.reset(img);
    CHECK(!doc.canUndo() && !doc.canRedo());
    CHECK(doc.apply({"redact", {{9, 16}, {80, 16}}, Qt::red, 14, {}}));
    CHECK(doc.image().pixelColor(24, 16) == Qt::black && doc.image().pixelColor(24, 30) == Qt::white);
    CHECK(doc.undo() && doc.image() == img);
    CHECK(doc.redo() && doc.image().pixelColor(24, 16) == Qt::black);
    CHECK(doc.apply({"crop", {{0, 0}, {100, 70}}, Qt::red, 1, {}}));
    CHECK(doc.image().size() == QSize(100, 70));
    CHECK(doc.apply({"rotate", {{0, 0}}, Qt::red, 1, {}}));
    CHECK(doc.image().size() == QSize(70, 100));
    CHECK(doc.undo() && doc.undo());
    CHECK(doc.apply({"flip", {{0, 0}}, Qt::red, 1, {}}) && !doc.canRedo());
    CHECK(!doc.apply({"crop", {{250, 250}, {300, 260}}, Qt::red, 1, {}}));
    CHECK(!doc.apply({"crop", {{0, 0}, {230, 160}}, Qt::red, 1, {}}));
    CHECK(doc.undo() && doc.undo() && doc.image() == img);
    for (QString tool : {"rect", "text", "pen", "ellipse", "line", "arrow", "highlight", "redact"}) {
        CHECK(doc.apply({tool, {{2, 2}, {100, 75}}, Qt::red, 12, "Lunar"}));
        CHECK(doc.image() != img && doc.base() == img);
        CHECK(doc.undo() && doc.image() == img);
    }
    CHECK(doc.apply({"resize", {{115, 80}}, Qt::red, 1, {}}));
    CHECK(doc.image().size() == QSize(115, 80));
    CHECK(doc.undo() && doc.image() == img);
    CHECK(doc.apply({"flop", {{0, 0}}, Qt::red, 1, {}}) && doc.undo() && doc.image() == img);
    {
        Edit tilted{"crop", {{0, 0}, {230, 160}}, Qt::red, 1, {}};
        tilted.angle = 5;
        CHECK(doc.apply({"rect", {{40, 40}, {180, 110}}, Qt::blue, 6, {}}) && doc.apply(tilted));
        const qreal scale = Edit::cover({230, 160}, 5);
        CHECK(near(doc.area().width(), 230 / scale, 1) && near(doc.area().height(), 160 / scale, 1));
        CHECK(near(doc.marks().first().angle, 5));
        CHECK(near(doc.marks().first().box().center(), QRectF(doc.area()).center() - QPointF(5, 5), 3));
        for (QPoint corner : {QPoint(0, 0), QPoint(doc.area().right(), 0), doc.area().bottomRight()})
            CHECK(doc.base().pixelColor(corner) == Qt::white);
        CHECK(doc.undo() && doc.undo() && doc.image() == img);
        tilted.angle = 60;
        CHECK(!doc.apply(tilted));
    }
    CHECK(!doc.apply({"resize", {{230, 160}}, Qt::red, 1, {}}));
    CHECK(!doc.apply({"resize", {{64000, 64000}}, Qt::red, 1, {}}));
    CHECK(!doc.apply({"resize", {{0, 80}}, Qt::red, 1, {}}));
    CHECK(!doc.apply({"invalid", {{0, 30}}, Qt::red, 1, {}}));
    CHECK(!doc.apply({"line", {{0, qQNaN()}, {4, 4}}, Qt::red, 1, {}}));
    CHECK(doc.image() == img && !doc.canUndo() && !doc.dirty());
    CHECK(doc.apply({"rotate", {{0, 0}}, Qt::red, 1, {}}) && doc.dirty());
    doc.markExported();
    CHECK(doc.canUndo() && !doc.dirty());
    CHECK(doc.undo() && !doc.dirty() && doc.redo() && !doc.dirty());
    CHECK(doc.undo() && doc.apply({"flip", {{0, 0}}, Qt::red, 1, {}}));
    CHECK(doc.dirty() && !doc.canRedo());

    for (QString tool : {"rect", "line", "text", "pen"}) {
        doc.reset(img);
        CHECK(doc.apply({tool, {{40, 30}, {90, 70}}, Qt::red, 12, "Lunar"}));
        const auto before = doc.marks();
        const auto shape = before[0].bounds();
        for (QString turn : {"rotate", "rotate", "rotate", "rotate"})
            CHECK(doc.apply({turn, {{0, 0}}, Qt::red, 1, {}}));
        CHECK(near(doc.marks()[0].bounds().topLeft(), shape.topLeft(), .5));
        CHECK(near(doc.marks()[0].bounds().bottomRight(), shape.bottomRight(), .5));
        CHECK(doc.apply({"crop", {{20, 10}, {200, 120}}, Qt::red, 1, {}}));
        CHECK(near(doc.marks()[0].bounds().topLeft(), shape.topLeft() - QPointF(20, 10), .5));
        CHECK(doc.apply({"resize", {{360, 220}}, Qt::red, 1, {}}));
        CHECK(near(doc.marks()[0].width, 24, .1));
        for (int i = 0; i < 6; ++i)
            CHECK(doc.undo());
        CHECK(doc.marks() == before && doc.base() == img);
    }
    doc.reset(img);
    const QRect frame(30, 40, 150, 100);
    CHECK(doc.frame().isNull() && !doc.setFrame({}));
    CHECK(doc.setFrame(frame) && !doc.setFrame(frame));
    CHECK(doc.apply({"line", {{40, 50}, {90, 70}}, Qt::red, 3, {}}));
    CHECK(doc.frame() == frame && doc.marks().size() == 1);
    CHECK(doc.undo() && doc.frame() == frame && doc.marks().isEmpty());
    CHECK(doc.undo() && doc.frame().isNull() && doc.base() == img);
    CHECK(doc.redo() && doc.redo() && doc.frame() == frame && doc.marks().size() == 1);
    doc.reset(img);
    CHECK(doc.apply({"text", {{24, 10}}, Qt::black, 20, "Lunar"}));
    const auto label = doc.marks()[0].bounds().size();
    CHECK(doc.apply({"rotate", {{0, 0}}, Qt::black, 1, {}}));
    CHECK(near(doc.marks()[0].bounds().width(), label.height()));
    CHECK(near(doc.marks()[0].bounds().height(), label.width()));
    return 0;
}

int strokes() {
    QPolygonF samples;
    const auto wave = [](qreal x) { return 80 + 30 * std::sin(x / 24); };
    for (int i = 0; i <= 800; ++i) {
        const QPointF at(std::round(10 + i * .25), std::round(wave(10 + i * .25)));
        if (samples.isEmpty() || samples.last() != at)
            samples << at;
    }
    const auto centre = Stroke::settle(samples, 1);
    const auto path = Stroke::curve(centre);
    CHECK(centre.first() == samples.first() && centre.last() == samples.last());
    qreal turning = 0, before = path.angleAtPercent(0);
    for (int i = 1; i <= 200; ++i) {
        const auto at = path.pointAtPercent(i / 200.);
        CHECK(std::abs(at.y() - wave(at.x())) < 1.2);
        const qreal angle = path.angleAtPercent(i / 200.);
        turning += std::abs(std::remainder(angle - before, 360.));
        before = angle;
    }
    CHECK(turning < 420);

    const QPolygonF corner{{10, 10}, {120, 10}, {120, 140}};
    const auto bend = Stroke::curve(Stroke::settle(corner, 1));
    qreal miss = 1000;
    for (int i = 0; i <= 200; ++i)
        miss = std::min(miss, QLineF(bend.pointAtPercent(i / 200.), corner[1]).length());
    CHECK(miss < 2.5);

    Document doc;
    doc.reset(canvas());
    const QColor yellow(255, 231, 118, 126);
    CHECK(doc.apply({"highlight", {{20, 80}, {120, 80}, {120, 30}, {60, 30}, {60, 140}}, yellow, 16, {}}));
    CHECK(doc.image().pixelColor(60, 80) == doc.image().pixelColor(30, 80));
    CHECK(doc.image().pixelColor(30, 80) != Qt::white);
    return 0;
}

int filters() {
    QImage noise(200, 160, QImage::Format_RGB32);
    for (int y = 0; y < noise.height(); ++y)
        for (int x = 0; x < noise.width(); ++x)
            noise.setPixel(x, y, (x / 3 + y / 3) % 2 ? 0xffffffff : 0xff000000);
    for (QString tool : {"blur", "pixelate"}) {
        Document doc;
        doc.reset(noise);
        Edit stroke{tool, {{70, 50}, {70, 90}}, Qt::black, 60, {}};
        stroke.strength = 50;
        CHECK(doc.apply(stroke));
        const auto done = doc.image();
        const auto inside = doc.marks().first().painted();
        for (int y = 0; y < noise.height(); ++y)
            for (int x = 0; x < noise.width(); ++x) {
                const int value = qGray(done.pixel(x, y));
                const QRectF around(x - 1, y - 1, 3, 3);
                if (inside.contains(around))
                    CHECK(value > 50 && value < 205);
                else if (!inside.intersects(around))
                    CHECK(done.pixel(x, y) == noise.pixel(x, y));
            }
        auto marks = doc.marks();
        marks[0].points.translate(60, 0);
        CHECK(doc.commit(marks));
        CHECK(doc.image().pixel(45, 45) == noise.pixel(45, 45));
        CHECK(doc.image().pixel(130, 70) != noise.pixel(130, 70));
        Edit red{"rect", {{80, 20}, {180, 120}}, Qt::red, 4, {}};
        red.filled = true;
        red.id = doc.mint();
        CHECK(doc.commit(QList{red} + marks));
        const auto mixed = doc.image().pixelColor(130, 70);
        CHECK(mixed.red() > 220 && mixed.green() < 60);
        CHECK(doc.commit(marks + QList{red}) && doc.image().pixelColor(130, 70) == Qt::red);
        CHECK(doc.undo() && doc.undo() && doc.undo() && doc.image() == done);
        const auto before = doc.image().pixel(70, 70);
        marks = doc.marks();
        marks[0].points << QPointF(120, 120);
        CHECK(doc.commit(marks) && doc.image().pixel(70, 70) == before);
    }
    return 0;
}

int grades() {
    QImage ramp(256, 64, QImage::Format_RGB32);
    for (int y = 0; y < ramp.height(); ++y)
        for (int x = 0; x < ramp.width(); ++x)
            ramp.setPixel(x, y, y < 32 ? qRgb(x, x, x) : qRgb(x, 128, 255 - x));
    Document doc;
    doc.reset(ramp);
    const auto with = [&](const QString& name, const QVariant& value) {
        Grade grade;
        grade.set(name, value);
        return grade.apply(ramp);
    };
    const auto grey = [](const QImage& image, int x) { return qGray(image.pixel(x, 8)); };
    CHECK(Grade{}.neutral() && Grade{}.apply(ramp) == ramp);
    CHECK(grey(with("exposure", 60), 100) > 120 && grey(with("exposure", -60), 100) < 80);
    CHECK(grey(with("contrast", 60), 60) < 55 && grey(with("contrast", 60), 200) > 205);
    CHECK(grey(with("shadows", 80), 40) > 60 && std::abs(grey(with("shadows", 80), 230) - 230) < 4);
    CHECK(grey(with("highlights", -80), 220) < 200 && std::abs(grey(with("highlights", -80), 20) - 20) < 4);
    CHECK(QColor(with("saturation", -100).pixel(20, 50)).saturation() < 3);
    CHECK(qRed(with("warmth", 80).pixel(128, 8)) > qBlue(with("warmth", 80).pixel(128, 8)) + 20);
    CHECK(qGreen(with("tint", 80).pixel(128, 8)) < qRed(with("tint", 80).pixel(128, 8)) - 10);
    CHECK(qGray(with("vignette", 90).pixel(250, 8)) < 180 && grey(with("vignette", 90), 128) > 120);
    for (const auto& dial : Grade::dials)
        for (int value : {-100, 100})
            for (int x = 1; x < 256 && dial != "vignette"; ++x)
                CHECK(grey(with(dial, value), x) >= grey(with(dial, value), x - 1) - 1);
    for (const auto& filter : Grade::filters)
        CHECK(with("filter", filter) != ramp);
    Grade grade;
    CHECK(!grade.set("filter", "unknown") && !grade.set("unknown", 4));

    grade.set("exposure", 40);
    CHECK(doc.setGrade(grade, "exposure"));
    grade.set("exposure", 50);
    CHECK(doc.setGrade(grade, "exposure") && !doc.setGrade(grade));
    CHECK(doc.base() == ramp && doc.image() == grade.apply(ramp));
    CHECK(doc.apply({"crop", {{0, 0}, {128, 64}}, Qt::red, 1, {}}) && doc.grade() == grade);
    CHECK(doc.image() == grade.apply(ramp.copy(0, 0, 128, 64)));
    CHECK(doc.undo() && doc.undo() && doc.image() == ramp && !doc.canUndo());
    CHECK(doc.redo() && doc.image() == grade.apply(ramp));

    QImage dim(120, 80, QImage::Format_RGB32);
    for (int y = 0; y < dim.height(); ++y)
        for (int x = 0; x < dim.width(); ++x)
            dim.setPixel(x, y, qRgb(20 + x / 3, 24 + y / 4, 30));
    const auto better = Grade::suggest(dim);
    CHECK(better.values[Grade::Exposure] > 10 && !better.neutral());
    CHECK(Grade::suggest({}).neutral());

    QImage clear(20, 20, QImage::Format_ARGB32_Premultiplied);
    clear.fill(Qt::transparent);
    CHECK(grade.apply(clear) == clear);
    return 0;
}

struct Hand {
    Document doc;
    Board board{doc};
    qreal zoom;
    explicit Hand(qreal scale) : zoom(scale) {
        QImage picture(600, 400, QImage::Format_RGB32);
        picture.fill(Qt::white);
        doc.reset(picture);
        board.look(zoom, QRectF(-100, -100, 800, 600));
        for (QString tool : {"pen", "rect", "line", "arrow", "ellipse"})
            brush(tool, 4);
        brush("eraser", 4);
    }
    void brush(const QString& tool, qreal width) {
        Implements::Brushes brushes;
        brushes.set(tool, Qt::red, qRound(width * zoom));
    }
    void drag(QPointF a, QPointF b, Qt::KeyboardModifiers keys = {}) {
        board.press(a, keys, false);
        for (int i = 1; i <= 8; ++i)
            board.drag(a + (b - a) * i / 8, keys);
        board.release(b, keys);
    }
    void click(QPointF a, Qt::KeyboardModifiers keys = {}) {
        board.press(a, keys, false);
        board.release(a, keys);
    }
    void put(const QString& tool, QPointF a, QPointF b) {
        board.use(tool);
        drag(a, b);
    }
    const Edit& last() const {
        return doc.marks().last();
    }
};

int hand(qreal zoom) {
    const qreal thick = qRound(4 * zoom) / zoom, pad = thick / 2 + 4 / zoom;
    {
        Hand h(zoom);
        h.put("rect", {100, 100}, {200, 180});
        CHECK(h.doc.marks().size() == 1 && h.board.tool() == "select" && h.board.fresh());
        CHECK(h.last().box() == QRectF(100, 100, 100, 80));
        h.drag({100, 130}, {120, 140});
        CHECK(h.last().box() == QRectF(120, 110, 100, 80));
        h.drag({170, 150}, {150, 140});
        CHECK(h.last().box() == QRectF(100, 100, 100, 80));
        struct Pull {
            QPointF at, by;
            QRectF result;
        };
        const QList<Pull> pulls{
            {{200 + pad, 180 + pad}, {20, 30}, {100, 100, 120, 110}},
            {{100 - pad, 100 - pad}, {-20, -30}, {80, 70, 120, 110}},
            {{200 + pad, 100 - pad}, {20, -30}, {100, 70, 120, 110}},
            {{100 - pad, 180 + pad}, {-20, 30}, {80, 100, 120, 110}},
            {{200 + pad, 140}, {20, 9}, {100, 100, 120, 80}},
            {{100 - pad, 140}, {-20, 9}, {80, 100, 120, 80}},
            {{150, 100 - pad}, {9, -30}, {100, 70, 100, 110}},
            {{150, 180 + pad}, {9, 30}, {100, 100, 100, 110}},
            {{200 + pad, 180 + pad}, {-150, -120}, {50, 60, 50, 40}},
        };
        for (const auto& pull : pulls) {
            h.drag(pull.at, pull.at + pull.by);
            CHECK(near(h.last().box().topLeft(), pull.result.topLeft()));
            CHECK(near(h.last().box().bottomRight(), pull.result.bottomRight()));
            CHECK(h.doc.undo());
            h.board.sync();
            CHECK(h.board.count() == 1);
        }
        h.drag({200 + pad, 180 + pad}, {300 + pad, 190 + pad}, Qt::ShiftModifier);
        CHECK(near(h.last().box().width() / h.last().box().height(), 1.25));
        CHECK(h.doc.undo());
        h.board.sync();
        h.drag({200 + pad, 180 + pad}, {210 + pad, 190 + pad}, Qt::AltModifier);
        CHECK(near(h.last().box().topLeft(), {90, 90}) && near(h.last().box().bottomRight(), {210, 190}));
        CHECK(h.doc.undo());
        h.board.sync();
        const QPointF turn(150, 100 - pad - 20 / zoom);
        h.drag(turn, {150 + 200, 140});
        CHECK(near(h.last().angle, 90, .5));
        CHECK(h.doc.undo());
        h.board.sync();
        h.drag(turn, {150 + 100, 40}, Qt::ShiftModifier);
        CHECK(near(h.last().angle, 45));
        const auto spin = h.last().spin();
        const auto far = spin.map(QPointF(100, 100));
        const auto corner = spin.map(QPointF(200 + pad, 180 + pad));
        h.drag(corner, corner + QPointF(0, 40));
        CHECK(near(h.last().spin().map(h.last().box().topLeft()), far));
        CHECK(near(h.last().angle, 45) && h.last().box().width() > 120);
        for (int left = 0; h.doc.canUndo(); ++left)
            CHECK(h.doc.undo() && left < 8);
        CHECK(h.doc.marks().isEmpty());
    }
    {
        Hand h(zoom);
        h.put("arrow", {100, 300}, {300, 300});
        h.drag({300, 300}, {300, 200});
        CHECK(h.last().points == QPolygonF({QPointF(100, 300), QPointF(300, 200)}));
        h.drag({200, 250}, {200, 200});
        CHECK(h.last().points.size() == 3 && near(h.last().points[1], {200, 200}));
        CHECK(h.last().distance({200, 200}) == 0);
        h.drag({200, 200}, {200, 250.5});
        CHECK(h.last().points.size() == 2);
        h.drag({300, 200}, {310, 295}, Qt::ShiftModifier);
        CHECK(near(h.last().points[1].y(), 300));
    }
    {
        Hand h(zoom);
        h.put("rect", {50, 50}, {100, 100});
        h.put("ellipse", {150, 50}, {200, 100});
        h.put("line", {250, 50}, {300, 100});
        h.board.deselect();
        h.click({50, 75});
        CHECK(h.board.count() == 1 && !h.board.fresh());
        h.click({150, 75}, Qt::ShiftModifier);
        CHECK(h.board.count() == 2);
        h.click({150, 75}, Qt::ShiftModifier);
        CHECK(h.board.count() == 1);
        h.click({75, 200});
        CHECK(h.board.count() == 0);
        h.drag({30, 30}, {230, 130});
        CHECK(h.board.count() == 2);
        h.drag({240, 30}, {320, 130}, Qt::ShiftModifier);
        CHECK(h.board.count() == 3);
        h.drag({150, 75}, {160, 95});
        CHECK(h.doc.marks()[0].box().topLeft() == QPointF(60, 70));
        CHECK(h.doc.marks()[2].points[0] == QPointF(260, 70));
        h.drag({160, 95}, {160, 195}, Qt::AltModifier);
        CHECK(h.doc.marks().size() == 6 && h.board.count() == 3);
        CHECK(h.doc.marks()[0].box().topLeft() == QPointF(60, 70));
        CHECK(h.doc.marks()[3].box().topLeft() == QPointF(60, 170));
        CHECK(h.board.key(Qt::Key_Delete, {}) && h.doc.marks().size() == 3);
        CHECK(h.board.key(Qt::Key_A, Qt::ControlModifier) && h.board.count() == 3);
        CHECK(h.board.key(Qt::Key_Right, {}) && h.board.key(Qt::Key_Right, Qt::ShiftModifier));
        CHECK(h.doc.marks()[0].box().topLeft() == QPointF(71, 70));
        CHECK(h.doc.undo() && h.doc.marks()[0].box().topLeft() == QPointF(60, 70));
        h.board.sync();
        const auto data = h.board.pack();
        CHECK(h.board.unpack(data, {}) && h.doc.marks().size() == 6 && h.board.count() == 3);
        CHECK(h.board.unpack(data, QPointF(300, 200)) && h.doc.marks().size() == 9);
        CHECK(!h.board.unpack("not marks", {}) && h.doc.marks().size() == 9);
        const int id = h.doc.marks()[0].id;
        h.board.deselect();
        h.click({60, 90});
        CHECK(h.board.count() == 1);
        CHECK(h.board.key(Qt::Key_BracketRight, Qt::ControlModifier) && h.doc.marks()[1].id == id);
        h.board.raise(INT_MAX);
        CHECK(h.last().id == id);
        h.board.raise(INT_MIN);
        CHECK(h.doc.marks()[0].id == id);
        h.board.setInk(QColor(1, 2, 3, 40));
        h.board.setFilled(true);
        h.board.setSharp(true);
        for (int size = 5; size < 12; ++size)
            h.board.setSize(size);
        const auto& mark = h.doc.marks()[0];
        CHECK(mark.color == QColor(1, 2, 3, 40) && mark.filled && mark.sharp);
        CHECK(near(mark.width, 11 / zoom));
        CHECK(h.doc.undo() && near(h.doc.marks()[0].width, thick) && h.doc.marks()[0].filled);
        h.board.sync();
        h.put("rect", {400, 300}, {450, 350});
        CHECK(h.last().color == QColor(1, 2, 3, 40) && h.last().filled && h.last().sharp);
        CHECK(near(h.last().width, 11 / zoom));
    }
    {
        Hand h(zoom);
        h.put("pen", {50, 50}, {250, 60});
        CHECK(h.board.tool() == "pen" && h.board.count() == 0);
        h.put("rect", {50, 100}, {250, 150});
        h.put("line", {50, 200}, {250, 200});
        h.board.use("eraser");
        h.board.press({100, 30}, {}, false);
        h.board.drag({100, 120}, {});
        CHECK(h.doc.marks().size() == 3);
        h.board.release({100, 120}, {});
        CHECK(h.doc.marks().size() == 3 && h.board.tool() == "eraser");
        CHECK(h.doc.image().pixelColor(100, 53) == Qt::white && h.doc.image().pixelColor(100, 100) == Qt::white);
        CHECK(h.doc.image().pixelColor(200, 57) != Qt::white && h.doc.image().pixelColor(200, 100) != Qt::white);
        CHECK(h.doc.undo() && h.doc.image().pixelColor(100, 53) != Qt::white);
        h.board.sync();
        h.drag({100, 30}, {100, 120}, Qt::ShiftModifier);
        CHECK(h.doc.marks().size() == 1 && h.last().tool == "line");
        CHECK(h.doc.undo() && h.doc.marks().size() == 3);
        h.board.sync();
        h.board.press({100, 30}, {}, false);
        h.board.drag({100, 120}, {});
        h.board.cancel();
        CHECK(h.doc.marks().size() == 3);
        h.board.use("pen");
        h.click({400, 300});
        CHECK(h.doc.marks().size() == 4 && h.doc.image().pixelColor(400, 300) == Qt::red);
        h.board.use("rect");
        h.click({450, 300});
        CHECK(h.doc.marks().size() == 4 && h.board.tool() == "rect");
        h.put("rect", {-80, -80}, {-20, -20});
        CHECK(h.doc.marks().size() == 4);
    }
    {
        Hand h(zoom);
        h.board.use("triangle");
        h.board.setDash("dot");
        h.board.setFill(Qt::blue);
        h.board.setVariant("diamond");
        h.drag({50, 50}, {350, 250});
        CHECK(h.last().tool == "diamond" && h.last().dash == "dot");
        CHECK(h.last().filled && h.doc.image().pixelColor(200, 150) == Qt::blue);
        CHECK(h.doc.image().pixelColor(60, 60) == Qt::white);
        h.board.setVariant("triangle");
        CHECK(h.last().tool == "triangle" && h.last().fill == Qt::blue && h.last().filled);
        h.board.use("eraser");
        h.drag({200, 120}, {200, 170});
        CHECK(h.doc.image().pixelColor(200, 150) == Qt::white);
        CHECK(h.doc.image().pixelColor(220, 150) == Qt::blue);
        h.board.selectAll();
        const auto data = h.board.pack();
        CHECK(h.board.unpack(data, QPointF(400, 150)));
        CHECK(h.doc.image().pixelColor(400, 150) == Qt::white);
        CHECK(h.doc.image().pixelColor(420, 150) == Qt::blue);
        CHECK(h.doc.apply({"crop", {{100, 50}, {500, 350}}, Qt::black, 1, {}}));
        CHECK(h.doc.image().pixelColor(100, 100) == Qt::white);
        CHECK(h.doc.image().pixelColor(120, 100) == Qt::blue);
    }
    {
        Hand h(zoom);
        h.board.use("line");
        h.board.setInk(Qt::green);
        h.board.setDash("dash");
        h.board.setHeads("both");
        h.drag({20, 100}, {300, 100});
        CHECK(h.last().tool == "arrow" && h.last().heads == "both");
        CHECK(h.last().color == Qt::green && h.last().dash == "dash");
        CHECK(!h.last().arrows().isEmpty());
        h.board.setHeads("none");
        CHECK(h.last().tool == "line" && h.last().arrows().isEmpty());
    }
    {
        Hand h(zoom);
        h.board.use("blur");
        h.board.setSize(30);
        h.board.setStrength(70);
        h.board.setVariant("pixelate");
        CHECK(h.board.tool() == "pixelate" && h.board.style().size == 30 && h.board.style().strength == 70);
        h.drag({100, 100}, {300, 100});
        CHECK(h.last().tool == "pixelate" && h.last().strength == 70 && near(h.last().width, 30 / zoom));
        CHECK(h.board.tool() == "pixelate" && !h.board.count());
        h.board.setVariant("redact");
        h.drag({100, 200}, {300, 200});
        CHECK(h.last().tool == "redact" && h.doc.image().pixelColor(200, 200) == Qt::black);
        CHECK(h.doc.image().pixelColor(200, 200 + qCeil(17 / zoom)) == Qt::white);
        h.board.use("select");
        h.click({200, 200});
        CHECK(h.board.count() == 1 && !h.board.style().strong);
        h.board.setVariant("blur");
        CHECK(h.last().tool == "blur" && h.board.style().strong);
        h.board.setStrength(20);
        CHECK(h.last().strength == 20);
        CHECK(h.doc.marks().size() == 2);
        h.board.clear();
        CHECK(h.doc.marks().isEmpty() && !h.board.count() && h.doc.undo() && h.doc.marks().size() == 2);
    }
    {
        Hand h(zoom);
        h.board.use("pen");
        h.drag({100, 100}, {400, 100});
        h.board.use("eraser");
        h.board.setSize(20);
        h.board.setWhole(false);
        h.drag({250, 60}, {250, 140});
        CHECK(h.doc.marks().size() == 1 && !h.last().cuts.isEmpty());
        CHECK(h.board.style().tool == "eraser" && !h.board.style().whole);
        h.board.setWhole(true);
        CHECK(h.board.style().whole);
        h.drag({150, 60}, {150, 140});
        CHECK(h.doc.marks().isEmpty());
        h.board.setWhole(false);
    }
    {
        Hand h(zoom);
        h.brush("text", 30);
        const qreal letters = qRound(30 * zoom) / zoom;
        h.board.use("text");
        h.click({100, 100});
        CHECK(h.board.entry() && h.doc.marks().isEmpty());
        h.board.type("Lunar\nSolar");
        h.click({400, 300});
        CHECK(!h.board.entry() && h.doc.marks().size() == 1 && h.board.count() == 1);
        CHECK(h.board.tool() == "select");
        const auto text = h.last();
        CHECK(near(text.box().left(), 100) && text.box().height() > 60);
        const auto corner = text.box().bottomRight() + QPointF(4, 4) / zoom;
        h.drag(corner, corner + QPointF(text.box().width(), text.box().height()));
        CHECK(near(h.last().width, 2 * letters, .2) && near(h.last().box().topLeft(), text.box().topLeft(), .1));
        h.board.press(h.last().box().center(), {}, true);
        CHECK(h.board.entry() && h.board.entry()->label == "Lunar\nSolar");
        h.board.type("Edited");
        h.board.finish(true);
        CHECK(h.last().label == "Edited" && h.doc.marks().size() == 1);
        CHECK(h.board.key(Qt::Key_Return, {}) && h.board.entry());
        h.board.type("Dropped");
        h.board.finish(false);
        CHECK(h.last().label == "Edited");
        const auto box = h.last().box();
        const QPointF side(box.right() + 4 / zoom, box.center().y());
        h.drag(side, side - QPointF(box.width() * .55, 0));
        CHECK(h.last().wrapped && h.last().box().height() > box.height() * 1.8);
        CHECK(near(h.last().width, 2 * letters, .2));
        CHECK(h.board.key(Qt::Key_Return, {}));
        h.board.type("");
        h.board.finish(true);
        CHECK(h.doc.marks().isEmpty());
        CHECK(h.doc.undo() && h.doc.marks().size() == 1);
    }
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    QTemporaryDir home;
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, home.path());
    if (pictures() || strokes() || filters() || grades())
        return 1;
    for (qreal zoom : {.4, 1., 1.25, 4.})
        if (hand(zoom)) {
            std::cerr << "at zoom " << zoom << "\n";
            return 1;
        }
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, home.path() + "/previews");
    return brushSamples();
}
