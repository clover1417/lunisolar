#include "markup.h"
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollBar>
#include <QSlider>
#include <QVariantAnimation>
#include <climits>

namespace shutter {
namespace {
using Implements::accent;
using Implements::paper;
const QColor lit("#7bd2ff"), groove("#444d58");

class ColorField final : public QLineEdit {
    void keyPressEvent(QKeyEvent* event) override {
        QLineEdit::keyPressEvent(event);
        // Return confirms this color. Letting it propagate would save the screenshot.
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
            event->accept();
    }
};

class PropertyButton : public QPushButton {
    void keyPressEvent(QKeyEvent* event) override {
        if (event->key() != Qt::Key_Return && event->key() != Qt::Key_Enter)
            return QPushButton::keyPressEvent(event);
        event->accept();
        if (!event->isAutoRepeat())
            click();
    }

  public:
    PropertyButton() {
        setFlat(true);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::TabFocus);
    }
};

class Action final : public PropertyButton {
    const QString glyph;
    QVariantAnimation hover;
    void light(bool on) {
        hover.setDirection(on ? QAbstractAnimation::Forward : QAbstractAnimation::Backward);
        hover.start();
    }
    void enterEvent(QEnterEvent* event) override {
        QPushButton::enterEvent(event);
        light(true);
    }
    void leaveEvent(QEvent* event) override {
        QPushButton::leaveEvent(event);
        light(false);
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const auto warmth = isEnabled() ? hover.currentValue().toReal() : 0.;
        const auto box = QRectF(rect()).adjusted(2, 2, -2, -2);
        p.setPen(hasFocus() ? QPen(accent, 1.5) : QPen(Qt::NoPen));
        p.setBrush(QColor(255, 255, 255, isDown() ? 26 : qRound(15 * warmth)));
        p.drawRect(box);
        const auto color = isChecked() || hasFocus() || warmth > 0 ? accent : paper;
        if (!isEnabled())
            p.setOpacity(.35);
        if (isChecked())
            p.fillRect(QRectF(box.left() + 4, box.bottom() - 1, box.width() - 8, 2), accent);
        p.translate(box.center());
        const auto scale = isDown() ? .94 : 1 + .045 * warmth;
        p.scale(scale, scale);
        if (glyph.isEmpty()) {
            p.setPen(color);
            p.drawText(box.translated(-box.center()), Qt::AlignCenter, text());
        } else {
            p.scale(.85, .85);
            Implements::draw(p, glyph, {}, color, 0);
        }
    }

  public:
    Action(const QString& name, const QString& symbol, bool animate) : glyph(symbol) {
        setAccessibleName(name);
        setFixedHeight(32);
        if (glyph.isEmpty())
            setText(name);
        else
            setToolTip(name);
        hover.setDuration(animate ? 100 : 0);
        hover.setStartValue(0.);
        hover.setEndValue(1.);
        connect(&hover, &QVariantAnimation::valueChanged, this, [this] { update(); });
    }
};

class Track final : public QSlider {
    bool wedge;
    static constexpr qreal knob = 7;
    QPointF at(int value) const {
        const qreal part = qreal(value - minimum()) / qMax(1, maximum() - minimum());
        return {knob + part * (width() - 2 * knob), height() / 2.};
    }
    void follow(qreal x) {
        const qreal part = (x - knob) / qMax(1., width() - 2 * knob);
        setValue(qRound(minimum() + qBound(0., part, 1.) * (maximum() - minimum())));
    }
    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton)
            return;
        setSliderDown(true);
        follow(event->position().x());
    }
    void mouseMoveEvent(QMouseEvent* event) override {
        if (isSliderDown())
            follow(event->position().x());
    }
    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && isSliderDown())
            setSliderDown(false);
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        const qreal middle = height() / 2., thick = wedge ? 10 : 4, thin = wedge ? 2 : thick;
        QPainterPath shape(QPointF(0, middle - thin / 2));
        shape.lineTo(width() - thick / 2, middle - thick / 2);
        shape.arcTo(QRectF(width() - thick, middle - thick / 2, thick, thick), 90, -180);
        shape.lineTo(0, middle + thin / 2);
        shape.closeSubpath();
        p.fillPath(shape, groove);
        p.save();
        p.setClipRect(QRectF(0, 0, at(value()).x(), height()));
        p.fillPath(shape, lit);
        p.restore();
        p.setBrush(hasFocus() ? accent : paper);
        p.drawEllipse(at(value()), knob, knob);
    }

  public:
    Track(const QString& name, bool wedge) : QSlider(Qt::Horizontal), wedge(wedge) {
        setAccessibleName(name);
        setCursor(Qt::PointingHandCursor);
        setFixedHeight(wedge ? 32 : 22);
    }
};

