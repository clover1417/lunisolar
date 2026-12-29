#pragma once
#include <QElapsedTimer>
#include <QJsonObject>
#include <QLocalSocket>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QTimer>
#include <functional>
#include <optional>

namespace shutter {

// What the recorder says about itself. Unknown numbers are -1, unknown texts are empty.
struct Status {
    enum State { Preparing, Ready, Recording, Paused, Saving, Saved, Discarded, Failed };
    State state = Preparing;
    qint64 ms = 0, bytes = -1, freeBytes = -1, limitMs = 0, limitBytes = 0, dropped = 0;
    double minutesLeft = -1, micLevel = -1, soundLevel = -1, fps = 0;
    bool mic = false, micMuted = false, sound = false, soundMuted = false;
    bool camera = false, cameraOn = false, direct = false, recovering = false;
    bool replay = false, nested = false;
    QRectF cameraBox;
    QRect region;
    QSize size;
    QString source, display, file, codec, encoder, container, noticeCode, notice;

    static Status read(const QJsonObject& data);
    bool live() const {
        return state == Recording || state == Paused;
    }
    bool over() const {
        return state >= Saved;
    }
    bool filming() const {
        return !replay || nested;
    }
};

class Session final : public QObject {
    Q_OBJECT
  public:
    using Reply = std::function<void(bool, QByteArray)>;

    explicit Session(QObject* parent, QString address = {});
    static QString path();
    static std::optional<Status> probe(int timeout = 150);

    void open(int patience = 0);
    void close();
    void send(const QString& command, Reply done = {});
    const Status& status() const {
        return now;
    }
    qint64 ms() const;
    bool connected() const {
        return heard;
    }

  signals:
    void opened();
    void changed();
    void finished();
    void vanished();
    void missing();

  private:
    void dial();
    void lost();
    void take(const QByteArray& text);
    QString address;
    QPointer<QLocalSocket> line;
    QTimer retry;
    QElapsedTimer waited, stamp;
    int patience = 0, failures = 0;
    bool heard = false;
    Status now;
};
} // namespace shutter
