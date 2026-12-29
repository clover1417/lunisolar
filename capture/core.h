#pragma once
#include <QDateTime>
#include <QImage>
#include <QString>

namespace shutter {
struct Options {
    QString directory;
    QString output;
    QString filename = "%Y-%m-%d_%H-%M-%S.png";
    QString click = "open";
    QString input;
    QString backend = "auto";
    int delay = 220;
    bool copy = true, notify = true, cursor = false, edit = false, hook = false;
};
enum class Mode { Screen, Region, Markup, Window, Color, Gesture };
struct Display {
    QString name;
    QRect area;
    // X11 desktop frames use physical pixels. Only the overlay uses Qt logical units.
    qreal x11Scale = 0;
};
struct Frame {
    Display display;
    QImage image;
    QRect pixels(QRect region) const;
};
struct Snapshot {
    QList<Frame> frames;
    bool layered = false;
    QString error;
    QRect bounds() const;
    QImage crop(QRect region = {}) const;
};
struct Saved {
    QString path;
    QString error;
};
QString datedName(const QString& pattern, const QDateTime& time, const QString& ending);
Saved savePng(const QImage& image, const Options& options,
              QDateTime time = QDateTime::currentDateTime());

class Gesture {
  public:
    enum Action { Wait, Save, Select };
    void press();
    Action release();
    Action elapsed();
    Action received();
    void reset();
    bool busy() const {
        return pending;
    }

  private:
    Action advance();
    bool down = false, held = false, pending = false, ready = false;
};
} // namespace shutter
