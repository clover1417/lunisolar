#include "selection.h"
#include "../gui/insight.h"
#include "../gui/lens.h"
#include "delivery.h"
#include "desktop.h"
#include "markup.h"
#include "kit.h"
#include "preferences.h"
#include "recordpanel.h"
#include "surface.h"
#include <QLineEdit>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#ifdef HAVE_XCB
#include <xcb/xcb.h>
#endif
#include <QAccessible>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDir>
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QScreen>
#include <QSet>
#include <QStyle>
#include <QStyleHints>
#include <QTemporaryFile>
#include <QTextEdit>
#include <QTimer>
#include <QWindow>
#include <QtConcurrentRun>
#include <cmath>

namespace shutter {
namespace {
QPoint clampPoint(QPoint p, QRect area) {
    return {qBound(area.left(), p.x(), area.right()), qBound(area.top(), p.y(), area.bottom())};
}
QRect clampBox(QRect box, QRect bounds) {
    if (box.left() < bounds.left())
        box.moveLeft(bounds.left());
    if (box.top() < bounds.top())
        box.moveTop(bounds.top());
    if (box.right() > bounds.right())
        box.moveRight(bounds.right());
    if (box.bottom() > bounds.bottom())
        box.moveBottom(bounds.bottom());
    return box;
}
const auto accent = Implements::accent;

void shade(QPainter& p, QPointF origin, qreal w, qreal h, int strength) {
    p.save();
    p.translate(origin);
    p.scale(w, h);
    QRadialGradient falloff(0, 0, 1);
    falloff.setColorAt(0, QColor(3, 7, 13, strength));
    falloff.setColorAt(.57, QColor(3, 7, 13, strength * 4 / 5));
    falloff.setColorAt(1, QColor(3, 7, 13, 0));
    p.setBrush(falloff);
    p.setPen(Qt::NoPen);
    p.drawEllipse(QPointF(), 1, 1);
    p.restore();
}

int snapBoundary(const Frame& frame, const QList<QRect>& windows, QRect box, int pos, bool vertical,
                 bool& snapped) {
    const QRect area = frame.display.area;
    auto pixel = [&](int x, int y) {
        const QPoint pt = vertical ? QPoint(x, y) : QPoint(y, x);
        return frame.image.pixel(
            qFloor(double(pt.x() - area.left()) * frame.image.width() / area.width()),
            qFloor(double(pt.y() - area.top()) * frame.image.height() / area.height()));
    };
    const int low = vertical ? area.left() : area.top(),
              high = vertical ? area.right() + 1 : area.bottom() + 1;
    const int start = vertical ? box.top() : box.left(), span = vertical ? box.height() : box.width();
    if (pos < low - 6 || pos > high + 6 || span < 12)
        return pos;
    int best = 7, candidate = pos;
    for (const QRect& window : windows) {
        const int from = vertical ? window.top() : window.left();
        const int until = vertical ? window.bottom() + 1 : window.right() + 1;
        if (qMin(start + span, until) - qMax(start, from) < qMin(32, span / 2))
            continue;
        const int near = vertical ? window.left() : window.top();
        const int far = vertical ? window.right() + 1 : window.bottom() + 1;
        for (int edge : {near, far}) {
            if (edge >= low && edge <= high && qAbs(pos - edge) < best) {
                candidate = edge;
                best = qAbs(pos - edge);
            }
        }
    }
    if (best <= 6) {
        snapped = true;
        return candidate;
    }
    for (int offset = 0; offset <= 6; offset++)
        for (int x : {pos - offset, pos + offset}) {
            if (x < low || x > high)
                continue;
            int hits = 0;
            if (x != low && x != high)
                for (int i = 0; i < 16; i++) {
                    int y = start + (2 * i + 1) * span / 32;
                    if (y < (vertical ? area.top() : area.left()) ||
                        y > (vertical ? area.bottom() : area.right()))
                        continue;
                    const QRgb a = pixel(x - 1, y), b = pixel(x, y);
                    if (std::max({qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b)),
                                  qAbs(qBlue(a) - qBlue(b))}) >= 34)
                        hits++;
                }
            if (x == low || x == high || hits >= 11) {
                snapped = true;
                return x;
            }
        }
    return pos;
}
} // namespace

class Selection::Pane final : public QWidget {
    Selection& session;
    const Frame& frame;
    QPoint pixel;
    qreal opacity = 1.0;
    struct Action {
        QString id, label;
        QRect rect;
    };
    QList<Action> actions;
    QString hover, down;
    QTimer tipDelay;
    QPointF textStart;
    QElapsedTimer textClick;
    int clicks = 0, pressedLink = -1;
    bool textDragged = false;
    QPointer<QWidget> previousFocus;
    qreal controls = 1;
    QTimer animation;
    QElapsedTimer intro, tools, hoverTime, textFade, spin;
    qreal dim = 1;
    bool animate = false;
    void startMotion(QElapsedTimer& track) {
        if (!animate)
            return;
        track.start();
        if (!animation.isActive())
            animation.start(qMax(1, qFloor(1000. / qMax(30., screen()->refreshRate()))));
        advance();
    }
    void advance() {
        auto ease = [](QElapsedTimer& t, int duration, bool cubic = true) {
            if (!t.isValid())
                return 1.;
            auto remaining = 1. - t.elapsed() / qreal(duration);
            if (remaining <= 0) {
                t.invalidate();
                return 1.;
            }
            return 1. - remaining * remaining * (cubic ? remaining : 1.);
        };
        opacity = ease(intro, 180);
        controls = ease(tools, 145);
        warmth = ease(hoverTime, 90, false);
        dim = ease(textFade, 120);
        if (!session.searching() && !(session.reading && session.words.reading()))
            spin.invalidate();
        if (!intro.isValid() && !tools.isValid() && !hoverTime.isValid() && !textFade.isValid() &&
            !spin.isValid())
            animation.stop();
        update();
    }
    void spinner(QPainter& p, QPointF at, qreal radius) {
        p.save();
        p.setPen(QPen(QColor("#7bd2ff"), radius * .3, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        const auto turn = spin.isValid() ? (spin.elapsed() % 900) * 360 * 16 / 900 : 0;
        p.drawArc(QRectF(at - QPointF(radius, radius), QSizeF(radius * 2, radius * 2)), -turn, 270 * 16);
        p.restore();
    }
    void announce(const QString& message) {
        if (accessibleDescription() == message)
            return;
        setAccessibleDescription(message);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        if (!message.isEmpty()) {
            QAccessibleAnnouncementEvent event(this, message);
            QAccessible::updateAccessibility(&event);
        }
#endif
    }
    bool keyboard = false, sampling = false, optionsOpen = false;
    bool relayingChild = false;
    friend class Selection;
    bool windowMode = false;
    bool overlay = false;
    QString pressed;
    QWidget* preferences() const {
        auto* prefs = findChild<QWidget*>("preferences");
        return prefs && prefs->isVisible() ? prefs : nullptr;
    }
    Markup* inspector = nullptr;
    QRectF dragCanvas;
    QRectF nativeCanvas() const {
        const QSizeF size = frame.display.x11Scale ? QSizeF(frame.image.size()) / frame.display.x11Scale
                                                   : QSizeF(this->size());
        return QRectF(QPointF{}, size);
    }
    QRect mapBox(QRect region, const QRectF& canvas) const {
        const auto& area = frame.display.area;
        QTransform map;
        map.translate(canvas.x(), canvas.y());
        map.scale(canvas.width() / area.width(), canvas.height() / area.height());
        return map.mapRect(region.translated(-area.topLeft()));
    }
    QRect localBox() const {
        return mapBox(session.box, nativeCanvas());
    }
    QRectF canvas() const {
        if (!dragCanvas.isEmpty())
            return dragCanvas;
        const auto source = nativeCanvas();
        if (!session.chosen || session.hidden || sampling || session.panes.size() != 1)
            return source;
        const int side = session.enabledInk ? railWidth() : 0;
        QRectF room = QRectF(rect()).adjusted(
            (railRight() ? 0 : side) + 8, (headLow() ? 0 : headerHeight()) + 8,
            -(railRight() ? side : 0) - 8, -(headLow() ? headerHeight() : 0) - 8);
        if (inspector && (inspector->isVisible() || (session.reading && optionsOpen))) {
            if (railRight())
                room.setRight(inspector->x() - 8);
            else
                room.setLeft(inspector->geometry().right() + 8);
        }
        if (room.contains(localBox()) || room.width() < 100 || room.height() < 100)
            return source;
        const auto fitted = source.size().scaled(room.size(), Qt::KeepAspectRatio);
        return QRectF(room.center() - QPointF(fitted.width() / 2, fitted.height() / 2), fitted);
    }
    bool railRight() const {
        const auto box = localBox();
        return box.left() < railWidth() + 246 && width() - box.right() - 1 > box.left();
    }
    int railWidth() const {
        return width() < 720 ? 44 : 56;
    }
    int headerHeight() const {
        return ModeTabs::height;
    }
    bool headLow() const {
        const auto box = localBox();
        return session.chosen && box.top() < headerHeight() + 8 &&
               height() - box.bottom() > headerHeight() + 8;
    }
    bool overHeader() const {
        return session.adjust && (!session.hidden || session.reading) &&
               (headLow() ? pointer.y() >= height() - headerHeight() : pointer.y() < headerHeight());
    }
    void showOptions(bool open) {
        optionsOpen = open;
        if (!open) {
            if (inspector)
                inspector->hide();
            if (entry)
                entry->setFocus();
            else
                setFocus();
        }
        refreshOptions();
    }
    void refreshOptions() {
        const bool show = optionsOpen && !session.hidden && session.active == this &&
                          session.drawable() && !panel && !sampling &&
                          !session.dragging && !session.reading;
        if (!show) {
            if (inspector)
                inspector->hide();
            return;
        }
        if (!inspector) {
            inspector = new Markup(this, session.board, animate);
            inspector->installEventFilter(this);
            inspector->sample = [this] { choose("picker"); };
        }
        const int span = qMin(230, width() - railWidth() - 12);
        inspector->place({railRight() ? width() - railWidth() - span : railWidth(),
                          headLow() ? 0 : headerHeight(), span, height() - headerHeight()});
        inspector->show();
        inspector->raise();
    }
    QRect underPointer() const {
        for (auto box : std::as_const(session.windows))
            if (box.contains(session.point))
                return box.intersected(session.scene.bounds());
        return {};
    }
    void selectBox(QRect box) {
        if (box.isEmpty())
            return;
        windowMode = false;
        session.box = box;
        session.chosen = true;
        session.board.use("select");
        session.board.deselect();
        showOptions(false);
        enter({});
        session.changed();
        startMotion(tools);
    }
    QPointF pagePoint() const {
        const auto box = mapBox(session.box, canvas());
        auto pos = pointer - box.topLeft();
        return {pos.x() * session.textSize.width() / qMax(1, box.width()),
                pos.y() * session.textSize.height() / qMax(1, box.height())};
    }
    qreal textReach() const {
        return 5. * session.textSize.width() / qMax(1, mapBox(session.box, canvas()).width());
    }
    bool overPage() const {
        return !overHeader() && QRectF(mapBox(session.box, canvas())).contains(pointer);
    }
    int linkUnderPointer() const {
        if (!overPage())
            return -1;
        return session.words.targetAt(pagePoint(), textReach());
    }
    QTextEdit* entry = nullptr;
    bool relaying = false, stale = false;
    QPointF pointer;
    qreal scale() const {
        return canvas().width() / frame.display.area.width();
    }
    QPointF world(QPointF pos) const {
        const auto view = canvas();
        const auto area = frame.display.area;
        const auto local = pos - view.topLeft();
        return area.topLeft() + QPointF(local.x() * area.width() / view.width(),
                                        local.y() * area.height() / view.height());
    }
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == inspector && event->type() == QEvent::Enter) {
            enter({});
            session.board.leave();
        }
        if (watched == entry && event->type() == QEvent::KeyPress) {
            const auto* key = static_cast<QKeyEvent*>(event);
            const bool enter = key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter;
            if (key->key() == Qt::Key_Escape || (enter && key->modifiers() & Qt::ControlModifier)) {
                session.board.finish(true);
                event->accept();
                return true;
            }
        }
        return QWidget::eventFilter(watched, event);
    }
    void placeEntry() {
        const auto& text = *session.board.entry();
        const qreal unit = scale();
        const auto font = Edit::face(qRound(text.width * unit));
        if (entry->font() != font)
            entry->setFont(font);
        QPalette colors;
        colors.setColor(QPalette::Base, Qt::transparent);
        colors.setColor(QPalette::Highlight, accent);
        colors.setColor(QPalette::Text, text.color);
        colors.setColor(QPalette::PlaceholderText, [ink = text.color]() mutable {
            ink.setAlpha(ink.alpha() / 2);
            return ink;
        }());
        if (entry->palette() != colors)
            entry->setPalette(colors);
        const auto box = text.box();
        const qreal wrap = text.wrapped ? box.width() * unit + 1 : -1;
        entry->document()->setTextWidth(wrap);
        const auto content = entry->document()->size();
        const int hint = entry->document()->isEmpty()
                             ? QFontMetrics(font).horizontalAdvance(entry->placeholderText())
                             : 0;
        const QSize size(qMax(hint, qCeil(content.width())) + 4, qCeil(content.height()) + 2);
        const auto corner =
            text.angle ? box.center() - QPointF(box.width(), box.height()) / 2 : box.topLeft();
        entry->setGeometry(QRect(
            (canvas().topLeft() + (corner - frame.display.area.topLeft()) * unit).toPoint(), size));
    }

