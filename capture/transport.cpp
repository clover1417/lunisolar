#include "transport.h"

namespace shutter {
using namespace look;

Transport::Transport(QWidget* parent, Session& session) : QWidget(parent), session(session) {
    setAccessibleName("Recording");
    quiet.setSingleShot(true);
    connect(&quiet, &QTimer::timeout, this, [this] {
        message.clear();
        build();
    });
    connect(&session, &Session::changed, this, &Transport::refresh);
    shape(Wide);
}
QSize Transport::sizeOf(Form form) {
    return form == Wide      ? wideBar
           : form == Short   ? shortBar
           : form == Tower   ? tower
           : form == SlimBar ? slimBar
                             : slimTower;
}
QStringList Transport::offered() const {
    const auto& s = session.status();
    if (confirm)
        return {"keep", "discard"};
    if (!message.isEmpty())
        return {"close", "stop"};
    if (more) {
        QStringList actions{"back"};
        if (s.sound)
            actions << "sound";
        if (s.camera)
            actions << "camera";
        if (s.replay)
            actions << "save";
        if (s.source == "screen" || s.source == "window" || s.source == "region")
            actions << "screenshot";
        if (s.filming())
            actions << "trash";
        actions << "stop";
        return actions;
    }
    QStringList actions;
    if (s.filming())
        actions << "pause";
    else
        actions << "save";
    if (s.mic)
        actions << "mic";
    actions << "more" << "stop";
    return actions;
}
QString Transport::label(const QString& id) const {
    const auto& s = session.status();
    if (id == "mic")
        return s.micMuted ? "Unmute microphone" : "Mute microphone";
    if (id == "pause")
        return s.state == Status::Paused ? "Resume" : "Pause";
    if (id == "sound")
        return s.soundMuted ? "Unmute computer" : "Mute computer";
    if (id == "camera")
        return s.cameraOn ? "Hide camera" : "Show camera";
    if (id == "stop")
        return !s.filming() ? "End replay" : "Stop";
    if (id == "save")
        return "Save replay";
    if (id == "screenshot")
        return "Take screenshot";
    if (id == "trash")
        return "Discard recording";
    if (id == "discard")
        return "Discard";
    if (id == "keep")
        return "Keep";
    if (id == "back")
        return "Back";
    return id == "close" ? "Dismiss" : "More actions";
}
QString Transport::glyph(const QString& id) const {
    const auto& s = session.status();
    if (id == "mic" && s.micMuted)
        return "mic-off";
    if (id == "sound" && s.soundMuted)
        return "sound-off";
    if (id == "camera" && !s.cameraOn)
        return "camera-off";
    if (id == "pause" && s.state == Status::Paused)
        return "play";
    return id == "save" ? "replay" : id == "back" ? "left" : id;
}
void Transport::shape(Form form) {
    now = form;
    resize(sizeOf(now));
    build();
}
void Transport::build() {
    for (auto* tap : std::exchange(parts, {})) {
        tap->hide();
        tap->deleteLater();
    }
    const bool col = now == Tower || now == SlimTower;
    shown = offered();
    const int n = shown.size();
    const int occupied = confirm              ? (col ? 99 : width() / 2)
                         : !message.isEmpty() ? (col ? 135 : width() - 124)
                         : more               ? 5
                                              : (col              ? 60
                                                 : width() >= 350 ? 128
                                                                  : 94);
    const int last = col ? 44 : confirm ? 80 : 84;
    const int each = ((col ? height() : width()) - occupied - last - 6) / qMax(1, n - 1);
    int offset = occupied;
    for (const auto& id : shown) {
        const bool word = id == "stop" || id == "discard" || id == "keep";
        auto* t = new Tap(this, label(id), [this, id, word](QPainter& p, const Tap& t) {
            const auto center = QRectF(t.rect()).center() + QPointF(0, t.back(p));
            auto color = id == "discard" ? caution : id == "stop" ? blue : ink;
            const auto icon = glyph(id);
            if (id == "mic" || id == "sound" || id == "camera")
                color = icon == id ? blue : muted;
            if (!t.isEnabled())
                color = muted;
            if (!word)
                return drawIcon(p, icon, center, 21, color);
            const double span = textWidth(t.text(), 15, bold);
            const bool withIcon = id == "stop" && span + 28 <= t.width();
            if (withIcon)
                drawIcon(p, icon, center - QPointF((span + 5) / 2, 0), 19, color);
            drawText(p, center + QPointF(withIcon ? 12 : 0, 0),
                     fitted(t.text(), 15, bold, t.width() - 4), 15, color, bold, Qt::AlignHCenter);
        });
        t->setObjectName(id);
        t->setToolTip(label(id));
        connect(t, &Tap::clicked, this, [this, id] { act(id); });
        const int extent = id == shown.back() ? last : each;
        if (col)
            t->setGeometry(5, offset, width() - 10, extent);
        else
            t->setGeometry(offset, 4, extent, height() - 8);
        offset += extent;
        parts << t;
        t->show();
    }
    update();
}
void Transport::refresh() {
    const auto& s = session.status();
    if (shown != offered())
        build();
    for (auto* t : parts) {
        const auto text = label(t->objectName());
        t->setEnabled(s.live());
        if (t->text() != text) {
            t->setText(text);
            t->setAccessibleName(text);
            t->setToolTip(text);
        }
        t->update();
    }
    if (s.noticeCode != toldCode) {
        toldCode = s.noticeCode;
        if (!s.notice.isEmpty() && !s.noticeCode.contains("silent") && !confirm)
            tell("warning", s.notice);
    }
    setToolTip(s.notice.isEmpty() ? sizeText(s.bytes) : s.notice);
    update();
}
void Transport::act(QString id) {
    const auto& s = session.status();
    if (id == "stop")
        return emit stop();
    if (id == "pause") {
        if (s.state == Status::Paused)
            emit resume();
        else
            session.send("pause");
        return;
    }
    if (id == "mic") {
        session.send("toggle-mute");
        return;
    }
    if (id == "discard")
        return emit discard();
    if (id == "sound")
        session.send(s.soundMuted ? "unmute sound" : "mute sound");
    if (id == "camera")
        session.send(s.cameraOn ? "camera off" : "camera on");
    if (id == "save")
        session.send("save");
    if (id == "screenshot")
        emit screenshot();
    message.clear();
    quiet.stop();
    confirm = id == "trash";
    more = id == "more";
    build();
}
void Transport::tell(const QString&, const QString& text, bool lasting) {
    if (confirm)
        return;
    message = text;
    more = false;
    if (lasting)
        quiet.stop();
    else
        quiet.start(notice);
    build();
}
void Transport::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), dock);
    if (more)
        return;
    const bool col = now == Tower || now == SlimTower;
    if (confirm || !message.isEmpty()) {
        auto msg = confirm ? "Discard recording?" : message;
        auto area = col ? QRect(6, 4, width() - 12, confirm ? 90 : 128)
                        : QRect(12, 3, confirm ? width() / 2 - 16 : width() - 138, height() - 6);
        p.setPen(confirm ? ink : amber);
        p.setFont(textFont(14, firm));
        p.drawText(area, Qt::TextWordWrap | Qt::AlignCenter, msg);
        return;
    }
    const auto& s = session.status();
    const bool paused = s.state == Status::Paused;
    const bool saving = s.state == Status::Saving;
    const QString status = saving ? "Saving" : paused ? "Paused" : s.filming() ? "Recording" : "Replay";
    const auto tone = paused ? recordingPaused : s.filming() && !saving ? recording : blue;
    const int font = width() < 100 ? 12 : 13;
    const auto left = col ? (width() - textWidth(status, font, firm) - 13) / 2. : 13.;
    const double top = col ? 17. : height() / 2. - 10;
    drawDot(p, {left + recordingRadius, top}, recordingRadius, tone);
    drawText(p, {left + 13, top}, status, font, paused ? recordingPaused : muted, firm);
    const auto time = timeText(session.ms());
    drawText(p, col ? QPointF(width() / 2., 40) : QPointF(left, top + 20), time,
             time.size() > 5 ? 14 : 17, ink, firm, col ? Qt::AlignHCenter : Qt::AlignLeft);
}
} // namespace shutter