class Preview final : public QWidget {
    const Board& board;
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        board.sample(p, rect());
    }

  public:
    explicit Preview(const Board& board) : board(board) {
        setFixedHeight(96);
    }
};

class Dot final : public PropertyButton {
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QPointF middle = QRectF(rect()).center();
        p.setPen(QPen(QColor(255, 255, 255, 60), 1));
        p.setBrush(color);
        p.drawEllipse(middle, 9, 9);
        if (!isChecked() && !hasFocus() && !underMouse())
            return;
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(isChecked() ? paper : accent, 2));
        p.drawEllipse(middle, 12, 12);
    }

  public:
    QColor color;
    Dot() {
        setCheckable(true);
        setAttribute(Qt::WA_Hover);
        setFixedHeight(28);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    }
    void adopt(const QColor& value, const QString& name) {
        color = value;
        setAccessibleName(name);
        setToolTip(name);
        update();
    }
};

class ColorPlane final : public QWidget {
    qreal hue = .55, sat = 1, value = 1;
    bool ribbon = false;
    QRectF field() const {
        return QRectF(0, 3, width(), height() - 30);
    }
    QRectF strip() const {
        return QRectF(0, height() - 16, width(), 9);
    }
    void set(QPointF pt, bool finish) {
        const auto rect = ribbon ? strip() : field();
        const auto pos = qBound(0., (pt.x() - rect.left()) / rect.width(), 1.);
        if (ribbon)
            hue = pos;
        else {
            sat = pos;
            value = qBound(0., (rect.bottom() - pt.y()) / rect.height(), 1.);
        }
        changed(QColor::fromHsvF(hue, sat, value), finish);
        update();
    }
    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton)
            return;
        ribbon = event->position().y() > field().bottom() + 6;
        set(event->position(), false);
    }
    void mouseMoveEvent(QMouseEvent* event) override {
        if (event->buttons() & Qt::LeftButton)
            set(event->position(), false);
    }
    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton)
            set(event->position(), true);
    }
    void keyPressEvent(QKeyEvent* e) override {
        if (e->key() == Qt::Key_Left || e->key() == Qt::Key_Right) {
            const int step = e->key() == Qt::Key_Left ? -1 : 1;
            if (e->modifiers() & Qt::ShiftModifier)
                hue = qBound(0., hue + step / 360., 1.);
            else
                sat = qBound(0., sat + step / 100., 1.);
        } else if (e->key() == Qt::Key_Up || e->key() == Qt::Key_Down)
            value = qBound(0., value + (e->key() == Qt::Key_Up ? .01 : -.01), 1.);
        else
            return QWidget::keyPressEvent(e);
        changed(QColor::fromHsvF(hue, sat, value), true);
        update();
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QLinearGradient surface(field().topLeft(), field().topRight());
        surface.setColorAt(0, Qt::white);
        surface.setColorAt(1, QColor::fromHsvF(hue, 1, 1));
        QLinearGradient shade(field().topLeft(), field().bottomLeft());
        shade.setColorAt(0, Qt::transparent);
        shade.setColorAt(1, Qt::black);
        QLinearGradient band(strip().topLeft(), strip().topRight());
        for (int i = 0; i <= 6; ++i)
            band.setColorAt(i / 6., QColor::fromHsvF(i / 6., 1, 1));
        p.setPen(Qt::NoPen);
        p.fillRect(field(), surface);
        p.fillRect(field(), shade);
        p.setBrush(band);
        p.drawRoundedRect(strip(), 4.5, 4.5);
        auto cursor = [&](QPointF point, qreal size) {
            point.setX(qBound(size + 2, point.x(), width() - size - 2));
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor(0, 0, 0, 110), 4));
            p.drawEllipse(point, size, size);
            p.setPen(QPen(hasFocus() ? accent : paper, 2));
            p.drawEllipse(point, size, size);
        };
        cursor({sat * width(), qBound(field().top() + 5, field().bottom() - value * field().height(),
                                      field().bottom() - 5)},
               5);
        cursor({hue * width(), strip().center().y()}, 5);
    }

  public:
    std::function<void(QColor, bool)> changed;
    ColorPlane() {
        setFixedHeight(122);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::CrossCursor);
        setAccessibleName("Saturation and brightness. Shift plus left or right changes hue.");
    }
    void adopt(const QColor& color) {
        if (color.hsvHueF() >= 0 && color.hsvSaturationF() > 0)
            hue = color.hsvHueF();
        if (color.value() > 0)
            sat = color.hsvSaturationF();
        value = color.valueF();
        update();
    }
};
} // namespace