  public:
    void restyle() {
        stale = true;
        refreshOptions();
        update();
    }
    void write(bool here) {
        const auto* text = here ? session.board.entry() : nullptr;
        if (!text) {
            if (auto* field = std::exchange(entry, nullptr)) {
                field->hide();
                field->deleteLater();
                setFocus();
            }
            return;
        }
        if (!entry) {
            entry = new QTextEdit(this);
            entry->setFrameShape(QFrame::NoFrame);
            entry->setAcceptRichText(false);
            entry->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            entry->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            entry->setLineWrapMode(text->wrapped ? QTextEdit::WidgetWidth : QTextEdit::NoWrap);
            entry->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
            entry->document()->setDocumentMargin(0);
            entry->setPlaceholderText("Add text");
            entry->setCursorWidth(2);
            entry->viewport()->setAutoFillBackground(false);
            entry->setPlainText(text->label);
            entry->moveCursor(QTextCursor::End);
            entry->installEventFilter(this);
            connect(entry, &QTextEdit::textChanged, this,
                    [this] { session.board.type(entry->toPlainText()); });
            placeEntry();
            entry->show();
            entry->setFocus();
        }
        placeEntry();
        update();
    }

  private:
    qreal warmth = 1;
    bool onRail(const QRect& area) const {
        return !area.isEmpty() && (area.left() == 0 || area.right() == width() - 1);
    }
    void enter(const QString& id, bool viaTab = false) {
        if (id == hover && keyboard == viaTab)
            return;
        keyboard = viaTab;
        hover = id;
        tipDelay.stop();
        if (!id.isEmpty()) {
            startMotion(hoverTime);
            for (const auto& action : std::as_const(actions)) {
                if (action.id != id)
                    continue;
                if (keyboard)
                    setAccessibleName(action.label);
                else
                    tipDelay.start(onRail(action.rect) ? 75 : 300);
                break;
            }
        }
        update();
    }
    bool event(QEvent* event) override {
        // Qt also moves focus when an inspector is rebuilt. Only explicit Tab presses
        // should move the highlight among the painted capture controls.
        if (event->type() != QEvent::KeyPress || entry || session.recorder ||
            (session.active && session.active->preferences()) || session.dragging || !session.adjust)
            return QWidget::event(event);
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() != Qt::Key_Tab && key->key() != Qt::Key_Backtab)
            return QWidget::event(event);
        const bool next = key->key() == Qt::Key_Tab && !(key->modifiers() & Qt::ShiftModifier);
        auto pane = session.active ? session.active : this;
        QStringList ids;
        for (const auto& action : std::as_const(pane->actions))
            ids.append(action.id);
        if (ids.isEmpty())
            return QWidget::event(event);
        int index = pane->keyboard ? ids.indexOf(pane->hover) : -1;
        int start = index < 0 ? (next ? 0 : ids.size() - 1) : index + (next ? 1 : -1);
        auto* inspector = pane->inspector;
        auto* focus = pane->focusWidget();
        const bool inside = focus && inspector && inspector->isAncestorOf(focus);
        if (inspector && inspector->isVisible() && (inside || start < 0 || start >= ids.size())) {
            auto* step = inside ? focus : static_cast<QWidget*>(pane);
            for (;;) {
                step = next ? step->nextInFocusChain() : step->previousInFocusChain();
                if (step == pane || step == focus)
                    break;
                if (inspector->isAncestorOf(step) && step->isVisible() && step->isEnabled() &&
                    (step->focusPolicy() & Qt::TabFocus)) {
                    pane->enter({});
                    step->setFocus(next ? Qt::TabFocusReason : Qt::BacktabFocusReason);
                    inspector->ensureWidgetVisible(step);
                    return true;
                }
            }
        }
        pane->setFocus(next ? Qt::TabFocusReason : Qt::BacktabFocusReason);
        pane->enter(ids[(start + ids.size()) % ids.size()], true);
        return true;
    }
    Qt::Edges hit() const {
        const auto b = session.box;
        const auto p = session.point;
        int n = qRound(8 / scale());
        if (!session.chosen || !b.adjusted(-n, -n, n, n).contains(p))
            return {};
        if (session.board.tool() != "select") {
            const auto near = [n](int at, int low, int high, bool middle) {
                return qAbs(at - low) <= n || qAbs(at - high) <= n ||
                       (middle && qAbs(at - (low + high) / 2) <= n);
            };
            const bool roomy = b.width() * scale() > 85 && b.height() * scale() > 85;
            if (!near(p.x(), b.left(), b.right(), roomy) || !near(p.y(), b.top(), b.bottom(), roomy))
                return {};
        }
        Qt::Edges e;
        if (qAbs(b.left() - p.x()) <= n && p.x() <= b.center().x())
            e |= Qt::LeftEdge;
        else if (qAbs(b.right() - p.x()) <= n)
            e |= Qt::RightEdge;
        if (qAbs(b.top() - p.y()) <= n && p.y() <= b.center().y())
            e |= Qt::TopEdge;
        else if (qAbs(b.bottom() - p.y()) <= n)
            e |= Qt::BottomEdge;
        return e;
    }
    QPointer<RecordPanel> panel, outgoing;
    ModeTabs header;
    QVariantAnimation switching;
    qreal reveal = 0;

    void positionMode(qreal progress) {
        reveal = progress;
        if (panel)
            panel->reveal(progress);
        else if (outgoing) {
            outgoing->reveal(progress);
            if (progress <= 0) {
                outgoing->hide();
                outgoing->deleteLater();
                outgoing = nullptr;
            }
        }
        update();
    }
    void switchMode(qreal target) {
        switching.stop();
        if (!animate || qFuzzyCompare(reveal, target))
            return positionMode(target);
        positionMode(reveal);
        const QSignalBlocker hold(&switching);
        switching.setStartValue(reveal);
        switching.setEndValue(target);
        switching.setDuration(qMax(1, qRound(look::slide * qAbs(target - reveal))));
        switching.start();
    }
    QString recordTip;
    bool recordEnabled() const {
        return session.adjust &&
               (qgetenv("SOLAR_OVERLAY_RECORD") == "1" || qgetenv("SOLAR_OPEN_RECORD") == "1");
    }
    int tabs(QPainter& p, int left, int right, int y) {
        if (!recordEnabled() || session.dragging)
            return left;
        const bool compact = width() < 960 || right - left < 370;
        const int half = compact ? (width() < 600 ? 36 : ModeTabs::compact) : ModeTabs::wide;
        const bool single = right - left < half * 2;
        if (single && right - left < half)
            return left;
        int center = width() / 2;
        if (session.chosen && compact)
            center = left + half + (width() < 600 ? 4 : 8);
        else if (session.chosen && session.enabledSearch)
            center = qMin(center, right - half - 132);
        center = single ? left : qBound(left + half, center, right - half);
        header = {center, y, half, single};
        const QRect hit = header.hit(true);
        header.paint(p, false, hover == "record", reveal);
        if (recordTip.isEmpty()) {
            const auto key = keys().record;
            recordTip = "Record screen   " + (key.isEmpty() ? "Ctrl+R" : key);
        }
        actions.append({"record", recordTip, hit});
        return center + half;
    }

  public:
    void openRecorder() {
        if (session.recorder || !recordEnabled())
            return;
        session.stopSearch();
        session.leaveText();
        session.recorder = this;
        session.board.finish(true);
        showOptions(false);
        if (outgoing) {
            outgoing->hide();
            outgoing->deleteLater();
            outgoing = nullptr;
        }
        auto* rec = new RecordPanel(this, frame, session.chosen ? session.box : QRect{}, animate, header);
        panel = rec;
        rec->cancel = [this] { session.cancel(); };
        rec->back = [this](QRect box) {
            if (!box.isEmpty() && box != session.box) {
                session.box = box;
                session.chosen = true;
                session.changed();
            }
            outgoing = panel;
            outgoing->retire();
            panel = nullptr;
            session.recorder = nullptr;
            enter({});
            setFocus();
            switchMode(0);
            session.update();
        };
        rec->snap = [this](QRect box, int pos, bool vertical) {
            bool snapped = false;
            return snapBoundary(frame, session.windows, box, pos, vertical, snapped);
        };
        rec->launch = [this](QStringList args) {
            for (auto pane : session.panes)
                if (pane)
                    pane->hide();
            QTimer::singleShot(135, this, [this, args] {
                if (!Delivery::detach(Delivery::cli(), args)) {
                    for (auto pane : session.panes)
                        if (pane)
                            pane->present();
                    if (qApp->platformName() == "xcb" && !session.panes.isEmpty())
                        session.panes.front()->grabKeys();
                    if (panel)
                        panel->back(session.box);
                    session.say("Unable to start recording");
                    return;
                }
                session.finish({}, {}, Result::Search);
            });
        };
        switchMode(1);
        rec->show();
        rec->setFocus();
    }

  private:
    void choose(const QString& id, bool shortcut = false) {
        auto& board = session.board;
        if (id == "record")
            return openRecorder();
        if (id == "prefs") {
            enter({});
            session.active = this;
            openPreferences(this, "Screenshots", keys().list());
            return;
        }
        if (id == "screen")
            return selectBox(frame.display.area);
        if (id == "window" || id == "region") {
            windowMode = id == "window" && !windowMode;
            update();
            return;
        }
        if (id == "read")
            return session.readText();
        if (id == "closeText")
            return session.leaveText();
        if (id.startsWith("link:")) {
            session.words.activate(id.mid(5).toInt());
            return;
        }
        if (id == "selectText")
            return session.words.selectAll();
        if (id == "copyText")
            return session.words.copy();
        if (id == "translate")
            return session.words.translate();
        if (id == "lookup")
            return session.words.search();
        if (id == "picker") {
            if (!session.enabledInk || !board.style().inked)
                return;
            if (!inspector && !session.hidden)
                showOptions(true);
            sampling = true;
            enter({});
            refreshOptions();
            update();
            return;
        }
        if (id == "copy")
            return session.confirm(Result::Copy);
        if (id == "search")
            return session.search();
        if (id == "save")
            return session.confirm();
        if (id == "cancel")
            return session.cancel();
        if (id == "qr") {
            if (!session.link.isEmpty() && QDesktopServices::openUrl(session.link) &&
                session.doc.marks().isEmpty())
                session.cancel();
            return;
        }
        if (id == "undo" || id == "redo")
            return session.history(id == "undo");
        if (id == "color") {
            if (!session.enabledInk)
                return;
            if (board.tool() == "select" && !board.count())
                board.use("pen");
            showOptions(true);
            if (inspector)
                inspector->editHex();
            return;
        }
        if (id == "properties")
            return showOptions(!optionsOpen);
        if (!session.enabledInk || id.isEmpty())
            return;
        const auto tool = board.latest(id);
        const bool same = id == Implements::family(board.tool()) || id == board.tool();
        if (same && (id != "select" || board.count())) {
            showOptions(!optionsOpen);
            return;
        }
        board.use(tool);
        showOptions(tool != "select" && (!shortcut || optionsOpen || id == "shapes"));
        session.update();
    }
    void highlight(QPainter& p, const QString& id, QRect hit) {
        if (id != hover)
            return;
        p.save();
        p.setPen(keyboard ? QPen(accent, 1.5) : QPen(Qt::NoPen));
        p.setBrush(QColor(255, 255, 255, qRound((down == id ? 26 : 15) * warmth)));
        p.drawRect(hit.adjusted(2, 2, -2, -2));
        p.restore();
    }
    void toolbar(QPainter& p) {
        actions.clear();
        if ((session.hidden && !session.reading) || !session.adjust || session.picking ||
            session.dragging || sampling ||
            session.recorder)
            return;
        p.save();
        p.setOpacity(controls);
        const auto& board = session.board;
        const bool chosen = session.chosen;
        const bool compact = width() < 960, narrow = width() < 600;
        const int tall = headerHeight(), y = headLow() ? height() - tall : 0;
        const QColor surface("#181c20"), paper("#edf2f7"), muted("#929fad"), primary("#7bd2ff");
        auto font = p.font();
        font.setWeight(QFont::DemiBold);
        font.setPixelSize(session.reading || !compact ? 15 : 14);
        p.setFont(font);
        p.save();
        if (session.chosen)
            p.setClipRegion(QRegion(rect()).subtracted(mapBox(session.box, canvas())));
        ModeTabs::shade(p, size(), headLow());
        p.restore();
        int left = narrow ? 4 : 8, right = width() - 8;
        auto control = [&](const QString& id, const QString& glyph, const QString& title,
                           const QString& tip, int span, bool fromLeft = false, bool lit = false,
                           bool enabled = true) {
            const QRect r(fromLeft ? left : right - span, y + 8, span, 40);
            if (fromLeft)
                left += span;
            else
                right -= span;
            if (enabled) {
                actions.append({id, tip, r});
                highlight(p, id, r);
            }
            const bool hot = enabled && id == hover;
            const auto tone = !enabled ? muted : hot || lit ? primary : paper;
            const auto center = QRectF(r).center();
            const int labelWidth = p.fontMetrics().horizontalAdvance(title);
            const int gap = glyph.isEmpty() || title.isEmpty() ? 0 : session.reading ? 8 : 6;
            const int icon = glyph.isEmpty() ? 0 : glyph == "busy" ? 12 : session.reading ? 19 : 17;
            const qreal start = center.x() - (labelWidth + icon + gap) / 2.;
            if (!glyph.isEmpty()) {
                p.save();
                p.translate(start + icon / 2., center.y());
                if (glyph == "busy")
                    spinner(p, {}, 5.12);
                else if (glyph == "prefs")
                    look::drawIcon(p, "settings", {}, 23, tone);
                else {
                    p.scale(icon / 22., icon / 22.);
                    Implements::draw(p, glyph, {}, tone, hot && down != id ? .38 * warmth : 0);
                }
                p.restore();
            }
            if (!title.isEmpty()) {
                p.setPen(glyph == "busy" ? primary : tone);
                p.drawText(QRectF(start + icon + gap, r.y(), labelWidth, r.height()), Qt::AlignCenter,
                           title);
            }
        };
        auto status = [&](const QString& message, int x, int space, const QColor& color) {
            p.setPen(color);
            p.drawText(QRect(x, y, space, tall), Qt::AlignVCenter | Qt::AlignLeft,
                       p.fontMetrics().elidedText(message, Qt::ElideRight, space));
        };
        if (session.reading) {
            const auto& words = session.words;
            const bool ready = words.ready();
            const bool selected = words.selected(), icons = width() < 590;
            control("closeText", "cancel", "", "Close text mode   Esc", 42);
            right -= 4;
            control("copyText", "copyText", selected ? "Copy" : "Copy all text",
                    selected ? "Copy selected text   Ctrl+C" : "Copy all text   Ctrl+C", 145, false,
                    true, ready);
            if (session.enabledSearch) {
                right -= 4;
                control("lookup", "search", icons ? "" : "Search",
                        selected ? "Search selected text" : "Search all text", icons ? 42 : 98, false,
                        false, ready);
            }
            right -= 4;
            control("translate", "translate", icons ? "" : "Translate",
                    selected ? "Translate selected text" : "Translate all text", icons ? 42 : 117,
                    false, false, ready);
            left = 9;
            if (words.reading()) {
                spinner(p, QPointF(28, y + 28), 6.4);
                status("Reading text…", 45, right - 49, paper);
            } else if (words.failed()) {
                status(right < 210 ? "OCR failed" : "Can't read text", 20, right - 88,
                       QColor("#f9e888"));
                left = qMin(146, right - 64);
                control("read", "", "Retry", "Try reading the text again", 64, true, true);
            } else if (words.empty())
                status("No text found", 20, right - 24, paper);
            else if (words.positioned())
                control("selectText", "read", right < 128 ? "" : "Select all",
                        "Select all text   Ctrl+A", right < 128 ? 42 : 114, true);
        } else {
            const int hit = narrow ? 36 : 40;
            control("cancel", "cancel", "", "Cancel   Esc", 40);
            if (chosen) {
                if (session.enabledInk) {
                    const int history = width() >= 1050 ? 86 : hit;
                    control("undo", "undo", history > hit ? "Undo" : "", "Undo   Ctrl+Z", history, true,
                            false, session.doc.canUndo());
                    control("redo", "redo", history > hit ? "Redo" : "", "Redo   Ctrl+Shift+Z", history,
                            true, false, session.doc.canRedo());
                }
                control("save", compact && !narrow ? "" : "save", narrow ? "" : "Capture",
                        "Save screenshot   Enter",
                        narrow    ? 40
                        : compact ? 80
                                  : 96,
                        false, true);
                if (session.enabledText)
                    control("read", "read", width() < 710 ? "" : "Extract text", "Extract text   Ctrl+T",
                            width() < 710 ? 40 : 118);
                const bool busy = session.searching(), failed = !session.searchError.isEmpty();
                const int slot = narrow    ? (session.link.isEmpty() || failed ? 112 : 84)
                                 : compact ? (failed ? 110 : 82)
                                           : 83;
                if (session.enabledSearch) {
                    if (failed) {
                        control("search", "", "Retry", session.searchError + "   Retry",
                                compact ? 52 : slot, false, true);
                        if (compact) {
                            right -= slot - 52;
                            actions.last().rect.setLeft(right);
                            status(narrow ? "Failed" : "Search failed", right + 5, slot - 60,
                                   QColor("#f9e888"));
                        }
                    } else {
                        const auto tip = session.provider.isEmpty() ? "Send this region to Google Lens"
                                                                    : "Search this image";
                        control("search", busy ? "busy" : "search", "Search", tip, slot, false, false,
                                !busy);
                    }
                }
                control("copy", "copy", width() < 710 ? "" : "Copy", "Copy screenshot   Ctrl+C",
                        width() < 710 ? 40 : 79);
                control("prefs", "prefs", "", "Preferences   Ctrl+,", hit, true);
                if (!session.link.isEmpty() && right - left >= hit) {
                    const bool showName = !compact && right - left >= 190;
                    control("qr", "qr", showName ? "Open QR" : "", "Open " + session.link.host(),
                            showName ? 110 : hit, true, true);
                }
                const int end = tabs(p, left, right, y);
                if (failed && !compact) {
                    const int space = right - end - 12;
                    QString message = session.searchError;
                    if (p.fontMetrics().horizontalAdvance(message) > space)
                        message = session.provider.isEmpty() && space >= 110 ? "Browser failed"
                                  : space < 108                              ? "Failed"
                                                                             : "Search failed";
                    const int size = qMin(space, p.fontMetrics().horizontalAdvance(message));
                    status(message, right - size - 8, size, QColor("#f9e888"));
                }
            } else {
                control("screen", "screen", narrow ? "" : "Screen", "Select the whole screen   Ctrl+A",
                        narrow ? hit : 102, true);
                if (!session.windows.isEmpty())
                    control("window", "window", narrow ? "" : "Window",
                            "Click a window to select it   W", narrow ? hit : 108, true, windowMode);
                control("region", "region", narrow ? "" : "Region", "Drag to select a region",
                        narrow ? hit : 100, true, !windowMode);
                control("prefs", "prefs", "", "Preferences   Ctrl+,", hit, true);
                tabs(p, left, right, y);
            }
        }
        std::sort(actions.begin(), actions.end(),
                  [](const Action& a, const Action& b) { return a.rect.x() < b.rect.x(); });
        if (session.reading) {
            const auto& targets = session.words.page().targets();
            for (int i = 0; i < targets.size(); ++i) {
                const auto& link = targets.at(i);
                const auto label = link.url.isEmpty() ? "Copy QR text: " + link.label
                                                      : "Open " + link.url.toDisplayString();
                actions.append({"link:" + QString::number(i), label, QRect()});
            }
        }
        if (chosen && session.enabledInk && !session.reading) {
            static const QList<QPair<QString, QString>> tools{
                {"select", "Select and move   V"}, {"pen", "Pen   P"},
                {"eraser", "Eraser   E"},          {"highlight", "Highlighter   H"},
                {"lines", "Line and arrow   A"},   {"shapes", "Shapes   S"},
                {"text", "Add text   T"},          {"covers", "Blur, pixelate or black out   U"}};
            const int start = headLow() ? 0 : tall;
            const int w = railWidth(), x = railRight() ? width() - w : 0;
            const auto style = board.style();
            const bool properties = (board.tool() != "select" || board.count()) &&
                                    (style.sized || style.inked || style.strong);
            const int unit = qMin(48, qMax(1, (height() - tall - 20) / (int(tools.size()) + 1)));
            p.fillRect(x, start, w, height() - tall, surface);
            const int divider = railRight() ? x : x + w - 1;
            p.fillRect(divider, start, 1, height() - tall, QColor("#2c3238"));
            const auto family = Implements::family(board.count() ? style.tool : board.tool());
            for (int i = 0; i < tools.size(); ++i) {
                const auto& [id, description] = tools[i];
                const QRect r(x, start + 6 + unit * i, w, unit);
                actions.append({id, description, r});
                highlight(p, id, r.adjusted(4, 0, -4, 0));
                p.save();
                p.translate(r.center());
                const qreal scale = qMin(.95, unit / 35.);
                p.scale(scale, scale);
                const bool hot = hover == id;
                const auto glyph = id == family ? (board.count() ? style.tool : board.tool()) : id;
                const QColor stripe = id == "highlight" ? board.brush(id).ink : QColor{};
                Implements::draw(p, glyph, stripe, hot || id == family ? primary : paper,
                                 hot ? .38 * warmth : 0);
                p.restore();
                if (id == family)
                    p.fillRect(railRight() ? x + w - 3 : x, r.y() + unit / 4, 3, unit / 2, primary);
            }
            if (properties) {
                const int top = start + 6 + unit * int(tools.size());
                const auto size = QString::number(qRound(style.size)) + " px";
                const QRect r(x, top + 5, w, qMin(56, height() - tall - (top - start) - 6));
                const QString label = style.inked ? "Color and size   K" : "Tool properties";
                actions.append({"properties", label, r});
                highlight(p, "properties", r.adjusted(3, 0, -3, 0));
                p.save();
                p.fillRect(x + 10, top, w - 20, 1, QColor("#3d454d"));
                const auto tone = optionsOpen || hover == "properties" ? primary : paper;
                const int cx = x + w / 2, cy = r.center().y() - (r.height() >= 42 ? 8 : 0);
                const auto ink = style.inked ? style.ink : muted;
                p.setPen(QPen(QColor(255, 255, 255, 110), 1));
                p.setBrush(ink);
                p.drawEllipse(QPointF(cx, cy), 10, 10);
                const int direction = railRight() != optionsOpen ? -1 : 1;
                const int edge = cx + 14 * direction;
                p.setPen(QPen(tone, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                p.drawPolyline(QPolygon{{edge, cy - 4}, {edge + direction * 4, cy}, {edge, cy + 4}});
                if (r.height() >= 42 && style.sized) {
                    font.setPixelSize(w > 44 ? 13 : 11);
                    p.setFont(font);
                    p.drawText(QRect(x, cy + 11, w, 18), Qt::AlignCenter, size);
                }
                p.restore();
            }
        }
        for (const auto& a : std::as_const(actions)) {
            if (a.id != hover || a.rect.isEmpty() || session.board.busy() || session.selectingText ||
                (!keyboard && tipDelay.isActive()))
                continue;
            auto face = p.font();
            face.setPixelSize(13);
            p.setFont(face);
            const int span = qMin(width() - 16, p.fontMetrics().horizontalAdvance(a.label) + 22);
            const bool side = onRail(a.rect);
            const int top = side ? a.rect.center().y() - 15 : (headLow() ? y - 36 : y + tall + 6);
            const bool shown = inspector && inspector->isVisible();
            const int leftEdge = shown ? inspector->geometry().right() + 7 : railWidth() + 6;
            const int rightEdge = shown ? inspector->x() - 6 : width() - railWidth() - 6;
            int x = side ? (railRight() ? rightEdge - span : leftEdge) : a.rect.center().x() - span / 2;
            if (shown)
                x = railRight() ? qMin(x, rightEdge - span) : qMax(x, leftEdge);
            const QRect tip = clampBox(QRect(x, top, span, 30), rect().adjusted(4, 4, -4, -4));
            p.setBrush(QColor("#282e34"));
            p.setPen(Qt::NoPen);
            p.drawRoundedRect(tip, 5, 5);
            p.setPen(paper);
            p.drawText(tip, Qt::AlignCenter,
                       p.fontMetrics().elidedText(a.label, Qt::ElideMiddle, tip.width() - 10));
        }
        p.restore();
    }
    void drawWords(QPainter& p, const QRect& box) {
        if (!session.reading || session.textSize.isEmpty())
            return;
        p.save();
        p.setClipRect(box);
        p.translate(box.topLeft());
        p.scale(qreal(box.width()) / session.textSize.width(),
                qreal(box.height()) / session.textSize.height());
        QPointF at(-1e6, -1e6);
        if (session.active == this && !session.selectingText) {
            if (!keyboard && overPage())
                at = pagePoint();
            else if (keyboard && hover.startsWith("link:"))
                at = session.words.page().targets().value(hover.mid(5).toInt()).shape.boundingRect().center();
        }
        p.setOpacity(dim);
        session.words.paint(p, at, textReach());
        p.restore();
    }

  public:
    Pane(Selection& session, const Frame& frame)
        : QWidget(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool |
                               Qt::X11BypassWindowManagerHint),
          session(session), frame(frame) {
        setAttribute(Qt::WA_OpaquePaintEvent);
        if (qApp->platformName() == "xcb")
            setAttribute(Qt::WA_ShowWithoutActivating);
        setWindowTitle("Solar Selection");
        tipDelay.setSingleShot(true);
        connect(&tipDelay, &QTimer::timeout, this, [this] { update(); });
        switching.setEasingCurve(QEasingCurve::OutCubic);
        connect(&switching, &QVariantAnimation::valueChanged, this,
                [this](const QVariant& value) { positionMode(value.toReal()); });
        animation.setTimerType(Qt::PreciseTimer);
        connect(&animation, &QTimer::timeout, this, &Pane::advance);
        setMouseTracking(true);
        setCursor(Qt::CrossCursor);
        setFocusPolicy(Qt::StrongFocus);
        animate = session.motionEnabled && style()->styleHint(QStyle::SH_Widget_Animate);
        for (auto* output : QGuiApplication::screens())
            if (output->name() == frame.display.name) {
                setScreen(output);
                break;
            }
        startMotion(intro);
        QRect geometry = frame.display.area;
        if (frame.display.x11Scale) {
            // Qt rounds logical sizes. Cover the last native row and column even at fractional DPI.
            auto extent = [&](int pixels) {
                const int logical = qRound(pixels / frame.display.x11Scale);
                return logical + (qRound(logical * frame.display.x11Scale) < pixels);
            };
            geometry.setSize({extent(geometry.width()), extent(geometry.height())});
        }
        setGeometry(geometry);
        overlay = qApp->platformName() == "xcb";
        if (session.scene.layered && qApp->platformName() == "wayland") {
            winId();
            overlay = Surface::attachLayer(windowHandle(), "solar-selection", true, true);
        }
    }
    void grabKeys() {
        if (!isVisible())
            return;
        // A separate X11 passive Print grab can still own the keyboard until key-up.
        if (!windowHandle()->setKeyboardGrabEnabled(true)) {
            QTimer::singleShot(16, this, [this] { grabKeys(); });
            return;
        }
        grabKeyboard();
    }
    QColor selectedColor() const {
        return frame.image.pixelColor(pixel);
    }
    void present() {
        if (overlay)
            show();
        else
            showFullScreen();
    }

  protected:
    void aim() {
        if (session.active != this || sampling || session.dragging || session.board.busy() ||
            !session.adjust)
            return;
        if ((inspector && inspector->isVisible() && inspector->underMouse()) || preferences()) {
            enter({});
            return;
        }
        QString over;
        for (const auto& a : std::as_const(actions))
            if (a.rect.contains(pointer.toPoint()))
                over = a.id;
        enter(over);
        if (session.reading) {
            setCursor(!over.isEmpty() || linkUnderPointer() >= 0 ? Qt::PointingHandCursor
                      : overPage()                              ? Qt::IBeamCursor
                                                                : Qt::ArrowCursor);
            return;
        }
        auto& board = session.board;
        if (overHeader() && !session.dragging) {
            board.leave();
            setCursor(over.isEmpty() ? Qt::ArrowCursor : Qt::PointingHandCursor);
            return;
        }
        const auto at = world(pointer);
        const bool drawable = session.drawable() && !session.moving;
        const bool held = drawable && over.isEmpty() && board.holds(at);
        const auto e = held || session.moving ? Qt::Edges{} : hit();
        if (drawable && over.isEmpty() && !e)
            board.hover(at);
        else
            board.leave();
        if (!over.isEmpty())
            setCursor(Qt::PointingHandCursor);
        else if (session.moving && session.chosen)
            setCursor(Qt::SizeAllCursor);
        else if (held)
            setCursor(board.cursor(at, false));
        else if (e == Qt::LeftEdge || e == Qt::RightEdge)
            setCursor(Qt::SizeHorCursor);
        else if (e == Qt::TopEdge || e == Qt::BottomEdge)
            setCursor(Qt::SizeVerCursor);
        else if (e)
            setCursor((e == (Qt::TopEdge | Qt::LeftEdge) || e == (Qt::BottomEdge | Qt::RightEdge))
                          ? Qt::SizeFDiagCursor
                          : Qt::SizeBDiagCursor);
        else if (drawable && (board.tool() != "select" || board.takes(at)))
            brushCursor(at, false);
        else if (session.box.contains(session.point))
            setCursor(drawable && !session.doc.marks().isEmpty() ? Qt::ArrowCursor : Qt::SizeAllCursor);
        else
            setCursor(Qt::CrossCursor);
    }
    void brushCursor(QPointF at, bool down) {
        const auto& board = session.board;
        const auto shape = board.cursor(at, down);
        const bool pen = board.tool() == "pen" || board.tool() == "highlight";
        if (shape == Qt::BlankCursor || (shape == Qt::CrossCursor && pen))
            setCursor(overPage() ? Qt::BlankCursor : Qt::CrossCursor);
        else
            setCursor(shape);
    }
    void motion(QPointF pos) {
        if (session.recorder || (session.active && session.active->preferences()))
            return;
        pointer = pos;
        const QRect bounds = session.scene.bounds();
        const auto area = frame.display.area;
        const auto view = canvas();
        const auto posInView = pos - view.topLeft();
        auto map = [&](QSize size) {
            return QPoint(qFloor(posInView.x() * size.width() / view.width()),
                          qFloor(posInView.y() * size.height() / view.height()));
        };
        const QPoint local =
            frame.display.x11Scale ? (world(pos) - area.topLeft()).toPoint() : map(area.size());
        session.point = clampPoint(area.topLeft() + local, bounds);
        if (session.active != this) {
            auto* last = session.active;
            session.active = this;
            if (last)
                last->refreshOptions();
            refreshOptions();
        }
        setCursor(Qt::CrossCursor);
        pixel =
            clampPoint(frame.display.x11Scale ? local : map(frame.image.size()), frame.image.rect());
        auto& board = session.board;
        const auto at = world(pos);
        const auto keys = QApplication::keyboardModifiers();
        const QRectF seen(area);
        const qreal inset = session.hidden || view != nativeCanvas() ? 0 : headerHeight() / scale();
        board.look(scale(), seen.adjusted(0, headLow() ? 0 : inset, 0, headLow() ? -inset : 0));
        if (session.reading && session.selectingText) {
            if ((pos - textStart).manhattanLength() >= QApplication::startDragDistance())
                textDragged = true;
            if (textDragged) {
                const auto at = pagePoint();
                session.words.drag({qBound(0., at.x(), qreal(session.textSize.width())),
                                    qBound(0., at.y(), qreal(session.textSize.height()))});
            }
            setCursor(Qt::IBeamCursor);
            session.update();
            return;
        }
        if (board.busy()) {
            board.drag(at, keys);
            brushCursor(at, true);
            session.last = session.point;
            session.update();
            return;
        }
        aim();
        if (!pressed.isEmpty() && (session.point - session.start).manhattanLength() >= 3) {
            pressed.clear();
            session.baseline = session.box;
            session.dragging = true;
        }
        if (session.dragging) {
            auto& box = session.box;
            session.snapX = session.snapY = false;
            if (session.edges) {
                const auto d = session.point - session.start;
                const bool snap = !(QApplication::keyboardModifiers() & Qt::AltModifier);
                auto edge = [&](int n, bool vertical) {
                    return snap ? snapBoundary(frame, session.windows, session.baseline, n, vertical,
                                               vertical ? session.snapX : session.snapY)
                                : n;
                };
                box = session.baseline;
                if (session.edges & Qt::LeftEdge)
                    box.setLeft(qBound(bounds.left(), edge(box.left() + d.x(), true), box.right()));
                if (session.edges & Qt::RightEdge)
                    box.setRight(
                        qBound(box.left(), edge(box.right() + 1 + d.x(), true) - 1, bounds.right()));
                if (session.edges & Qt::TopEdge)
                    box.setTop(qBound(bounds.top(), edge(box.top() + d.y(), false), box.bottom()));
                if (session.edges & Qt::BottomEdge)
                    box.setBottom(
                        qBound(box.top(), edge(box.bottom() + 1 + d.y(), false) - 1, bounds.bottom()));
            } else if (session.moving || session.reposition) {
                const auto old = session.box.topLeft();
                session.box = clampBox(session.box.translated(session.point - session.last), bounds);
                session.start += session.box.topLeft() - old;
            } else
                session.box = QRect(QPoint(qMin(session.start.x(), session.point.x()),
                                           qMin(session.start.y(), session.point.y())),
                                    QPoint(qMax(session.start.x(), session.point.x()),
                                           qMax(session.start.y(), session.point.y())));
        }
        session.last = session.point;
        session.update();
    }
    void mouseMoveEvent(QMouseEvent* event) override {
        motion(event->position());
    }
    void mousePressEvent(QMouseEvent* event) override {
        if (session.recorder || (session.active && session.active->preferences()))
            return;
        if (event->button() == Qt::RightButton) {
            if (session.reading)
                session.leaveText();
            else if (optionsOpen)
                showOptions(false);
            else
                session.cancel();
            return;
        }
        if (event->button() != Qt::LeftButton)
            return;
        motion(event->position());
        if (session.active != this)
            return;
        if (sampling) {
            sampling = false;
            if (inspector)
                inspector->picked(selectedColor());
            else {
                auto color = selectedColor();
                color.setAlpha(session.board.style().ink.alpha());
                session.board.setInk(color);
                session.board.settle();
            }
            enter({});
            refreshOptions();
            update();
            return;
        }
        if (session.picking) {
            session.confirm();
            return;
        }
        if (!session.chosen && session.adjust && !hover.isEmpty()) {
            pressed = hover;
            session.start = session.point;
            return;
        } else if (!hover.isEmpty()) {
            if (event->type() != QEvent::MouseButtonDblClick || hover != "search")
                down = hover;
            update();
            return;
        }
        if (session.chosen && overHeader())
            return;
        if (session.reading) {
            if (!overPage())
                return;
            const bool nearby = (pointer - textStart).manhattanLength() <=
                                QGuiApplication::styleHints()->mouseDoubleClickDistance();
            const bool quick = textClick.isValid() &&
                               textClick.elapsed() <= QApplication::doubleClickInterval();
            clicks = quick && nearby && !textDragged && clicks < 3 ? clicks + 1 : 1;
            textClick.start();
            textDragged = false;
            textStart = pointer;
            pressedLink = linkUnderPointer();
            session.selectingText = true;
            session.words.press(pagePoint(), clicks, event->modifiers() & Qt::ShiftModifier, textReach());
            return;
        }
        if (session.board.entry()) {
            session.board.finish(true);
            return;
        }
        enter({});
        setFocus();
        if (inspector && inspector->isVisible()) {
            if (inspector->geometry().intersects(mapBox(session.box, canvas())))
                showOptions(false);
        }
        actions.clear();
        session.start = session.point;
        session.baseline = session.box;
        const auto at = world(event->position());
        auto& board = session.board;
        const bool drawable = session.drawable() && !session.moving;
        const bool held = drawable && board.holds(at);
        session.edges = held || session.moving ? Qt::Edges{} : hit();
        const bool inside = session.box.contains(session.point);
        if (drawable && !session.edges &&
            (board.tool() != "select" || board.takes(at) || board.count() ||
             (inside && !session.doc.marks().isEmpty()))) {
            board.press(at, event->modifiers(), false);
            brushCursor(at, true);
            session.update();
            return;
        }
        dragCanvas = canvas();
        session.dragging = true;
        if (!session.edges) {
            if (session.chosen && (inside || session.moving))
                session.reposition = true;
            else {
                session.chosen = false;
                session.box = QRect(session.point, QSize(1, 1));
            }
        }
        refreshOptions();
        session.update();
    }
    void mouseDoubleClickEvent(QMouseEvent* event) override {
        mousePressEvent(event);
        if (event->button() == Qt::LeftButton && session.board.busy() &&
            session.board.tool() == "select") {
            session.board.press(world(event->position()), event->modifiers(), true);
            session.update();
        }
    }
    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && !pressed.isEmpty()) {
            motion(event->position());
            if (!pressed.isEmpty())
                return choose(std::exchange(pressed, {}));
        }
        if (event->button() == Qt::LeftButton && !down.isEmpty()) {
            const QString action = std::exchange(down, {});
            motion(event->position());
            if (action == hover)
                choose(action);
            if (entry)
                entry->setFocus();
            update();
            return;
        }
        if (event->button() == Qt::LeftButton && session.selectingText) {
            motion(event->position());
            session.selectingText = false;
            session.words.release();
            aim();
            if (!textDragged && clicks == 1 && pressedLink >= 0 && pressedLink == linkUnderPointer())
                session.words.follow(pagePoint(), textReach());
            return;
        }
        if (session.board.busy() && event->button() == Qt::LeftButton) {
            session.board.release(world(event->position()), event->modifiers());
            motion(event->position());
            return;
        }
        if (session.dragging && event->button() == Qt::LeftButton) {
            motion(event->position());
            session.dragging = false;
            dragCanvas = {};
            session.reposition = false;
            session.edges = {};
            session.snapX = session.snapY = false;
            if (session.adjust) {
                if (!session.chosen && session.box.size() == QSize(1, 1)) {
                    session.box = session.baseline;
                    session.chosen = !session.box.isEmpty();
                    if (!session.chosen && !underPointer().isEmpty())
                        return selectBox(underPointer());
                } else if (!session.chosen) {
                    session.chosen = true;
                    windowMode = false;
                    startMotion(tools);
                }
                refreshOptions();
                session.changed();
            } else if (session.box.width() > 1 || session.box.height() > 1)
                session.confirm();
        }
    }
    void keyPressEvent(QKeyEvent* event) override {
        auto* target = session.recorder ? session.recorder : session.active ? session.active : this;
        if (relayingChild || target->relayingChild) {
            event->ignore();
            return;
        }
        auto* focus = target->focusWidget();
        auto* prefs = target->preferences();
        auto* child = prefs ? prefs : target->panel.data();
        if (child) {
            // The first X11 overlay owns the keyboard grab for all screens.
            if (keyboardGrabber() == this) {
                QScopedValueRollback guard(target->relayingChild, true);
                QApplication::sendEvent(focus && child->isAncestorOf(focus) ? focus : child, event);
            }
            return;
        }
        if (target->inspector && target->inspector->isVisible() && focus &&
            target->inspector->isAncestorOf(focus) && keyboardGrabber() == this &&
            event->key() != Qt::Key_Escape) {
            QScopedValueRollback guard(target->relayingChild, true);
            QApplication::sendEvent(focus, event);
            if (event->isAccepted())
                return;
        }
        if (target->sampling && event->key() == Qt::Key_Escape) {
            target->sampling = false;
            target->refreshOptions();
            target->update();
            return;
        }
        if (!session.board.entry() && target->keyboard && !session.dragging && session.adjust) {
            if (event->key() == Qt::Key_Space || event->key() == Qt::Key_Return ||
                event->key() == Qt::Key_Enter) {
                if (!event->isAutoRepeat()) {
                    const auto id = target->hover;
                    if (id != "search")
                        target->enter({});
                    target->choose(id);
                }
                return;
            }
            if (event->key() != Qt::Key_Tab && event->key() != Qt::Key_Backtab)
                target->enter({});
        }
        if (!session.reading && !session.board.entry() && session.adjust && !session.dragging &&
            !session.board.busy()) {
            if (event->key() == Qt::Key_F11) {
                session.hidden = !session.hidden;
                target->enter({});
                target->refreshOptions();
                session.update();
                return;
            }
            if (event->modifiers() == Qt::ControlModifier && event->key() == Qt::Key_R)
                return target->openRecorder();
            if (event->modifiers() == Qt::ControlModifier && event->key() == Qt::Key_Comma)
                return target->choose("prefs");
            if (!session.chosen && !session.windows.isEmpty() && event->key() == Qt::Key_W)
                return target->choose("window");
        }
        if (session.reading) {
            if (event->key() == Qt::Key_Escape)
                return session.leaveText();
            if (event->matches(QKeySequence::Copy) || event->key() == Qt::Key_Return ||
                event->key() == Qt::Key_Enter)
                return target->choose("copyText");
            if (event->matches(QKeySequence::SelectAll))
                return session.words.selectAll();
            if (event->key() == Qt::Key_Left)
                session.words.step(-1, 0);
            if (event->key() == Qt::Key_Right)
                session.words.step(1, 0);
            if (event->key() == Qt::Key_Up)
                session.words.step(0, -1);
            if (event->key() == Qt::Key_Down)
                session.words.step(0, 1);
            return;
        }
        if (session.searching() && event->key() == Qt::Key_Escape)
            return session.stopSearch();
        if (session.board.entry()) {
            // On X11 one pane holds the keyboard and gets the keys of the text field.
            if (session.writer && keyboardGrabber() == this && !std::exchange(relaying, true)) {
                QApplication::sendEvent(session.writer->entry, event);
                relaying = false;
            }
            return;
        }
        auto& board = session.board;
        if (board.busy()) {
            if (event->key() == Qt::Key_Escape)
                board.cancel();
            else
                steer(event);
            session.update();
            return;
        }
        if (event->key() == Qt::Key_Escape) {
            if (target->inspector && target->inspector->isVisible() && qobject_cast<QLineEdit*>(focus) &&
                target->inspector->isAncestorOf(focus)) {
                target->setFocus();
                return;
            }
            if (target->optionsOpen) {
                target->showOptions(false);
                return;
            }
            if (target->windowMode)
                return target->choose("window");
        }
        if (session.chosen && !session.dragging) {
            if ((event->modifiers() == Qt::ControlModifier && event->key() == Qt::Key_T) ||
                (event->modifiers() == Qt::NoModifier && event->key() == Qt::Key_G)) {
                if (session.enabledText)
                    session.readText();
                return;
            }
            if (event->matches(QKeySequence::Copy)) {
                if (board.count() && !board.fresh())
                    session.copyMarks();
                else
                    session.confirm(Result::Copy);
                return;
            }
            if (event->matches(QKeySequence::Cut) && board.count()) {
                session.copyMarks();
                board.remove();
                return;
            }
            if (event->matches(QKeySequence::Paste)) {
                session.pasteMarks();
                return;
            }
            if (event->matches(QKeySequence::Undo)) {
                session.history(true);
                return;
            }
            if (event->matches(QKeySequence::Redo) ||
                (event->key() == Qt::Key_Y && event->modifiers() == Qt::ControlModifier)) {
                session.history(false);
                return;
            }
            if (event->key() == Qt::Key_Escape && board.count()) {
                board.deselect();
                return;
            }
            const bool enter = event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter;
            if (session.drawable() && !enter && board.key(event->key(), event->modifiers())) {
                session.update();
                return;
            }
            if (event->modifiers() == Qt::NoModifier) {
                static const QHash<int, QString> tools{
                    {Qt::Key_V, "select"},   {Qt::Key_P, "pen"},    {Qt::Key_H, "highlight"},
                    {Qt::Key_E, "eraser"},   {Qt::Key_L, "line"},   {Qt::Key_A, "arrow"},
                    {Qt::Key_S, "shapes"},   {Qt::Key_R, "rect"},   {Qt::Key_O, "ellipse"},
                    {Qt::Key_T, "text"},     {Qt::Key_U, "blur"},   {Qt::Key_X, "pixelate"},
                    {Qt::Key_D, "redact"},   {Qt::Key_I, "picker"}, {Qt::Key_K, "color"}};
                const auto id = tools.value(event->key());
                if (!id.isEmpty()) {
                    if (id != board.tool() && id != Implements::family(board.tool()))
                        target->choose(id, true);
                    return;
                }
                if (event->key() == Qt::Key_BracketLeft || event->key() == Qt::Key_BracketRight) {
                    board.setSize(qRound(board.style().size) +
                                  (event->key() == Qt::Key_BracketLeft ? -1 : 1));
                    session.update();
                    return;
                }
            }
        }
        switch (event->key()) {
        case Qt::Key_Escape:
            session.cancel();
            return;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            if (!event->isAutoRepeat() && !session.searching())
                session.confirm();
            return;
        case Qt::Key_Space:
            session.moving = true;
            target->aim();
            return;
        case Qt::Key_A:
            if (event->modifiers() & Qt::ControlModifier) {
                if (session.picking || session.dragging)
                    return;
                auto* pane = session.active ? session.active : this;
                session.active = pane;
                if (session.adjust)
                    return pane->selectBox(pane->frame.display.area);
                session.box = pane->frame.display.area;
                session.changed();
            }
            return;
        default:
            break;
        }
        QPoint delta;
        switch (event->key()) {
        case Qt::Key_Left:
            delta = {-1, 0};
            break;
        case Qt::Key_Right:
            delta = {1, 0};
            break;
        case Qt::Key_Up:
            delta = {0, -1};
            break;
        case Qt::Key_Down:
            delta = {0, 1};
            break;
        default:
            return;
        }
        if (event->modifiers() & Qt::ShiftModifier)
            delta *= 10;
        auto* pane = session.active ? session.active : this;
        if (session.picking || session.box.isEmpty()) {
            pane->pixel = clampPoint(pane->pixel + delta, pane->frame.image.rect());
            pane->setCursor(Qt::BlankCursor);
            session.active = pane;
            pane->update();
        } else {
            const auto old = session.box.topLeft();
            session.box = clampBox(session.box.translated(delta), session.scene.bounds());
            session.start += session.box.topLeft() - old;
            session.changed();
        }
    }
    void steer(QKeyEvent* event) {
        if (session.active && (event->key() == Qt::Key_Shift || event->key() == Qt::Key_Alt))
            session.board.drag(session.active->world(session.active->pointer), event->modifiers());
    }
    void keyReleaseEvent(QKeyEvent* event) override {
        auto* target = session.recorder ? session.recorder : session.active ? session.active : this;
        if (target->relayingChild) {
            event->ignore();
            return;
        }
        if (keyboardGrabber() == this) {
            auto* focus = target->focusWidget();
            if (focus && focus != target && focus->isVisible()) {
                QScopedValueRollback guard(target->relayingChild, true);
                QApplication::sendEvent(focus, event);
            }
        }
        if (session.board.busy())
            steer(event);
        if (event->key() == Qt::Key_Space && !event->isAutoRepeat() && session.moving) {
            session.moving = false;
            if (session.active)
                session.active->aim();
        }
    }
    void closeEvent(QCloseEvent* event) override {
        event->accept();
        session.cancel();
    }
    void paintEvent(QPaintEvent*) override {
        QPainter paint(this);
        const auto area = frame.display.area;
        const auto& image = frame.image;
        const auto view = canvas();
        if (view != nativeCanvas()) {
            paint.fillRect(rect(), session.reading ? QColor("#0f1318") : QColor("#191d21"));
            paint.setRenderHint(QPainter::SmoothPixmapTransform);
        }
        paint.drawImage(view, image);
        const bool preview = !session.chosen && !session.dragging && windowMode && hover.isEmpty();
        const auto box = mapBox(preview ? underPointer() : session.box, view);
        const auto local = (view.topLeft() + QPointF((pixel.x() + .5) * view.width() / image.width(),
                                                     (pixel.y() + .5) * view.height() / image.height()))
                               .toPoint();
        paint.setRenderHint(QPainter::Antialiasing);
        QFont label("Adwaita Sans");
        label.setWeight(QFont::DemiBold);
        label.setPixelSize(14);
        paint.setFont(label);
        auto badge = [&](QPoint pos, const QString& text) {
            const int w = QFontMetrics(label).horizontalAdvance(text) + 32;
            const QRect rect =
                clampBox(QRect(pos, QSize(w, 36)), this->rect().adjusted(12, 12, -12, -12));
            paint.setPen(Qt::NoPen);
            paint.setBrush(QColor(24, 28, 32, 230));
            paint.drawRoundedRect(rect, 5, 5);
            paint.setPen(Qt::white);
            paint.drawText(rect, Qt::AlignCenter, text);
        };
        if (!session.picking) {
            paint.save();
            paint.setClipRegion(QRegion(rect()).subtracted(box));
            if (session.reading)
                paint.fillRect(view, QColor(6, 11, 18, qRound(126 + 35 * dim)));
            else if (!sampling)
                paint.fillRect(rect(), QColor(5, 9, 16, qRound((box.isEmpty() ? 58 : 126) * opacity)));
            paint.restore();
            if (!box.isEmpty()) {
                paint.save();
                paint.translate(view.topLeft());
                paint.scale(view.width() / area.width(), view.height() / area.height());
                paint.translate(-area.topLeft());
                if (!preview)
                    session.board.paint(paint, session.box, area,
                                        session.drawable() && !sampling && !session.reading);
                paint.restore();
                const bool snap = session.snapX || session.snapY;
                const QSize extent = frame.pixels(session.box).size();
                paint.setBrush(Qt::NoBrush);
                drawWords(paint, box);
                paint.setPen(QPen(snap || preview ? accent : QColor(255, 255, 255, 220), snap ? 2 : 1));
                if (!sampling && !session.reading)
                    paint.drawRect(QRectF(box));
                if (!preview && !session.reading && !sampling && !session.board.busy()) {
                    paint.setBrush(Qt::white);
                    paint.setPen(QPen(QColor(50, 108, 150, 128), 1));
                    auto handle = [&](QPoint at) {
                        if (!session.board.holds(world(at)))
                            paint.drawRoundedRect(QRectF(at.x() - 5, at.y() - 5, 10, 10), 2, 2);
                    };
                    for (auto at : {box.topLeft(), box.topRight(), box.bottomLeft(), box.bottomRight()})
                        handle(at);
                    if (session.chosen && box.width() > 85 && box.height() > 85) {
                        for (int y : {box.top(), box.bottom()})
                            handle({box.center().x(), y});
                        for (int x : {box.left(), box.right()})
                            handle({x, box.center().y()});
                    }
                }
                if (!extent.isEmpty() && (!session.chosen || session.dragging)) {
                    const QString dimensions =
                        QString("%1 × %2").arg(extent.width()).arg(extent.height());
                    badge(QPoint(box.center().x() -
                                     QFontMetrics(label).horizontalAdvance(dimensions) / 2 - 16,
                                 box.top() - 46),
                          dimensions);
                }
            }
        }
        paint.setOpacity(opacity);
        if (session.active != this) {
            actions.clear();
            if (!session.active && !session.picking)
                toolbar(paint);
            return;
        }
        if (session.chosen) {
            const auto& tool = session.board.tool();
            const bool brush = tool == "pen" || tool == "highlight" || tool == "eraser" ||
                               Implements::covers(tool);
            if (brush && cursor().shape() == Qt::BlankCursor && hover.isEmpty() && !session.edges &&
                !sampling && !session.reading && !overHeader() && !session.dragging && !session.moving &&
                overPage()) {
                const double radius = qMax(2., session.board.brush(tool).size / 2.);
                paint.setBrush(Qt::NoBrush);
                paint.setPen(QPen(QColor(10, 18, 28, 180), 3));
                paint.drawEllipse(pointer, radius, radius);
                paint.setPen(QPen(Qt::white, 1.5));
                paint.drawEllipse(pointer, radius, radius);
                if (radius >= 7 && !session.board.busy()) {
                    paint.setPen(QPen(QColor(10, 18, 28, 210), 1));
                    paint.setBrush(Qt::white);
                    paint.drawEllipse(pointer, 1.5, 1.5);
                }
            }
            if (entry) {
                paint.setPen(QPen(accent, 1));
                paint.drawLine(entry->geometry().bottomLeft(), entry->geometry().bottomRight());
            }
            toolbar(paint);
            if (std::exchange(stale, false) && !keyboard)
                QTimer::singleShot(0, this, [this] { aim(); });
            if (!session.note.isEmpty())
                badge(QPoint(width() / 2 - QFontMetrics(label).horizontalAdvance(session.note) / 2 - 16,
                             height() - 170),
                      session.note);
            if (!sampling && !session.edges)
                return;
        }
        if (!session.chosen)
            toolbar(paint);
        if (!session.picking && !sampling && !session.edges)
            return;
        const int w = 136, h = 156;
        const QRect bubble =
            clampBox(QRect(local.x() + (local.x() + w + 30 > width() ? -w - 20 : 20),
                           local.y() + (local.y() + h + 30 > height() ? -h - 20 : 20), w, h),
                     rect().adjusted(8, 8, -8, -8));
        const QRect lens(bubble.topLeft() + QPoint(8, 8), QSize(120, 120));
        shade(paint, lens.center() + QPoint(0, 12), 94, 105, 185);
        paint.setBrush(QColor("#101520"));
        paint.setPen(QPen(selectedColor().lightness() > 136 ? Qt::black : Qt::white, 3));
        paint.drawEllipse(lens);
        paint.save();
        QPainterPath rounded;
        rounded.addEllipse(lens);
        paint.setClipPath(rounded);
        paint.setRenderHint(QPainter::SmoothPixmapTransform, false);
        paint.drawImage(lens, image, QRect(pixel - QPoint(7, 7), QSize(15, 15)));
        paint.setPen(QPen(QColor(0, 0, 0, 45), 0.5));
        for (int i = 0; i <= 15; ++i) {
            paint.drawLine(lens.topLeft() + QPoint(i * 8, 0), lens.bottomLeft() + QPoint(i * 8, 0));
            paint.drawLine(lens.topLeft() + QPoint(0, i * 8), lens.topRight() + QPoint(0, i * 8));
        }
        paint.setBrush(Qt::NoBrush);
        const QRect focus(lens.topLeft() + QPoint(56, 56), QSize(8, 8));
        paint.setPen(QPen(Qt::black, 3));
        paint.drawRect(focus);
        paint.setPen(QPen(Qt::white, 1.5));
        paint.drawRect(focus);
        paint.restore();
        paint.setPen(Qt::white);
        shade(paint, bubble.center() + QPoint(0, 64), 87, 30, 184);
        paint.drawText(bubble.adjusted(0, 128, 0, -2), Qt::AlignCenter,
                       (session.picking || sampling) ? selectedColor().name().toUpper()
                                                     : QString("%1, %2").arg(pixel.x()).arg(pixel.y()));
    }
};

