#pragma once
#include "surface.h"
#include <QElapsedTimer>
#include <QTimer>

namespace look {
class Tap;
}
namespace shutter {

class Countdown final : public Surface {
    Q_OBJECT
  public:
    Countdown(QScreen* screen, const QRect& subject, const QString& about);
    void wait();
    void start(int seconds);

  signals:
    void done();
    void cancelled();

  protected:
    void paintEvent(QPaintEvent*) override;
    void keyPressEvent(QKeyEvent* event) override;

  private:
    QRect subject, bar;
    QPoint dial;
    QString about;
    QElapsedTimer clock;
    QTimer tick;
    int length = 0;
    look::Tap *cancel, *now;
};
} // namespace shutter
