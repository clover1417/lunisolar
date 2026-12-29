#include "library.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>

namespace shutter {
namespace {
QString place(const QString& name) {
    auto base = qEnvironmentVariable("XDG_STATE_HOME");
    if (!base.startsWith('/'))
        base = QDir::homePath() + "/.local/state";
    return base + "/solar/" + name + ".json";
}
} // namespace
QString runtime(const QString& name) {
    return QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/" + name;
}

QJsonObject recalled(const QString& name) {
    QFile file(place(name));
    return file.open(QFile::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}
void recall(const QString& name, const QJsonObject& value) {
    const auto path = place(name);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (file.open(QFile::WriteOnly)) {
        file.write(QJsonDocument(value).toJson(QJsonDocument::Compact));
        file.commit();
    }
}
QString lastRecording() {
    const auto path = recalled("last")["file"].toString();
    return QFileInfo(path).isFile() ? path : QString();
}
const QJsonObject& recordSettings() {
    static const auto all = QJsonDocument::fromJson(qgetenv("SOLAR_RECORD")).object();
    return all;
}
QString recordFolder() {
    const auto folder = qEnvironmentVariable("SOLAR_DIR");
    return folder.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::MoviesLocation) + "/Solar"
                            : folder;
}
} // namespace shutter
