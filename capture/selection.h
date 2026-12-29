#pragma once
#include "../gui/board.h"
#include "../gui/words.h"
#include "core.h"
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QWidget>
#include <functional>

namespace Insight { class Lens; }
class QProcess;

namespace shutter {
class Selection final : public QObject {
  public:
    enum class Result { Save, Copy, Search };
    using Callback = std::function<void(QImage, QString, Result)>;
    Selection(QObject* parent, Snapshot data, bool color, Callback callback, bool adjust = false);
    ~Selection() override;
    void show();
    void cancel();

  private:
    class Pane;
    Snapshot scene;
    bool picking;
    Callback done;
    QList<QPointer<Pane>> panes;
    Pane *active = nullptr, *writer = nullptr, *recorder = nullptr;
    bool hidden = false;
    bool dragging = false, moving = false;
    QPoint point, start, last;
    QRect box, baseline, initialBox;
    bool adjust, chosen = false, reposition = false;
    bool snapX = false, snapY = false;
    Qt::Edges edges;
    QList<QRect> windows;
    void findWindows();
    Document doc;
    Board board{doc};
    bool drawable() const {
        return chosen && enabledInk && !picking;
    }
    QString note;
    QTimer noteEnd;
    void say(const QString& message);
    void copyMarks();
    bool pasteMarks();
    bool enabledSearch = qgetenv("SOLAR_OVERLAY_SEARCH") != "0";
    QString provider = qEnvironmentVariable("SOLAR_OVERLAY_PROVIDER");
    QPointer<Insight::Lens> upload;
    QPointer<QProcess> searchJob;
    QString searchError;
    bool enabledInk = qgetenv("SOLAR_OVERLAY_INK") != "0";
    bool enabledText = qgetenv("SOLAR_OVERLAY_TEXT") != "0";
    bool motionEnabled = qgetenv("SOLAR_OVERLAY_MOTION") != "0";
    QUrl link;
    QTimer detect;
    int revision = 0;
    Words::Picker words;
    QSize textSize;
    bool reading = false, selectingText = false;
    void leaveText();
    void copyText(const QString& value);
    void changed();
    void readText();
    bool searching() const;
    void stopSearch();
    void search();
    QImage render(const QRect& region) const;
    QImage render() const {
        return render(box);
    }
    void history(bool back);
    void update();
    void finish(QImage image, QString color, Result action = Result::Save);
    void confirm(Result action = Result::Save);
};
} // namespace shutter
