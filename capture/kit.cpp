#include "kit.h"
#include <QApplication>
#include <QEvent>
#include <QFile>
#include <QFontMetricsF>
#include <QHash>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPixmapCache>
#include <QStyleOptionComboBox>
#include <QWheelEvent>
#include <QXmlStreamReader>
#include <cmath>
#include <QtMath>

static void useIcons() {
    Q_INIT_RESOURCE(icons);
}

namespace look {
namespace {
bool motion(const QWidget* widget) {
    return widget->isVisible() && qgetenv("SOLAR_OVERLAY_MOTION") != "0" &&
           widget->style()->styleHint(QStyle::SH_Widget_Animate, nullptr, widget);
}
void arc(QPainterPath& path, double rx, double ry, double turn, bool large, bool sweep, QPointF to) {
    const auto from = path.currentPosition();
    if (rx <= 0 || ry <= 0 || from == to)
        return path.lineTo(to);
    const double angle = qDegreesToRadians(turn), c = std::cos(angle), s = std::sin(angle);
    const auto half = (from - to) / 2;
    const double x = c * half.x() + s * half.y(), y = c * half.y() - s * half.x();
    const double spread = x * x / (rx * rx) + y * y / (ry * ry);
    if (spread > 1) {
        rx *= std::sqrt(spread);
        ry *= std::sqrt(spread);
    }
    const double under = rx * rx * y * y + ry * ry * x * x;
    double k = std::sqrt(std::max(0., (rx * rx * ry * ry - under) / under));
    if (large == sweep)
        k = -k;
    const double mx = k * rx * y / ry, my = -k * ry * x / rx;
    const auto turned = [&](double px, double py) {
        return std::atan2((py - my) / ry, (px - mx) / rx);
    };
    const double start = turned(x, y);
    double span = turned(-x, -y) - start;
    if (sweep && span < 0)
        span += 2 * M_PI;
    else if (!sweep && span > 0)
        span -= 2 * M_PI;
    QTransform place;
    place.translate(c * mx - s * my + (from.x() + to.x()) / 2,
                    s * mx + c * my + (from.y() + to.y()) / 2);
    place.rotate(turn);
    const int parts = std::max(1, int(std::ceil(std::abs(span) / (M_PI / 2) - 1e-9)));
    const double step = span / parts, reach = 4. / 3 * std::tan(step / 4);
    for (int i = 0; i < parts; ++i) {
        const double a = start + i * step, b = a + step;
        path.cubicTo(place.map(QPointF(rx * (std::cos(a) - reach * std::sin(a)),
                                       ry * (std::sin(a) + reach * std::cos(a)))),
                     place.map(QPointF(rx * (std::cos(b) + reach * std::sin(b)),
                                       ry * (std::sin(b) - reach * std::cos(b)))),
                     i + 1 == parts ? to : place.map(QPointF(rx * std::cos(b), ry * std::sin(b))));
    }
}

struct Shape {
    QPainterPath path;
    QColor fill;
    double line = 0;
};
const QList<Shape>& shapes(const QString& name) {
    static QHash<QString, QList<Shape>> known;
    auto found = known.find(name);
    if (found != known.end())
        return *found;
    if (name == "settings") {
        QPainterPath gear;
        gear.setFillRule(Qt::OddEvenFill);
        for (int n = 0; n < 32; ++n) {
            const double angle = qDegreesToRadians((n - .5) * 11.25);
            const double r = n % 4 < 2 ? 10.7 : 8.1;
            const QPointF at(12 + r * std::cos(angle), 12 + r * std::sin(angle));
            if (n)
                gear.lineTo(at);
            else
                gear.moveTo(at);
        }
        gear.closeSubpath();
        gear.addEllipse(QPointF(12, 12), 3.4, 3.4);
        return *known.insert(name, {{gear, Qt::transparent, iconLine}});
    }
    useIcons();
    QList<Shape> list;
    QFile file(":/look/icons/" + name + ".svg");
    if (!file.open(QFile::ReadOnly))
        qWarning() << "Missing icon" << name;
    QXmlStreamReader xml(&file);
    while (!xml.atEnd())
        if (xml.readNext() == QXmlStreamReader::StartElement && xml.name() == u"path") {
            const auto a = xml.attributes();
            const auto fill = a.value("fill").toString();
            list << Shape{outline(a.value("d").toString()), QColor::fromString(fill),
                          a.hasAttribute("stroke") ? a.value("stroke-width").toDouble() : 0};
            if (fill == "none")
                list.last().fill = Qt::transparent;
        }
    return *known.insert(name, list);
}

QPixmap castFor(QSizeF size, double radius, int reach, double ratio) {
    const auto key = QString("cast %1 %2 %3 %4 %5")
                         .arg(size.width())
                         .arg(size.height())
                         .arg(radius)
                         .arg(reach)
                         .arg(ratio);
    QPixmap found;
    if (QPixmapCache::find(key, &found))
        return found;
    const QSize whole((size + QSizeF(2 * reach, 2 * reach)).toSize());
    QImage image((QSizeF(whole) * ratio).toSize(), QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(ratio);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    const QRectF core(reach, reach, size.width(), size.height());
    const int rings = reach;
    for (int i = 0; i < rings; ++i) {
        const double out = reach - i - .5;
        auto color = cast;
        const double near = 1 - out / reach;
        const double before = i ? 1 - (out + 1) / reach : 0;
        color.setAlphaF(float(.46 * (near * near - before * before)));
        p.setBrush(color);
        p.drawRoundedRect(core.adjusted(-out, -out, out, out), radius + out, radius + out);
    }
    p.end();
    found = QPixmap::fromImage(image);
    QPixmapCache::insert(key, found);
    return found;
}
} // namespace

QPainterPath outline(const QString& d) {
    QPainterPath path;
    int at = 0;
    const auto blank = [&] {
        while (at < d.size() && (d[at].isSpace() || d[at] == ','))
            ++at;
    };
    const auto number = [&] {
        blank();
        const int from = at;
        if (at < d.size() && (d[at] == '-' || d[at] == '+'))
            ++at;
        for (bool point = false; at < d.size() && (d[at].isDigit() || (d[at] == '.' && !point)); ++at)
            point |= d[at] == '.';
        return QStringView(d).mid(from, at - from).toDouble();
    };
    const auto flag = [&] {
        blank();
        return at < d.size() && d[at++] == '1';
    };
    QChar command;
    QPointF start;
    for (blank(); at < d.size(); blank()) {
        const int before = at;
        if (d[at].isLetter())
            command = d[at++];
        const auto here = path.currentPosition();
        const auto base = command.isLower() ? here : QPointF();
        const auto point = [&] {
            const double x = number(), y = number();
            return base + QPointF(x, y);
        };
        switch (command.toUpper().unicode()) {
        case 'M':
            path.moveTo(start = point());
            command = command.isLower() ? 'l' : 'L';
            break;
        case 'L':
            path.lineTo(point());
            break;
        case 'H':
            path.lineTo(base.x() + number(), here.y());
            break;
        case 'V':
            path.lineTo(here.x(), base.y() + number());
            break;
        case 'Q': {
            const auto bend = point();
            path.quadTo(bend, point());
            break;
        }
        case 'C': {
            const auto first = point(), second = point();
            path.cubicTo(first, second, point());
            break;
        }
        case 'A': {
            const double rx = number(), ry = number(), turn = number();
            const bool large = flag(), sweep = flag();
            arc(path, rx, ry, turn, large, sweep, point());
            break;
        }
        case 'Z':
            path.closeSubpath();
            path.moveTo(start);
            break;
        }
        if (at == before)
            break;
    }
    return path;
}

void drawIcon(QPainter& p, const QString& name, QPointF middle, double size, const QColor& color,
              double width) {
    p.save();
    p.translate(middle - QPointF(size / 2, size / 2));
    p.scale(size / 24, size / 24);
    for (const auto& shape : shapes(name)) {
        p.setPen(shape.line > 0 ? QPen(color, shape.line * width / iconLine, Qt::SolidLine,
                                       Qt::RoundCap, Qt::RoundJoin)
                                : QPen(Qt::NoPen));
        p.setBrush(shape.fill.isValid() ? shape.fill : color);
        p.drawPath(shape.path);
    }
    p.restore();
}

QFont textFont(double size, int weight) {
    QFont f{QString(family)};
    f.setPixelSize(qRound(size));
    f.setWeight(QFont::Weight(weight));
    f.setHintingPreference(QFont::PreferNoHinting);
    return f;
}
double textWidth(const QString& words, double size, int weight) {
    return QFontMetricsF(textFont(size, weight)).horizontalAdvance(words);
}
void drawText(QPainter& p, QPointF at, const QString& words, double size, const QColor& color,
              int weight, Qt::Alignment side) {
    const auto f = textFont(size, weight);
    const double wide = side == Qt::AlignLeft ? 0 : QFontMetricsF(f).horizontalAdvance(words);
    p.setFont(f);
    p.setPen(color);
    p.drawText(QPointF(at.x() - (side == Qt::AlignRight  ? wide
                                 : side == Qt::AlignLeft ? 0
                                                         : wide / 2),
                       at.y() + size * .36),
               words);
}
QString fitted(const QString& words, double size, int weight, double room, Qt::TextElideMode mode) {
    return QFontMetricsF(textFont(size, weight)).elidedText(words, mode, room);
}
void drawBox(QPainter& p, QRectF area, const QColor& fill, double radius, const QColor& edge,
             double width) {
    p.setPen(edge.isValid() ? QPen(edge, width) : QPen(Qt::NoPen));
    p.setBrush(fill);
    p.drawRoundedRect(area, radius, radius);
}
void drawDot(QPainter& p, QPointF middle, double radius, const QColor& fill) {
    p.setPen(Qt::NoPen);
    p.setBrush(fill);
    p.drawEllipse(middle, radius, radius);
}
void drawPlate(QPainter& p, QRectF area, double radius, const QColor& fill, int reach,
               const QColor& edge) {
    if (reach > 0)
        p.drawPixmap(area.topLeft() - QPointF(reach, reach - reach / 4.),
                     castFor(area.size(), radius, reach, p.device()->devicePixelRatioF()));
    drawBox(p, area.adjusted(.5, .5, -.5, -.5), fill, radius, edge);
}
double loudness(double peak) {
    return peak > 0 ? std::clamp(1 + 20 * std::log10(peak) / 48, 0., 1.) : 0;
}
void drawMeter(QPainter& p, QRectF area, double peak, int cells) {
    const int lit = qRound(cells * loudness(peak));
    const double step = area.width() / cells, wide = step - 2;
    for (int i = 0; i < cells; ++i)
        drawBox(p, {area.left() + i * step, area.top(), wide, area.height()},
                i >= lit           ? meterOff
                : i >= cells * .85 ? amber
                                   : green,
                std::min(2., area.height() / 4));
}
void drawToggle(QPainter& p, QPointF at, double on) {
    const auto blend = [on](const QColor& a, const QColor& b) {
        return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * on),
                                float(a.greenF() + (b.greenF() - a.greenF()) * on),
                                float(a.blueF() + (b.blueF() - a.blueF()) * on));
    };
    drawBox(p, {at.x(), at.y() - 11, 40, 22}, blend(track, blue), 11);
    drawDot(p, at + QPointF(11 + 18 * on, 0), 8, blend(ink, dark));
}
void drawKey(QPainter& p, QRectF area, const QString& name) {
    drawBox(p, area.adjusted(.5, .5, -.5, -.5), field, 6, QColor("#515E70"));
    drawText(p, area.center(), name, tiny, ink, bold, Qt::AlignHCenter);
}
QString timeText(qint64 ms) {
    const auto seconds = ms / 1000;
    const auto two = [](qint64 n) { return QString::number(n).rightJustified(2, '0'); };
    return (seconds >= 3600 ? QString::number(seconds / 3600) + ":" : QString()) +
           two(seconds / 60 % 60) + ":" + two(seconds % 60);
}
QString sizeText(qint64 bytes) {
    if (bytes < 0)
        return {};
    if (bytes < 1'000'000)
        return QString::number((bytes + 999) / 1000) + " kB";
    if (bytes < 1'000'000'000)
        return QString::number(bytes / 1e6, 'f', bytes < 100'000'000 ? 1 : 0) + " MB";
    return QString::number(bytes / 1e9, 'f', 2) + " GB";
}

Tap::Tap(QWidget* parent, const QString& name, Draw draw)
    : QAbstractButton(parent), draw(std::move(draw)) {
    setAccessibleName(name);
    setText(name);
    setFocusPolicy(Qt::TabFocus);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    feedback.setEasingCurve(QEasingCurve::OutQuad);
    connect(&feedback, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        effect = value.toPointF();
        update();
    });
    connect(this, &QAbstractButton::pressed, this, &Tap::transition);
    connect(this, &QAbstractButton::released, this, &Tap::transition);
}
void Tap::transition() {
    const bool down = isEnabled() && isDown();
    const QPointF target(hot() || down ? 1. : 0., down ? 1. : 0.);
    feedback.stop();
    if (target == effect)
        return;
    if (!motion(this)) {
        effect = target;
        update();
        return;
    }
    feedback.setDuration(down ? 55 : 125);
    feedback.setStartValue(effect);
    feedback.setEndValue(target);
    feedback.start();
}
double Tap::back(QPainter& p, const QColor& rest, const QColor& edge) const {
    const auto area = QRectF(rect()).adjusted(.5, .5, -.5, -.5);
    const bool primary = rest == blue;
    drawBox(p, area, !isEnabled() && rest.alpha() ? off : rest, radius, edge);
    if (!isEnabled() || effect.isNull())
        return 0;
    p.save();
    const auto opacity = p.opacity();
    p.setOpacity(opacity * effect.x());
    drawBox(p, area, primary ? mainHover : hover, radius);
    p.setOpacity(opacity * effect.y());
    drawBox(p, area, primary ? mainPressed : look::pressed, radius);
    p.restore();
    return effect.y();
}
Tap* Tap::action(QWidget* parent, const QString& name, const QString& glyph, Kind kind, double size) {
    auto* tap = new Tap(parent, name, [glyph, kind, size](QPainter& p, const Tap& tap) {
        const bool on = tap.isEnabled();
        const auto color = !on              ? quiet
                           : kind == Main   ? dark
                           : kind == Link   ? blue
                           : kind == Danger ? caution
                                            : ink;
        const auto sink = tap.back(p, kind == Main ? blue : kind == Soft ? field : QColor(Qt::transparent));
        const auto middle = QRectF(tap.rect()).center() + QPointF(0, sink);
        const int weight = kind == Main ? main : bold;
        const double gap = glyph.isEmpty() ? 0 : size * 1.8;
        const auto shown = fitted(tap.text(), size, weight, tap.width() - 12 - gap);
        const double left = middle.x() - (textWidth(shown, size, weight) + gap) / 2;
        if (!glyph.isEmpty())
            drawIcon(p, glyph, {left + size * .625, middle.y()}, size * 1.25, color, 2);
        drawText(p, {left + gap, middle.y()}, shown, size, color, weight);
    });
    return tap;
}
void Tap::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    draw(p, *this);
}
bool Tap::event(QEvent* event) {
    if (event->type() == QEvent::Enter || event->type() == QEvent::Leave ||
        event->type() == QEvent::EnabledChange)
        transition();
    return QAbstractButton::event(event);
}
void Tap::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        if (!event->isAutoRepeat())
            click();
        return;
    }
    QAbstractButton::keyPressEvent(event);
}