Selection::Selection(QObject* parent, Snapshot data, bool color, Callback callback, bool adjust)
    : QObject(parent), scene(std::move(data)), picking(color), done(std::move(callback)),
      adjust(adjust), words(Delivery::cli()) {
    connect(&words, &Words::Picker::copied, this, &Selection::copyText);
    connect(&words, &Words::Picker::pageChanged, this, [this] {
        if (reading && active) {
            active->announce(words.failed()  ? "Can't read text"
                             : words.empty() ? "No text found"
                             : words.ready() ? "Text ready"
                                             : "Reading text");
            if (!active->keyboard)
                active->aim();
        }
        update();
    });
    connect(&words, &Words::Picker::selectionChanged, this, &Selection::update);
    auto open = [this](const QUrl& url) {
        if (url.isEmpty())
            say("Select a shorter passage");
        else if (!QDesktopServices::openUrl(url))
            say("Can't open browser");
        else if (doc.marks().isEmpty())
            cancel();
    };
    connect(&words, &Words::Picker::opened, this, open);
    connect(&words, &Words::Picker::translated, this,
            [open](const QString& value) { open(Insight::translation(value)); });
    doc.reset([this](const QRect& area) { return scene.crop(area); }, scene.bounds());
    board.submit = [this](const QList<Edit>& marks, const QString& kind) {
        if (!doc.commit(marks, kind))
            return false;
        changed();
        return true;
    };
    board.chosen = [this] {
        if (active)
            active->restyle();
        update();
    };
    board.written = [this] {
        writer = !board.entry() ? nullptr : writer ? writer : active;
        for (auto pane : panes)
            if (pane)
                pane->write(pane == writer);
        update();
    };
    board.notice = [this](const QString& message) { say(message); };
    noteEnd.setSingleShot(true);
    connect(&noteEnd, &QTimer::timeout, this, [this] {
        note.clear();
        update();
    });
    detect.setSingleShot(true);
    connect(&detect, &QTimer::timeout, this, [this] {
        if (dragging || !chosen)
            return;
        auto* watcher = new QFutureWatcher<QUrl>(this);
        connect(watcher, &QFutureWatcher<QUrl>::finished, this, [this, watcher, id = revision] {
            if (id == revision) {
                link = watcher->result();
                update();
            }
            watcher->deleteLater();
        });
        watcher->setFuture(QtConcurrent::run(Insight::scan, render()));
    });
}
void Selection::changed() {
    if (chosen) {
        if (initialBox.isEmpty())
            initialBox = box;
        else if (box != (doc.frame().isEmpty() ? initialBox : doc.frame()))
            doc.setFrame(box);
    }
    ++revision;
    link.clear();
    if (reading)
        leaveText();
    words.forget();
    stopSearch();
    if (chosen)
        detect.start(260);
    update();
}
void Selection::history(bool back) {
    if (!(back ? doc.undo() : doc.redo()))
        return;
    box = doc.frame().isEmpty() ? initialBox : doc.frame();
    board.sync();
    if (active)
        active->refreshOptions();
    changed();
}
void Selection::say(const QString& message) {
    note = message;
    noteEnd.start(1800);
    update();
}
void Selection::copyMarks() {
    auto* data = new QMimeData;
    data->setImageData(render());
    data->setData(Board::mime, board.pack());
    QApplication::clipboard()->setMimeData(data);
    say("Image and selected marks copied");
}
bool Selection::pasteMarks() {
    const auto* data = QApplication::clipboard()->mimeData();
    if (!drawable() || !data || !data->hasFormat(Board::mime))
        return false;
    const bool over = box.contains(point);
    return board.unpack(data->data(Board::mime), over ? std::optional(QPointF(point)) : std::nullopt);
}
QImage Selection::render(const QRect& region) const {
    QImage output = scene.crop(region);
    if (output.isNull() || doc.marks().isEmpty())
        return output;
    QPainter p(&output);
    p.scale(double(output.width()) / region.width(), double(output.height()) / region.height());
    p.translate(-region.topLeft());
    doc.draw(p, doc.marks());
    p.end();
    return output;
}
bool Selection::searching() const {
    return upload || searchJob;
}
void Selection::stopSearch() {
    if (upload) {
        upload->cancel();
        upload = nullptr;
    }
    if (searchJob) {
        searchJob->disconnect(this);
        searchJob->kill();
        searchJob->waitForFinished(200);
        searchJob->deleteLater();
        searchJob = nullptr;
    }
    searchError.clear();
    update();
}
void Selection::search() {
    if (searching() || !chosen || !enabledSearch || dragging || board.busy() || reading)
        return;
    board.finish(true);
    searchError.clear();
    auto complete = [this](const QString& error) {
        upload = nullptr;
        searchJob = nullptr;
        if (error.isEmpty())
            return finish({}, {}, Result::Search);
        searchError = error;
        if (active)
            active->announce(error);
        update();
    };
    const auto image = render();
    if (provider.isEmpty()) {
        upload = new Insight::Lens(this, image, complete);
    } else {
        auto* job = new QProcess(this);
        auto* file = new QTemporaryFile(QDir::tempPath() + "/solar-selection-XXXXXX.png", job);
        if (!file->open() || !image.save(file, "PNG") || !file->flush()) {
            job->deleteLater();
            return complete("Can't prepare image");
        }
        file->close();
        searchJob = job;
        connect(job, &QProcess::finished, this, [job, complete](int code, QProcess::ExitStatus state) {
            job->deleteLater();
            if (state != QProcess::NormalExit)
                complete("Search provider crashed");
            else
                complete(code == 0 ? QString() : QString("Provider failed (%1)").arg(code));
        });
        connect(job, &QProcess::errorOccurred, this, [job, complete](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) {
                job->deleteLater();
                complete("Can't start provider");
            }
        });
        job->setStandardOutputFile(QProcess::nullDevice());
        job->setStandardErrorFile(QProcess::nullDevice());
        job->start(QCoreApplication::applicationDirPath() + "/solar",
                   {"run", provider, "--", file->fileName()});
        job->closeWriteChannel();
    }
    if (active && searching()) {
        active->announce("Searching image");
        active->startMotion(active->spin);
    }
    update();
}
void Selection::copyText(const QString& value) {
    if (!value.isEmpty()) {
        QApplication::clipboard()->setText(value);
        say("Text copied");
    }
}
void Selection::leaveText() {
    if (!reading)
        return;
    reading = selectingText = false;
    note.clear();
    if (words.reading())
        words.forget();
    else
        words.clear();
    for (auto pane : panes) {
        if (!pane)
            continue;
        pane->enter({});
        pane->actions.clear();
        pane->refreshOptions();
        if (pane->previousFocus && pane->previousFocus->isVisible())
            pane->previousFocus->setFocus();
        pane->previousFocus = nullptr;
        pane->announce({});
        pane->startMotion(pane->tools);
        pane->aim();
    }
    update();
}
void Selection::readText() {
    if (!enabledText || !chosen || words.reading())
        return;
    board.finish(true);
    board.leave();
    stopSearch();
    note.clear();
    if (!reading && active)
        active->previousFocus = active->focusWidget();
    reading = true;
    const auto image = render();
    textSize = image.size();
    words.read(QString::number(revision), [image] { return image; });
    for (auto pane : panes) {
        if (!pane)
            continue;
        pane->actions.clear();
        pane->enter({});
        pane->textClick.invalidate();
        pane->refreshOptions();
        pane->startMotion(pane->textFade);
        if (words.reading())
            pane->startMotion(pane->spin);
        pane->aim();
    }
    if (active) {
        active->setFocus();
        active->startMotion(active->tools);
    }
    update();
}

