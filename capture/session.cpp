#include "session.h"
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QStandardPaths>
#include <memory>

namespace shutter {
namespace {
constexpr int retryEvery = 60, replyWithin = 15000;

QRect regionOf(const QString& text) {
    static const QRegularExpression shape(R"(^(-?\d+),(-?\d+) (\d+)x(\d+)$)");
    const auto part = shape.match(text);
    return part.hasMatch() ? QRect(part.captured(1).toInt(), part.captured(2).toInt(),
                                   part.captured(3).toInt(), part.captured(4).toInt())
                           : QRect();
}
} // namespace

Status Status::read(const QJsonObject& data) {
    static const QHash<QString, State> states{
        {"preparing", Preparing}, {"ready", Ready}, {"recording", Recording}, {"paused", Paused},
        {"saving", Saving},       {"saved", Saved}, {"discarded", Discarded}, {"failed", Failed}};
    const auto whole = [&](const char* key, qint64 unknown) {
        return data[key].isDouble() ? qint64(data[key].toDouble()) : unknown;
    };
    Status s;
    s.state =
        states.value(data["state"].toString(), data["paused"].toBool() ? Status::Paused : Recording);
    s.ms = whole("ms", 0);
    s.bytes = whole("bytes", -1);
    s.freeBytes = whole("freeBytes", -1);
    s.limitMs = whole("limitMs", 0);
    s.limitBytes = whole("limitBytes", 0);
    s.dropped = whole("dropped", 0);
    s.minutesLeft = data["minutesLeft"].toDouble(-1);
    s.micLevel = data["micLevel"].toDouble(-1);
    s.soundLevel = data["soundLevel"].toDouble(-1);
    s.fps = data["fps"].toDouble();
    s.mic = data["mic"].toBool();
    s.micMuted = data["muted"].toBool();
    s.sound = data["sound"].toBool(data["soundLevel"].isDouble());
    s.soundMuted = data["soundMuted"].toBool();
    s.cameraOn = data["cameraOn"].toBool();
    s.camera = data["camera"].toBool(s.cameraOn || data["cameraBox"].isArray());
    s.direct = data["direct"].toBool();
    s.recovering = data["recovering"].toBool();
    s.replay = data["replay"].toBool();
    s.nested = s.replay && data["recording"].toBool();
    const auto box = data["cameraBox"].toArray();
    if (box.size() >= 3)
        s.cameraBox = {box[0].toDouble(), box[1].toDouble(), box[2].toDouble(), box[3].toDouble()};
    s.region = regionOf(data["region"].toString());
    s.size = {data["width"].toInt(), data["height"].toInt()};
    s.source = data["source"].toString();
    s.display = data["display"].toString();
    s.file = data["file"].toString();
    s.codec = data["codec"].toString();
    s.encoder = data["encoder"].toString();
    s.container = data["container"].toString();
    s.noticeCode = data["notice"]["code"].toString();
    s.notice = data["notice"]["text"].toString();
    return s;
}

QString Session::path() {
    return QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/solar-record.sock";
}
std::optional<Status> Session::probe(int timeout) {
    QLocalSocket socket;
    socket.connectToServer(path());
    if (!socket.waitForConnected(timeout))
        return {};
    socket.write("status\n");
    QByteArray text;
    QElapsedTimer clock;
    clock.start();
    while (!text.contains('\n') && clock.elapsed() < timeout * 4 && socket.waitForReadyRead(timeout))
        text += socket.readAll();
    const auto data = QJsonDocument::fromJson(text).object();
    return data.isEmpty() ? std::optional<Status>() : Status::read(data);
}

Session::Session(QObject* parent, QString where)
    : QObject(parent), address(where.isEmpty() ? path() : std::move(where)) {
    retry.setSingleShot(true);
    connect(&retry, &QTimer::timeout, this, &Session::dial);
}
void Session::open(int wait) {
    patience = wait;
    waited.start();
    failures = 0;
    heard = false;
    now = {};
    dial();
}
void Session::close() {
    retry.stop();
    if (line) {
        line->disconnect(this);
        line->deleteLater();
        line = nullptr;
    }
}
qint64 Session::ms() const {
    return now.ms + (now.state == Status::Recording && stamp.isValid() ? stamp.elapsed() : 0);
}
void Session::dial() {
    close();
    auto* socket = new QLocalSocket(this);
    line = socket;
    connect(socket, &QLocalSocket::connected, socket, [socket] { socket->write("watch\n"); });
    connect(socket, &QLocalSocket::readyRead, this, [this, socket] {
        while (line == socket && socket->canReadLine())
            take(socket->readLine().trimmed());
    });
    connect(socket, &QLocalSocket::errorOccurred, this, [this, socket] {
        if (line == socket)
            lost();
    });
    socket->connectToServer(address);
}
void Session::lost() {
    close();
    if (heard ? ++failures <= 2 : waited.elapsed() < patience)
        retry.start(retryEvery);
    else if (std::exchange(heard, false))
        emit vanished();
    else
        emit missing();
}
void Session::take(const QByteArray& text) {
    const auto data = QJsonDocument::fromJson(text).object();
    if (data.isEmpty())
        return;
    now = Status::read(data);
    stamp.start();
    failures = 0;
    if (!std::exchange(heard, true))
        emit opened();
    emit changed();
    if (now.over()) {
        close();
        heard = false;
        emit finished();
    }
}
void Session::send(const QString& command, Reply done) {
    auto* socket = new QLocalSocket(this);
    auto answered = std::make_shared<bool>(false);
    auto end = [socket, answered, done = std::move(done)](bool ok, const QByteArray& text) {
        if (std::exchange(*answered, true))
            return;
        socket->deleteLater();
        if (done)
            done(ok, text);
    };
    connect(socket, &QLocalSocket::connected, socket,
            [socket, command] { socket->write(command.toUtf8() + '\n'); });
    connect(socket, &QLocalSocket::readyRead, this, [socket, end] {
        if (!socket->canReadLine())
            return;
        const auto text = socket->readLine().trimmed();
        end(text != "error", text);
    });
    connect(socket, &QLocalSocket::errorOccurred, this, [end] { end(false, {}); });
    QTimer::singleShot(replyWithin, socket, [end] { end(false, {}); });
    socket->connectToServer(address);
}
} // namespace shutter
