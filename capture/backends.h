#pragma once
#include "core.h"

namespace shutter {
QList<Display> displays();
struct DirectCapture {
    bool supported = false;
    QString device;
};
DirectCapture recordingDevice(const QString& output);
bool layerShell();
quint32 activeX11Window();
Snapshot screenX11(bool window, bool cursor);
Snapshot screenWayland(const QList<Display>& displays, bool window, bool cursor);
Snapshot screenKWin(const QList<Display>& displays, bool window, bool cursor);
Snapshot imported(const QList<Display>& displays, const QString& path, bool window);
} // namespace shutter