Selection::~Selection() {
    for (auto pane : panes)
        delete pane;
}
void Selection::findWindows() {
#ifdef HAVE_XCB
    if (auto* x = qApp->nativeInterface<QNativeInterface::QX11Application>();
        x && x->connection()) {
        auto* c = x->connection();
        const auto root = xcb_setup_roots_iterator(xcb_get_setup(c)).data->root;
        auto* tree = xcb_query_tree_reply(c, xcb_query_tree(c, root), nullptr);
        if (!tree)
            return;
        struct Request {
            xcb_get_window_attributes_cookie_t attrs;
            xcb_get_geometry_cookie_t geometry;
        };
        QList<Request> requests;
        for (int i = xcb_query_tree_children_length(tree) - 1; i >= 0; --i) {
            const auto window = xcb_query_tree_children(tree)[i];
            requests.append(Request{xcb_get_window_attributes(c, window), xcb_get_geometry(c, window)});
        }
        free(tree);
        for (const auto& request : requests) {
            auto* attrs = xcb_get_window_attributes_reply(c, request.attrs, nullptr);
            auto* box = xcb_get_geometry_reply(c, request.geometry, nullptr);
            if (attrs && box && attrs->_class == XCB_WINDOW_CLASS_INPUT_OUTPUT &&
                attrs->map_state == XCB_MAP_STATE_VIEWABLE && !attrs->override_redirect)
                windows.append(QRect(box->x, box->y, box->width, box->height));
            free(box);
            free(attrs);
        }
        return;
    }
#endif
    if (qApp->platformName() == "wayland" && !qEnvironmentVariableIsEmpty("SWAYSOCK")) {
        constexpr quint32 tree = 4;
        QList<QJsonObject> nodes{sway(tree).object()};
        while (!nodes.empty()) {
            const auto node = nodes.takeLast();
            if (node["visible"].toBool() &&
                (!node["app_id"].toString().isEmpty() || node["window"].isDouble())) {
                const auto r = node["rect"].toObject();
                windows.append(
                    QRect(r["x"].toInt(), r["y"].toInt(), r["width"].toInt(), r["height"].toInt()));
            }
            for (auto field : {"nodes", "floating_nodes"})
                for (const auto& child : node[field].toArray())
                    nodes.append(child.toObject());
        }
        return;
    }
    if (!qEnvironmentVariableIsSet("HYPRLAND_INSTANCE_SIGNATURE") || qApp->platformName() != "wayland")
        return;
    auto* query = new QProcess(this);
    connect(query, &QProcess::finished, this, [this, query](int code, QProcess::ExitStatus status) {
        query->deleteLater();
        if (code || status != QProcess::NormalExit)
            return;
        const auto data = query->readAllStandardOutput();
        const auto split = data.indexOf("]\n\n");
        if (split < 0)
            return;
        const auto monitors = QJsonDocument::fromJson(data.first(split + 1)).array();
        QSet<int> visible;
        for (const auto& monitor : monitors)
            for (auto key : {"activeWorkspace", "specialWorkspace"})
                visible.insert(monitor.toObject().value(key).toObject().value("id").toInt());
        const auto clients = QJsonDocument::fromJson(data.mid(split + 1)).array();
        QMultiMap<int, QRect> ordered;
        for (const auto& value : clients) {
            const auto item = value.toObject();
            if (!item["mapped"].toBool() || item["hidden"].toBool() || !item["visible"].toBool(true) ||
                (!item["pinned"].toBool() && !visible.contains(item["workspace"]["id"].toInt())))
                continue;
            const auto at = item["at"].toArray(), size = item["size"].toArray();
            if (at.size() == 2 && size.size() == 2)
                ordered.insert(item["focusHistoryID"].toInt(),
                               QRect(at[0].toInt(), at[1].toInt(), size[0].toInt(), size[1].toInt()));
        }
        windows = ordered.values();
        update();
    });
    query->start("hyprctl", {"-j", "--batch", "monitors ; clients"});
    QTimer::singleShot(300, query, [query] {
        if (query->state() != QProcess::NotRunning)
            query->kill();
    });
}
void Selection::show() {
    if (adjust)
        findWindows();
    for (const auto& frame : std::as_const(scene.frames)) {
        auto* pane = new Pane(*this, frame);
        panes.push_back(pane);
        pane->present();
    }
    if (!panes.isEmpty() && qApp->platformName() == "xcb") {
        panes.front()->grabKeys();
    }
    if (adjust && !picking && !panes.isEmpty() && qgetenv("SOLAR_OPEN_RECORD") == "1") {
        active = panes.front();
        const auto* selected = QGuiApplication::screenAt(QCursor::pos());
        for (auto pane : panes)
            if (pane && pane->screen() == selected)
                active = pane;
        active->openRecorder();
    }
    connect(qApp, &QGuiApplication::screenRemoved, this, [this] { cancel(); });
    connect(qApp, &QGuiApplication::screenAdded, this, [this] { cancel(); });
}
void Selection::update() {
    for (auto pane : panes)
        if (pane)
            pane->update();
}
void Selection::cancel() {
    finish({}, {});
}
void Selection::confirm(Result action) {
    board.finish(true);
    if (picking && active)
        finish({}, active->selectedColor().name().toUpper());
    else if (!picking && !box.isEmpty() && !board.busy())
        finish(render(), {}, action);
}
void Selection::finish(QImage image, QString color, Result action) {
    if (!done)
        return;
    auto callback = std::move(done);
    done = {};
    stopSearch();
    if (reading)
        words.forget();
    for (auto pane : panes)
        if (pane)
            pane->hide();
    deleteLater();
    callback(std::move(image), color, action);
}
} // namespace shutter