Ring::Ring(QWidget* window) : QWidget(window) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setStyleSheet("background:transparent;");
    hide();
    qApp->installEventFilter(this);
}
bool Ring::eventFilter(QObject* object, QEvent* event) {
    if (event->type() == QEvent::FocusIn) {
        const auto reason = static_cast<QFocusEvent*>(event)->reason();
        auto* control = qobject_cast<QWidget*>(object);
        if (control && parentWidget()->isAncestorOf(control) &&
            (reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason ||
             reason == Qt::ShortcutFocusReason) &&
            (qobject_cast<Tap*>(control) || control->property("ring").toBool())) {
            target = control;
            follow();
        }
    } else if (target && (event->type() == QEvent::MouseButtonPress ||
                          (object == target && (event->type() == QEvent::FocusOut ||
                                                event->type() == QEvent::Hide)))) {
        target = nullptr;
        hide();
    } else if (target && object != this &&
               (event->type() == QEvent::Move || event->type() == QEvent::Resize)) {
        auto* widget = qobject_cast<QWidget*>(object);
        if (widget && (widget == target || widget->isAncestorOf(target)))
            follow();
    }
    return false;
}
void Ring::follow() {
    const auto at = target->mapTo(parentWidget(), QPoint());
    ring = QRect(at, target->size());
    hint = {};
    const QString label = target->property("keyHint").toString();
    if (!label.isEmpty()) {
        const int w = qMin(parentWidget()->width(), qCeil(textWidth(label, 14, firm)) + 26);
        const int x = qBound(0, ring.center().x() - w / 2, parentWidget()->width() - w);
        const int y = ring.bottom() + 40 < parentWidget()->height() ? ring.bottom() + 4 : ring.top() - 38;
        hint = {x, y, w, 34};
    }
    setGeometry(ring.united(hint));
    ring.translate(-pos());
    hint.translate(-pos());
    show();
    raise();
    update();
}
void Ring::paintEvent(QPaintEvent*) {
    if (!target)
        return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setClipRegion(target->visibleRegion().translated(ring.topLeft()));
    drawBox(p, QRectF(ring).adjusted(1, 1, -1, -1), Qt::transparent, 4, blue, 1.5);
    if (!hint.isEmpty()) {
        p.setClipping(false);
        drawBox(p, hint, field, 4);
        drawText(p, QRectF(hint).center(), target->property("keyHint").toString(),
                 14, ink, firm, Qt::AlignHCenter);
    }
}

