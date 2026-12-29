#include "tray.h"
#include "desktop.h"
#include "kit.h"
#include <QImageReader>

namespace shutter {
using namespace look;

QPixmap trayPicture(int size, Mark mark) {
    const QString path = size <= 24 ? ":/look/solar-small.svg" : ":/look/solar.svg";
    QImageReader reader(path, "svg");
    reader.setScaledSize({size, size});
    auto picture = QPixmap::fromImage(reader.read());
    if (picture.isNull())
        picture = QIcon::fromTheme("org.lunarsolar.Solar", QIcon::fromTheme("camera-video")).pixmap(size);
    if (mark == Mark::None || picture.isNull())
        return picture;
    QPainter p(&picture);
    p.setRenderHint(QPainter::Antialiasing);
    const double radius = std::max(3.5, size * .235), rim = std::max(1., size * .065);
    const QPointF at(size - radius, size - radius);
    p.setPen(Qt::NoPen);
    p.setCompositionMode(QPainter::CompositionMode_Clear);
    p.drawEllipse(at, radius + rim, radius + rim);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    drawDot(p, at, radius, mark == Mark::Recording ? recording : mark == Mark::Paused ? recordingPaused : blue);
    if (mark == Mark::Paused) {
        const double wide = std::max(1., radius * .34), tall = radius * 1.05, gap = std::max(.5, radius * .18);
        drawBox(p, {at.x() - gap - wide, at.y() - tall / 2, wide, tall}, dark, 0);
        drawBox(p, {at.x() + gap, at.y() - tall / 2, wide, tall}, dark, 0);
    } else if (mark == Mark::Replay)
        drawIcon(p, "replay", at, radius * 1.45, dark, 2.6);
    return picture;
}
QIcon trayIcon(Mark mark) {
    QIcon icon;
    for (int size : {16, 22, 24, 32, 44, 48, 64})
        icon.addPixmap(trayPicture(size, mark));
    return icon;
}

bool Tray::possible() {
    return QSystemTrayIcon::isSystemTrayAvailable();
}
Tray::Tray(QObject* parent, Session& session) : QObject(parent), session(session) {
    const auto add = [this](const QString& name, auto signal) {
        auto* action = menu.addAction(name);
        connect(action, &QAction::triggered, this, signal);
        return action;
    };
    const auto order = [this](const QString& command) {
        return [this, command] { this->session.send(command); };
    };
    halt = add("Stop", [this] { emit stop(); });
    pause = add("Pause", order("toggle-pause"));
    microphone = add("Mute microphone", order("toggle-mute"));
    sound = add("Mute sound", [this] {
        this->session.send(this->session.status().soundMuted ? "unmute sound" : "mute sound");
    });
    menu.addSeparator();
    show = add("Show controls", [this] { emit open(); });
    replay = add("Save replay", order("save"));
    last = add("Last recording", [this] { emit lastRecording(); });
    files = add("Open folder", [this] { emit folder(); });
    menu.addSeparator();
    drop = add("Discard", [this] { emit discard(); });
    if (const auto key = keys().stop(); !key.isEmpty())
        halt->setText("Stop\t" + key);
    item.setContextMenu(&menu);
    connect(&item, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
            emit open();
        else if (reason == QSystemTrayIcon::MiddleClick && this->session.status().live())
            emit stop();
    });
    connect(&session, &Session::changed, this, &Tray::refresh);
    refresh();
    item.show();
}
void Tray::refresh() {
    const auto& s = session.status();
    const auto wanted = s.state == Status::Paused      ? Mark::Paused
                        : s.live() && s.filming()      ? Mark::Recording
                        : s.live()                     ? Mark::Replay
                                                       : Mark::None;
    if (mark != wanted || item.icon().isNull())
        item.setIcon(trayIcon(mark = wanted));
    const auto name = s.state == Status::Paused   ? "Paused at " + timeText(session.ms())
                      : s.state == Status::Saving ? QString("Saving the recording")
                      : !s.live()                 ? QString("Recording starts soon")
                      : s.filming()               ? "Recording " + timeText(session.ms())
                                                  : QString("Instant replay is on");
    if (name != tip)
        item.setToolTip(tip = name);
    const bool active = s.live() && s.filming();
    halt->setVisible(active);
    pause->setVisible(active);
    drop->setVisible(active);
    pause->setText(s.state == Status::Paused ? "Resume" : "Pause");
    microphone->setVisible(s.mic);
    microphone->setText(s.micMuted ? "Unmute microphone" : "Mute microphone");
    sound->setVisible(s.sound);
    sound->setText(s.soundMuted ? "Unmute sound" : "Mute sound");
    replay->setVisible(s.live() && s.replay);
}
} // namespace shutter
