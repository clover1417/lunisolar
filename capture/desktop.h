#pragma once
#include "place.h"
#include <QJsonDocument>
#include <QPoint>
#include <QScreen>

namespace shutter {

QList<Room> rooms();
QScreen* screenOf(const Room& room);
// The recorder counts X11 areas in pixels. Everywhere else both sides use the same units.
QRect fromRecorder(const QRect& area);
QRect toRecorder(const QRect& area);

std::optional<QPoint> pointer();
QString frontApp();

struct Keys {
    QString capture, edit, window, record, recordNow, replay;
    bool print = false;
    QString stop() const {
        return record.isEmpty() ? recordNow : record;
    }
    bool any() const {
        return print || !stop().isEmpty();
    }
    QList<std::pair<QString, QString>> list() const {
        const QString hold = capture.isEmpty() ? capture : "Hold " + capture;
        QStringList stopKeys{recordNow, record};
        stopKeys.removeAll({});
        stopKeys.removeDuplicates();
        return {{"Full screen", capture},
                {"Capture area", hold},
                {"Edit area", edit},
                {"Active window", window},
                {"Record setup", record},
                {"Record now", recordNow},
                {"Recording controls", hold},
                {"Stop recording", stopKeys.join(" / ")},
                {"Save replay", replay}};
    }
};
Keys keys();
void forgetKeys();
void rememberKey(const QString& id, const QString& name);
QString keyName(const QString& trigger);

QJsonDocument hyprland(const QByteArray& request);
QJsonDocument sway(quint32 request);

} // namespace shutter