Choice::Choice(QWidget* parent) : QComboBox(parent) {
    setAttribute(Qt::WA_Hover);
    setProperty("ring", true);
    setMinimumHeight(36);
    setCursor(Qt::PointingHandCursor);
    setSizeAdjustPolicy(AdjustToMinimumContentsLengthWithIcon);
}
void Choice::paintEvent(QPaintEvent*) {
    QStyleOptionComboBox option;
    initStyleOption(&option);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool open = option.state & QStyle::State_On;
    const bool lit = isEnabled() && (open || underMouse());
    if (lit)
        drawBox(p, rect(), open ? pressed : hover, 4);
    const bool empty = currentIndex() < 0;
    const auto text = empty ? placeholderText() : currentText();
    const auto color = isEnabled() && !empty ? ink : muted;
    const bool rtl = layoutDirection() == Qt::RightToLeft;
    const int end = count() ? 32 : 8;
    const auto box = rect().adjusted(rtl ? end : 8, 0, rtl ? -8 : -end, 0);
    p.setFont(textFont(small, thin));
    p.setPen(color);
    p.drawText(box, Qt::AlignVCenter | Qt::AlignLeading,
               p.fontMetrics().elidedText(text, Qt::ElideMiddle, box.width()));
    if (count())
        drawIcon(p, open ? "up" : "down", {rtl ? 16. : width() - 16., height() / 2.}, 19,
                 lit ? blue : color);
}

