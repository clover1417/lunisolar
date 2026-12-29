#pragma once
#include "session.h"
#include <QIcon>
#include <QMenu>
#include <QSystemTrayIcon>

namespace shutter {

enum class Mark { None, Recording, Paused, Replay };
QPixmap trayPicture(int size, Mark mark);
QIcon trayIcon(Mark mark);

class Tray final : public QObject {
    Q_OBJECT
  public:
    Tray(QObject* parent, Session& session);
    static bool possible();
    void refresh();

  signals:
    void open();
    void stop();
    void discard();
    void lastRecording();
    void folder();

  private:
    Session& session;
    QSystemTrayIcon item;
    QMenu menu;
    QAction *show, *halt, *pause, *microphone, *sound, *replay, *last, *files, *drop;
    Mark mark = Mark::None;
    QString tip;
};
} // namespace shutter
