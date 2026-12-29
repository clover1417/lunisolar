#pragma once
#include "place.h"
#include "session.h"
#include "surface.h"
#include <QLocalServer>

namespace shutter {
class Countdown;
class Transport;
class Tray;

class Controls final : public QObject {
    Q_OBJECT
  public:
    Controls(bool fresh, bool summoned, QStringList extra);
    ~Controls() override;
    static QString address();

  private:
    enum Presence { Unknown, Standing, Visiting, Absent };
    class Frame;
    class Indicator;
    class Mark;
    Session session{this};
    QLocalServer door;
    std::unique_ptr<Frame> frame;
    std::unique_ptr<Indicator> indicator;
    Transport* bar = nullptr;
    std::unique_ptr<Surface> ghost;
    QList<Mark*> marks;
    QPointer<Countdown> count;
    Tray* tray = nullptr;
    Presence presence = Unknown;
    Place spot;
    QTimer visit, watch;
    QPointF held;
    Place target;
    bool opening = false;
    qint64 engine = 0;
    QStringList extra;
    bool fresh, wanted, went = false, leaving = false;
    bool pendingSkip = false, concealed = false;

    QString setting(const QString& name, const QString& otherwise) const;
    void launch();
    void refused(const QString& reason);
    void step();
    void countDown();
    void go();
    void cancel();
    void live();
    void listen();
    QRect subject() const;
    bool seen() const;
    Presence decide() const;
    Place find(bool chosen) const;
    void settle();
    void appear();
    void withdraw(std::function<void()> then = {});
    void summon();
    void conceal();
    void indicate();
    void mark();
    bool eventFilter(QObject* object, QEvent* event) override;
    void drag(QWidget* handle, QPoint offset);
    void drop(QWidget* handle);
    void stop();
    void resume();
    void screenshot();
    void ended();
    void broken();
    void leave(int code = 0);
};
int recordingControls(bool fresh, bool summoned, const QStringList& extra);
int recordingNotice();
int recordingStarted(bool replay);
} // namespace shutter
