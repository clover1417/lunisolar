#pragma once
#include <QJsonObject>
#include <functional>
class QWidget;
namespace shutter {
void devices(QWidget* owner, std::function<void(QJsonObject)> done);
int recordDevice(bool camera);
} // namespace shutter
