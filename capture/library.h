#pragma once
#include <QJsonObject>
#include <QString>

namespace shutter {

QJsonObject recalled(const QString& name);
void recall(const QString& name, const QJsonObject& value);

QString runtime(const QString& name);
QString lastRecording();
QString recordFolder();
const QJsonObject& recordSettings();

} // namespace shutter
