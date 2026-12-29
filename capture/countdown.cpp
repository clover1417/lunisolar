#include "countdown.h"
#include "kit.h"
#include <QKeyEvent>

namespace shutter {
using namespace look;

Countdown::Countdown(QScreen* screen, const QRect& area, const QString& about)
    : Surface("solar-countdown", Keys), subject(area.translated(-screen->geometry().topLeft())),
      about(about) {
    const QRect whole({}, screen->geometry().size());
    place(screen, screen->geometry());
    setAccessibleName("Recording starts soon");
    dial = (subject.isEmpty() ? whole : subject & whole).center();
    const auto available = whole.adjusted(slimGap, slimGap, -slimGap, -slimGap);
    bar = QRect({}, countBar.boundedTo(available.size()));
    bar.moveCenter(dial);
    bar.moveLeft(qBound(available.left(), bar.x(), available.right() + 1 - bar.width()));
    bar.moveTop(qBound(available.top(), bar.y(), available.bottom() + 1 - bar.height()));
    dial = {bar.center().x(), bar.top() + barGap + countDial / 2};
    const auto action = [this](const QString& label, const QString& key, const QColor& color) {
        auto* button = new Tap(this, label, [key, color](QPainter& p, const Tap& tap) {
            const auto y = tap.height() / 2. + tap.back(p);
            const auto keyWidth = textWidth(key, tiny, thin);
            const auto name = fitted(tap.text(), small, bold, tap.width() - barGap - keyWidth);
            const auto width = textWidth(name, small, bold);
            const auto x = (tap.width() - width - barGap - keyWidth) / 2;
            drawText(p, {x, y}, name, small, tap.isEnabled() ? color : quiet, bold);
            drawText(p, {x + width + barGap, y}, key, tiny, muted, thin);
        });
        button->setAccessibleDescription(key);
        button->radius = 0;
        return button;
    };
    cancel = action("Cancel", "Esc", ink);
    now = action("Start now", "Enter", blue);
    const int width = (bar.width() - 3 * barGap) / 2;
    const int top = bar.bottom() + 1 - barGap - countKey.height();
    cancel->setGeometry(bar.left() + barGap, top, width, countKey.height());
    now->setGeometry(cancel->geometry().right() + 1 + barGap, top, width, countKey.height());
    new Ring(this);
    connect(cancel, &QAbstractButton::clicked, this, &Countdown::cancelled);
    connect(now, &QAbstractButton::clicked, this, &Countdown::done);
    tick.setTimerType(Qt::PreciseTimer);
    connect(&tick, &QTimer::timeout, this, [this] {
        if (clock.elapsed() < length)
            return update();
        tick.stop();
        emit done();
    });
}
void Countdown::wait() {
    length = 0;
    now->setEnabled(false);
    show();
}
void Countdown::start(int seconds) {
    length = seconds * 1000;
    now->setEnabled(true);
    clock.start();
    tick.start(33);
    show();
    now->setFocus(Qt::OtherFocusReason);
    update();
}
void Countdown::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape)
        emit cancelled();
    else if (now->isEnabled() && !event->isAutoRepeat() &&
             (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter ||
              event->key() == Qt::Key_Space))
        emit done();
}
void Countdown::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(rect(), Qt::transparent);
    if (cleared())
        return;
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    p.setRenderHint(QPainter::Antialiasing);
    if (!subject.isEmpty() && !subject.contains(rect())) {
        p.setClipRegion(QRegion(rect()).subtracted(subject));
        auto mask = shade;
        mask.setAlphaF(.58);
        p.fillRect(rect(), mask);
        p.setClipping(false);
        drawBox(p, QRectF(subject), Qt::transparent, 0, ink, 1);
    }
    const double part = length ? std::min(1., double(clock.elapsed()) / length) : 0;
    const int left = length ? std::max(1, int(std::ceil((length - clock.elapsed()) / 1000.))) : 0;
    p.fillRect(bar, panel);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(line, 3));
    p.drawEllipse(dial, countDial / 2, countDial / 2);
    p.setPen(QPen(blue, 3, Qt::SolidLine, Qt::RoundCap));
    const QRect circle(dial - QPoint(countDial / 2, countDial / 2), QSize(countDial, countDial));
    p.drawArc(circle, 90 * 16, -int(360 * 16 * (1 - part)));
    drawText(p, dial, length ? QString::number(left) : QString("…"), 2 * small, ink, bold,
             Qt::AlignHCenter);
    drawText(p, dial + QPoint(0, countDial / 2 + countGap),
             fitted(about, text, firm, bar.width() - 2 * barGap), text, ink, firm, Qt::AlignHCenter);
}
} // namespace shutter