Markup::Markup(QWidget* parent, Board& board, bool animate)
    : QScrollArea(parent), board(board), animate(animate) {
    hide();
    setAttribute(Qt::WA_NoMousePropagation);
    setCursor(Qt::ArrowCursor);
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setWidgetResizable(true);
    setFocusPolicy(Qt::NoFocus);
    setStyleSheet(R"(
        QWidget { background:#181c20; color:#edf2f7; font-size:14px; }
        QLabel#title { font-size:18px; font-weight:500; }
        QLabel#caption { color:#afbbc7; font-size:13px; }
        QLineEdit { border:0; border-bottom:1px solid #535960; padding:3px 1px; selection-background-color:#5599c8; }
        QLineEdit:focus { border-color:#83d1ff; }
        QScrollBar:vertical { width:6px; background:#191d21; }
        QScrollBar::handle:vertical { background:#626972; min-height:16px; border-radius:3px; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height:0; }
    )");
}
QHBoxLayout* Markup::row() {
    auto* group = new QHBoxLayout;
    group->setSpacing(2);
    column->addLayout(group);
    return group;
}
void Markup::options(const QStringList& ids, const QStringList& names, const QStringList& glyphs,
                     std::function<QString(const Look&)> active,
                     const std::function<void(const QString&)>& change) {
    auto* group = row();
    for (int i = 0; i < ids.size(); ++i) {
        const auto id = ids[i], glyph = glyphs.value(i);
        auto* button = new Action(names[i], glyph, animate);
        button->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        group->addWidget(button, 1);
        connect(button, &QPushButton::clicked, this, [=, this] {
            change(id);
            sync();
        });
        if (!active)
            continue;
        button->setCheckable(true);
        bindings << [=](const Look& look) {
            button->setChecked(active(look) == id);
        };
    }
}
void Markup::slider(const QString& label, const QString& suffix, int low, int high,
                    std::function<int(const Look&)> get, std::function<void(int)> set) {
    auto* title = row();
    auto* reading = new QLabel;
    reading->setObjectName("caption");
    title->addWidget(new QLabel(label), 1);
    title->addWidget(reading);
    auto* track = new Track(label, false);
    track->setRange(low, high);
    column->addWidget(track);
    bindings << [=](const Look& look) {
        const QSignalBlocker guard(track);
        track->setValue(get(look));
        track->update();
        reading->setText(QString::number(track->value()) + suffix);
    };
    connect(track, &QSlider::valueChanged, this, [=, this](int value) {
        set(value);
        sync();
        if (!track->isSliderDown())
            board.settle();
    });
    connect(track, &QSlider::sliderReleased, this, [this] { board.settle(); });
}
void Markup::thickness(const Look& look) {
    auto* preview = new Preview(board);
    auto* track = new Track("Brush size", true);
    track->setRange(look.minimum, look.maximum);
    auto* size = new QVBoxLayout;
    size->setSpacing(0);
    size->addWidget(preview);
    size->addWidget(track);
    column->addLayout(size);
    column->addSpacing(4);
    bindings << [=](const Look& look) {
        const QSignalBlocker guard(track);
        track->setValue(qRound(look.size));
        track->update();
        preview->update();
    };
    connect(track, &QSlider::valueChanged, this, [=, this](int value) {
        board.setSize(value);
        sync();
        if (!track->isSliderDown())
            board.settle();
    });
    connect(track, &QSlider::sliderReleased, this, [this] { board.settle(); });
}
QColor Markup::pigment(const Look& look) const {
    return filling && look.fill.isValid() ? look.fill : look.ink;
}
void Markup::color(QColor value, bool finish) {
    if (!value.isValid())
        return;
    if (filling)
        board.setFill(value);
    else
        board.setInk(value);
    if (finish) {
        board.settle();
        recent.add(value);
    }
    sync();
}
void Markup::picked(QColor value) {
    const auto current = pigment(board.style());
    if (current.alpha())
        value.setAlpha(current.alpha());
    color(value, true);
}
void Markup::editHex() {
    if (!hex)
        return;
    ensureWidgetVisible(hex);
    hex->setFocus();
    hex->selectAll();
}
void Markup::colors() {
    const auto& hues = Colors::hues;
    for (int first = 0; first < hues.size(); first += Colors::perRow) {
        auto* group = row();
        for (const auto& hue : hues.mid(first, Colors::perRow)) {
            auto* dot = new Dot;
            dot->adopt(hue.color, hue.name);
            group->addWidget(dot, 1);
            connect(dot, &Dot::clicked, this, [this, value = hue.color] { picked(value); });
            bindings << [=, this](const Look& look) {
                dot->setChecked(Colors::opaque(pigment(look)) == dot->color);
            };
        }
    }
    auto* plane = new ColorPlane;
    column->addWidget(plane);
    plane->changed = [this](QColor value, bool finish) {
        value.setAlpha(pigment(board.style()).alpha());
        color(value, finish);
    };
    bindings << [=, this](const Look& look) { plane->adopt(pigment(look)); };
    slider(
        "Opacity", "%", 0, 100, [this](const Look& look) { return qRound(pigment(look).alphaF() * 100); },
        [this](int value) {
            QColor c = pigment(board.style());
            c.setAlphaF(value / 100.);
            color(c, false);
        });
    auto* fields = row();
    hex = new ColorField;
    hex->setAccessibleName("Hex color");
    fields->addWidget(new QLabel("Hex"));
    fields->addSpacing(8);
    fields->addWidget(hex, 1);
    connect(hex, &QLineEdit::returnPressed, this, [this] {
        const auto text = hex->text().trimmed();
        auto value = Colors::parse(text);
        if (!value.isValid()) {
            hex->selectAll();
            return;
        }
        if (!text.startsWith("rgba") && !text.startsWith("hsla") && text.size() != 9 && text.size() != 8)
            value.setAlpha(pigment(board.style()).alpha());
        hex->clearFocus();
        color(value, true);
    });
    connect(hex, &QLineEdit::editingFinished, this, [this] { sync(); });
    bindings << [this](const Look& look) {
        if (!hex->hasFocus())
            hex->setText(pigment(look).name().toUpper());
    };
    auto* heading = new QLabel("Recent");
    heading->setObjectName("caption");
    column->addWidget(heading);
    auto* group = row();
    QList<Dot*> dots;
    for (int n = 0; n < Colors::perRow; ++n) {
        auto* dot = new Dot;
        dots << dot;
        group->addWidget(dot, 1);
        connect(dot, &Dot::clicked, this, [=, this] { color(dot->color, true); });
    }
    bindings << [=, this](const Look& look) {
        const auto saved = recent.list();
        heading->setVisible(!saved.isEmpty());
        for (int n = 0; n < dots.size(); ++n) {
            auto keep = dots[n]->sizePolicy();
            keep.setRetainSizeWhenHidden(!saved.isEmpty());
            dots[n]->setSizePolicy(keep);
            dots[n]->setVisible(n < saved.size());
            if (n >= saved.size())
                continue;
            dots[n]->adopt(saved[n], Colors::text(saved[n]));
            dots[n]->setChecked(pigment(look) == saved[n]);
        }
    };
}

void Markup::rebuild(const Look& look) {
    if (auto* previous = takeWidget()) {
        previous->hide();
        previous->deleteLater();
    }
    bindings.clear();
    hex = nullptr;
    auto* surface = new QWidget;
    column = new QVBoxLayout(surface);
    column->setAlignment(Qt::AlignTop);
    column->setContentsMargins(16, 8, 16, 14);
    column->setSpacing(4);

    const auto group = Implements::family(look.tool);
    static const QHash<QString, QString> titles = {
        {"pen", "Pen"},           {"highlight", "Highlighter"}, {"eraser", "Eraser"},
        {"rect", "Rectangle"},    {"ellipse", "Ellipse"},       {"triangle", "Triangle"},
        {"diamond", "Diamond"},   {"arrow", "Arrow"},           {"line", "Line"},
        {"blur", "Blur"},         {"pixelate", "Pixelate"},     {"redact", "Black out"},
        {"text", "Text"}};
    auto* title = row();
    auto* heading = new QLabel(titles.value(look.tool, QString("%1 marks").arg(look.count)));
    heading->setObjectName("title");
    heading->setMinimumHeight(32);
    title->addWidget(heading, 1);
    const bool sized = look.sized && !look.tool.isEmpty() && look.tool != "text";
    if (sized) {
        auto* reading = new QLabel;
        reading->setObjectName("caption");
        title->addWidget(reading);
        bindings << [reading](const Look& item) {
            reading->setText(QString::number(qRound(item.size)) + " px");
        };
    }
    if (look.inked) {
        auto* picker = new Action("Pick a color from the screen   I", "picker", animate);
        picker->setFixedWidth(32);
        title->addWidget(picker);
        connect(picker, &QPushButton::clicked, this, [this] { sample(); });
    }

    if (sized)
        thickness(look);
    auto active = [](const Look& item) { return item.tool; };
    auto variant = [this](const QString& id) { board.setVariant(id); };
    if (group == "shapes")
        options({"rect", "ellipse", "triangle", "diamond"},
                {"Rectangle   R", "Ellipse   O", "Triangle", "Diamond"},
                {"rect", "ellipse", "triangle", "diamond"}, active, variant);
    if (group == "covers")
        options({"blur", "pixelate", "redact"}, {"Blur   U", "Pixelate   X", "Black out   D"},
                {"blur", "pixelate", "redact"}, active, variant);
    if (group == "eraser")
        options(
            {"pixel", "object"}, {"Pixel", "Object"}, {},
            [](const Look& item) { return item.whole ? "object" : "pixel"; },
            [this](const QString& id) { board.setWhole(id == "object"); });
    if (group == "lines")
        options(
            {"none", "start", "end", "both"},
            {"Line   L", "Arrow at the start", "Arrow at the end   A", "Arrows at both ends"},
            {"line", "start", "arrow", "both"}, [](const Look& item) { return item.heads; },
            [this](const QString& id) { board.setHeads(id); });
    if (group == "shapes" || group == "lines")
        options(
            {"solid", "dash", "dot"}, {"Solid", "Dashed", "Dotted"}, {"solid", "dash", "dot"},
            [](const Look& item) { return item.dash; },
            [this](const QString& id) { board.setDash(id); });
    if (group == "lines" && look.cornered)
        options(
            {"sharp", "round"}, {"Sharp bend", "Curved bend"}, {"sharp", "round"},
            [](const Look& item) { return item.sharp ? "sharp" : "round"; },
            [this](const QString& id) { board.setSharp(id == "sharp"); });
    if (look.tool == "rect")
        slider(
            "Corners", "%", 0, 100, [](const Look& item) { return item.sharp ? 0 : item.rounding; },
            [this](int value) { board.setRounding(value); });
    if (look.strong)
        slider(
            "Strength", "%", 1, 100, [](const Look& item) { return item.strength; },
            [this](int value) { board.setStrength(value); });
    if (look.tool == "text")
        slider(
            "Size", " px", look.minimum, look.maximum, [](const Look& item) { return qRound(item.size); },
            [this](int value) { board.setSize(value); });
    if (group == "eraser")
        options({"clear"}, {"Clear all"}, {}, {}, [this](const QString&) { board.clear(); });
    if (look.fillable)
        options(
            {"stroke", "fill", "none"}, {"Stroke", "Fill", "No fill"}, {},
            [this](const Look&) { return filling ? "fill" : "stroke"; },
            [this](const QString& id) {
                filling = id == "fill";
                if (id != "stroke")
                    board.setFilled(filling);
            });
    if (look.inked)
        colors();
    if (look.count)
        options({"behind", "front", "duplicate", "remove"},
                {"Send to back", "Bring to front", "Duplicate   Ctrl+D", "Remove   Delete"},
                {"behind", "front", "duplicate", "trash"}, {}, [this](const QString& id) {
                    if (id == "duplicate")
                        board.duplicate();
                    else if (id == "remove")
                        board.remove();
                    else
                        board.raise(id == "front" ? INT_MAX : INT_MIN);
                });
    setWidget(surface);
    verticalScrollBar()->setValue(0);
    surface->show();
}
void Markup::place(QRect available) {
    room = available;
    sync();
}
void Markup::sync() {
    const auto look = board.style();
    if (!look.fillable || !look.filled)
        filling = false;
    const auto key = QString("%1:%2:%3:%4:%5:%6:%7")
                         .arg(look.tool)
                         .arg(look.tool.isEmpty() ? look.count : qMin(1, look.count))
                         .arg(look.cornered)
                         .arg(look.fillable)
                         .arg(look.inked)
                         .arg(look.strong)
                         .arg(look.maximum);
    if (key != mode) {
        mode = key;
        rebuild(look);
    }
    for (auto& apply : bindings)
        apply(look);
    column->activate();
    setGeometry(room.x(), room.y(), room.width(), qMin(room.height(), column->sizeHint().height()));
}
} // namespace shutter
