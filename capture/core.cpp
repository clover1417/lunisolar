#include "core.h"
#include <QDir>
#include <QImageWriter>
#include <QPainter>
#include <QTemporaryFile>
#include <ctime>
#include <fcntl.h>
#include <unistd.h>

namespace shutter {
QRect Frame::pixels(QRect region) const {
    const auto box = region.intersected(display.area).translated(-display.area.topLeft());
    if (box.isEmpty() || image.isNull())
        return {};
    const double x = double(image.width()) / display.area.width();
    const double y = double(image.height()) / display.area.height();
    const int left = qMin(image.width() - 1, qRound(box.x() * x));
    const int top = qMin(image.height() - 1, qRound(box.y() * y));
    return {left, top, qMax(1, qRound((box.right() + 1) * x) - left),
            qMax(1, qRound((box.bottom() + 1) * y) - top)};
}
QRect Snapshot::bounds() const {
    QRect all;
    for (const auto& frame : frames)
        all |= frame.display.area;
    return all;
}
QImage Snapshot::crop(QRect region) const {
    const QRect total = bounds();
    region = region.isEmpty() ? total : region.intersected(total);
    if (region.isEmpty())
        return {};
    double scale = 0;
    for (const auto& frame : frames) {
        if (frame.display.area.contains(region))
            return frame.display.area == region ? frame.image : frame.image.copy(frame.pixels(region));
        if (frame.display.area.intersects(region))
            scale = std::max(scale, double(frame.image.width()) / frame.display.area.width());
    }
    if (!scale || region.width() * scale > 65536 || region.height() * scale > 65536 ||
        double(region.width()) * region.height() * scale * scale > 128 * 1024 * 1024)
        return {};
    QImage result(region.size() * scale, QImage::Format_RGB32);
    if (result.isNull())
        return {};
    result.fill(Qt::black);
    QPainter painter(&result);
    painter.scale(scale, scale);
    for (const auto& frame : frames) {
        const QRect part = frame.display.area.intersected(region);
        if (!part.isEmpty())
            painter.drawImage(part.translated(-region.topLeft()), frame.image, frame.pixels(part));
    }
    return result;
}

QString datedName(const QString& pattern, const QDateTime& time, const QString& ending) {
    const std::time_t seconds = time.toSecsSinceEpoch();
    std::tm calendar{};
    char formatted[1024];
    if (!localtime_r(&seconds, &calendar) ||
        !std::strftime(formatted, sizeof formatted, pattern.toUtf8().constData(), &calendar))
        return {};
    auto name = QString::fromUtf8(formatted);
    if (name.contains('/') || name.isEmpty() || name == "." || name == "..")
        return {};
    return name.endsWith(ending, Qt::CaseInsensitive) ? name : name + ending;
}

Saved savePng(const QImage& image, const Options& options, QDateTime time) {
    if (image.isNull())
        return {{}, "No image to save"};
    const bool generated = options.output.isEmpty();
    QDir directory(generated ? options.directory : QFileInfo(options.output).absolutePath());
    QString name = QFileInfo(options.output).fileName();
    if (generated) {
        name = datedName(options.filename, time, ".png");
        if (name.isEmpty())
            return {{}, "Capture filename must be a single filename"};
    }
    if (!name.endsWith(".png", Qt::CaseInsensitive))
        return {{}, "Capture output must end with .png"};
    if (!directory.mkpath("."))
        return {{}, "Cannot create directory " + directory.absolutePath()};
    QTemporaryFile tmp(directory.absoluteFilePath(".solar-XXXXXX"));
    if (!tmp.open())
        return {{}, tmp.errorString()};
    QImageWriter encoder(&tmp, "png");
    encoder.setCompression(11);
    if (!encoder.write(image))
        return {{}, encoder.errorString()};
    if (!tmp.flush())
        return {{}, tmp.errorString()};
    const auto temporary = QFile::encodeName(tmp.fileName());
    if (temporary.isEmpty())
        return {{}, tmp.errorString()};
    for (int i = 0; i < 10000; ++i) {
        auto target = name;
        if (i)
            target.insert(name.size() - 4, "-" + QString::number(i));
        const auto path = directory.absoluteFilePath(target);
        const auto destination = QFile::encodeName(path);
        if (::renameat2(AT_FDCWD, temporary.constData(), AT_FDCWD, destination.constData(),
                        RENAME_NOREPLACE) == 0) {
            tmp.setAutoRemove(false);
            return {path, {}};
        }
        if ((errno == EINVAL || errno == ENOSYS || errno == EOPNOTSUPP) &&
            ::link(temporary.constData(), destination.constData()) == 0)
            return {path, {}};
        if (errno != EEXIST)
            return {{}, QString::fromLocal8Bit(strerror(errno))};
        if (!generated)
            return {{}, "File already exists: " + path};
    }
    return {{}, "No unused screenshot filename"};
}

void Gesture::press() {
    if (!pending)
        down = pending = true;
}
Gesture::Action Gesture::advance() {
    if (!pending || !ready || (down && !held))
        return Wait;
    const auto action = held ? Select : Save;
    reset();
    return action;
}
Gesture::Action Gesture::release() {
    down = false;
    return advance();
}
Gesture::Action Gesture::elapsed() {
    held |= down;
    return advance();
}
Gesture::Action Gesture::received() {
    ready = true;
    return advance();
}
void Gesture::reset() {
    down = held = pending = ready = false;
}
} // namespace shutter
