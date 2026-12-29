#include "message.h"
#include "desktop.h"
#include "notice.h"
#include <QApplication>
#include <QKeyEvent>
#include <QTimer>

namespace shutter {
using namespace look;

void placeCard(Surface& surface, QSize size, int margin) {
    const auto all = rooms();
    const auto at = pointer();
    int room = 0;
    for (int i = 0; at && i < all.size(); ++i)
        if (all[i].area.contains(*at))
            room = i;
    QRect box({}, size + QSize(2 * margin, 2 * margin));
    box.moveBottomRight(all[room].usable.bottomRight() -
                        QPoint(cardMargin - margin, cardMargin - margin));
    surface.place(screenOf(all[room]), box);
}

Message::Message(const QString& glyph, const QString& title, const QString& text,
                 const QList<Action>& actions)
    : Surface("solar-message", Pointer), glyph(glyph), title(title), text(text) {
    setAccessibleName(title);
    setAccessibleDescription(text);
    constexpr int wide = 440;
    body = QRect(57, 58, wide - 77, 0);
    body.setHeight(QFontMetricsF(textFont(look::text, thin))
                       .boundingRect(QRectF(0, 0, body.width(), 400), Qt::TextWordWrap, text)
                       .toAlignedRect()
                       .height() +
                   4);
    const int margin = translucent() ? castPlate : 0;
    card = QRect(margin, margin, wide, body.bottom() + (actions.isEmpty() ? 22 : 82));
    body.translate(margin, margin);
    auto* close = new Tap(this, "Close", [](QPainter& p, const Tap& tap) {
        const double sink = tap.back(p);
        drawIcon(p, "close", QRectF(tap.rect()).center() + QPointF(0, sink), 20, muted);
    });
    close->setGeometry(card.right() - 48, card.top() + 14, 36, 36);
    connect(close, &QAbstractButton::clicked, this, &QWidget::close);
    int right = card.right() - 20;
    for (const auto& action : actions) {
        auto* tap = Tap::action(this, action.name, action.glyph, action.kind);
        const int w = int(textWidth(action.name, look::text, main)) + (action.glyph.isEmpty() ? 36 : 64);
        tap->setGeometry(right - w + 1, card.bottom() - 62, w, 44);
        tap->radius = 11;
        right -= w + 10;
        connect(tap, &QAbstractButton::clicked, this, [this, run = action.run] {
            run();
            this->close();
        });
    }
    new Ring(this);
    placeCard(*this, card.size(), margin);
    if (margin)
        accept(card);
}
void Message::say(const QString& glyph, const QString& title, const QString& text,
                  const QList<Action>& actions, std::function<void()> closed) {
    if (Surface::placeable()) {
        auto* card = new Message(glyph, title, text, actions);
        card->closed = std::move(closed);
        return card->show();
    }
    QList<Notice::Action> offered;
    for (const auto& action : actions)
        offered << Notice::Action{action.name, [run = action.run, closed] {
                                      run();
                                      closed();
                                  }};
    auto* notice = new Notice(qApp, title, text, offered);
    connect(notice, &Notice::dismissed, qApp, closed);
    notice->show();
}
void Message::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    drawPlate(p, card, 18, panel, card.left());
    const QPointF at = card.topLeft();
    drawIcon(p, glyph, at + QPointF(34, 32), 24, glyph == "error" ? caution : glyph == "warning" ? amber : blue);
    drawText(p, at + QPointF(57, 32), fitted(title, look::title, heavy, card.width() - 120), look::title, ink,
             heavy);
    p.setFont(textFont(look::text, thin));
    p.setPen(muted);
    p.drawText(QRectF(body), Qt::TextWordWrap, text);
}
void Message::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape)
        close();
}
void Message::closeEvent(QCloseEvent*) {
    if (closed)
        QTimer::singleShot(0, qApp, closed);
}
} // namespace shutter
