#pragma once
#include "core.h"
#include <QObject>
#include <functional>

namespace shutter {

void dismissSavedCard(QObject* owner, std::function<void()> ready);
int savedCard(const QString& path, const QString& warning, bool replay, bool recalled,
              const Options& options);

} // namespace shutter
