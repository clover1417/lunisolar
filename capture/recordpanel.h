#pragma once
#include "core.h"
#include <QJsonObject>
#include <QPointer>
#include <QWidget>
#include <functional>

class QScrollArea;
class QVariantAnimation;
class QLabel;
namespace look {
class Tap;
class Switch;
} // namespace look
namespace shutter {
struct ModeTabs {
    static constexpr int height = 56, wide = 130, compact = 40;
    int center = 0, top = 0, span = wide;
    bool single = false;
    QRect hit(bool record) const;
    void paint(QPainter& p, bool recording, bool hover, qreal progress) const;
    static void shade(QPainter& p, QSize size, bool bottom);
};
class RecordPanel : public QWidget {
    const Frame& frame;
    QWidget *side, *content = nullptr;
    QScrollArea* viewport;
    QVariantAnimation* slide;
    look::Tap *startButton, *nowButton;
    QPointer<look::Tap> replayButton;
    QString saveKey;
    int replaySeconds = 300;
    bool animate, tabHover = false;
    QLabel* notice;
    QString mode, page, problem;
    QJsonObject catalog, picked, candidate, defaults;
    QString mic, sound, mutedSound, display;
    QString camera, lastCamera, cameraBox, cameraShape;
    bool mirror = false;
    QString sourceLabel(const QString& input) const;
    QStringList apps;
    QRect selection, initial;
    QPoint start;
    QRect dragCanvas;
    QRect canvas() const;
    QRect mapBox(QRect area, QRect canvas) const;
    Qt::Edges edges;
    bool fromScreen = false, drag = false, moving = false, collapsed = false, flipped = false,
         armedReplay = false;
    bool keepPointer = true;
    int countdown = 3;
    double ratio = 0;
    void change(QString id);
    void options(QString id = {});
    enum class Start { Normal, Now, Replay };
    void record(Start how = Start::Normal);
    void arrange();
    void refresh();
    void readDefaults(bool initial = true);
    void avoidSelection();
    ModeTabs tabs;
    qreal progress = 1;
    bool departing = false;
    int sideX(int w) const;
    QRect labelArea(QRect box) const;
    QRect view(QRect area) const;
    QPoint position(QPoint local) const;
    Qt::Edges near(QPoint point) const;
    bool eventFilter(QObject*, QEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void paintEvent(QPaintEvent*) override;

  public:
    std::function<void(QRect)> back;
    std::function<void(QStringList)> launch;
    std::function<int(QRect, int, bool)> snap;
    std::function<void()> cancel;
    RecordPanel(QWidget* parent, const Frame& data, QRect selected, bool motion, ModeTabs layout = {});
    void reveal(qreal amount);
    void retire();
    void keyPressEvent(QKeyEvent*) override;
};
} // namespace shutter