Switch::Switch(QWidget* parent, const QString& name)
    : Tap(parent, name, [this](QPainter& p, const Tap& tap) {
          if (!tap.isEnabled())
              p.setOpacity(.5);
          const auto offset = tap.back(p);
          drawToggle(p, {(tap.width() - 40) / 2., tap.height() / 2. + offset}, place);
      }) {
    setCheckable(true);
    setFixedSize(52, 36);
    travel.setDuration(125);
    travel.setEasingCurve(QEasingCurve::OutCubic);
    connect(&travel, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        place = value.toDouble();
        update();
    });
    connect(this, &QAbstractButton::toggled, this, [this](bool on) {
        travel.stop();
        if (!motion(this)) {
            place = on;
            update();
            return;
        }
        travel.setStartValue(place);
        travel.setEndValue(on ? 1. : 0.);
        travel.start();
    });
}

Slider::Slider(QWidget* parent, const QString& name) : QAbstractSlider(parent) {
    setAccessibleName(name);
    setOrientation(Qt::Horizontal);
    setFocusPolicy(Qt::TabFocus);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    setProperty("ring", true);
    auto colors = palette();
    colors.setColor(QPalette::Highlight, blue);
    colors.setColor(QPalette::Mid, rail);
    colors.setColor(QPalette::WindowText, ink);
    setPalette(colors);
    connect(this, &QAbstractSlider::valueChanged, this, [this] { update(); });
}
void Slider::setUnity(int level) {
    unity = level > minimum() && level < maximum() ? level : 0;
    update();
}
double Slider::position() const {
    if (maximum() <= minimum())
        return 0;
    if (!unity)
        return double(value() - minimum()) / (maximum() - minimum());
    if (value() <= unity)
        return .5 * (value() - minimum()) / (unity - minimum());
    // Keep normal levels on the left half even when the player allows tenfold gain.
    return .5 + .5 * std::log(double(value()) / unity) / std::log(double(maximum()) / unity);
}
void Slider::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto colors = palette();
    const double y = height() / 2., wide = qMax(1, width() - 2 * inset);
    const double amount = wide * position();
    const auto track = colors.mid().color();
    const auto active = colors.highlight().color();
    const auto knob = colors.windowText().color();
    drawBox(p, {inset, y - 2, wide, 4}, track, 2);
    if (amount > 0)
        drawBox(p, {inset, y - 2, amount, 4}, active, 2);
    if (unity)
        p.fillRect(QRectF(inset + wide / 2 - 1, y - 5, 2, 10), colors.midlight());
    const QPointF at(inset + amount, y);
    if (hasFocus()) {
        p.setPen(QPen(active, iconLine));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(at, inset - 1, inset - 1);
    }
    drawDot(p, at, isSliderDown() ? 6 : 7, knob);
}
void Slider::follow(double x) {
    const auto wide = qMax(1, width() - 2 * inset);
    const auto fraction = std::clamp((x - inset) / wide, 0., 1.);
    if (!unity)
        setValue(minimum() + qRound(fraction * (maximum() - minimum())));
    else if (std::abs(x - width() / 2.) <= iconLine)
        setValue(unity);
    else if (fraction < .5)
        setValue(minimum() + qRound(2 * fraction * (unity - minimum())));
    else
        setValue(qRound(unity * std::pow(double(maximum()) / unity, 2 * fraction - 1)));
}
void Slider::wheelEvent(QWheelEvent* event) {
    event->ignore();
}
void Slider::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        setSliderDown(true);
        update();
        follow(event->position().x());
    }
}
void Slider::mouseMoveEvent(QMouseEvent* event) {
    if (isSliderDown())
        follow(event->position().x());
}
void Slider::mouseReleaseEvent(QMouseEvent*) {
    setSliderDown(false);
    update();
}
} // namespace look
