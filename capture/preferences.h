#pragma once
#include <QList>
#include <QString>
#include <functional>
#include <utility>
class QWidget;
namespace shutter {
using KeyList = QList<std::pair<QString, QString>>;
void openPreferences(QWidget* parent, QString page, const KeyList& keys = {},
                     std::function<void()> saved = {});
}
