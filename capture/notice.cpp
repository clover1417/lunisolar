#include "notice.h"
#include <QCoreApplication>
#include <QFileInfo>
#include <QUrl>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusReply>
#include <QTimer>
#include <QVariantMap>

namespace shutter {
namespace {
const QString service = "org.freedesktop.Notifications";
const QString endpoint = "/org/freedesktop/Notifications";
constexpr int again = 1000;
constexpr uint answeredOrExpired = 1, byPerson = 2;

QString notificationIcon() {
    const auto path = QCoreApplication::applicationDirPath() +
                      "/../share/icons/hicolor/scalable/apps/org.lunarsolar.Solar.svg";
    const auto file = QFileInfo(path).canonicalFilePath();
    return file.isEmpty() ? QStringLiteral("org.lunarsolar.Solar") : QUrl::fromLocalFile(file).toString();
}
} // namespace

Notice::Notice(QObject* parent, QString title, QString body, QList<Action> actions, Duration duration)
    : QObject(parent), title(std::move(title)), body(std::move(body)), actions(std::move(actions)),
      duration(duration) {
    listen(this);
}
void Notice::listen(QObject* receiver, const char* token) {
    auto bus = QDBusConnection::sessionBus();
    bus.connect(service, endpoint, service, "ActionInvoked", receiver, SLOT(clicked(uint, QString)));
    bus.connect(service, endpoint, service, "NotificationClosed", receiver, SLOT(closed(uint, uint)));
    if (token)
        bus.connect(service, endpoint, service, "ActivationToken", receiver, token);
}
uint Notice::post(const QString& title, const QString& body, const QStringList& actions,
                  Duration duration, uint replace) {
    auto call = QDBusMessage::createMethodCall(service, endpoint, service, "Notify");
    QVariantMap hints{{"desktop-entry", "org.lunarsolar.Solar.Capture"}};
    if (duration == Persistent) {
        hints["urgency"] = QVariant::fromValue(uchar(2));
        hints["resident"] = true;
    }
    call << "Solar" << replace << notificationIcon() << title << body.toHtmlEscaped() << actions
         << hints << int(duration);
    const QDBusReply<uint> reply = QDBusConnection::sessionBus().call(call, QDBus::Block, 1000);
    if (reply.isValid())
        return reply.value();
    qWarning().noquote() << "Notifications:" << reply.error().message();
    return 0;
}
void Notice::show() {
    QStringList offered;
    for (int i = 0; i < actions.size(); ++i)
        offered << (i ? QString::number(i) : QString("default")) << actions[i].name;
    shown = post(title, body, offered, duration, shown);
    if (!shown)
        QTimer::singleShot(0, this, &Notice::dismissed);
}
void Notice::withdraw() {
    if (!shown)
        return;
    auto call = QDBusMessage::createMethodCall(service, endpoint, service, "CloseNotification");
    call << std::exchange(shown, 0);
    QDBusConnection::sessionBus().call(call, QDBus::NoBlock);
}
void Notice::clicked(uint id, QString key) {
    if (id != shown)
        return;
    const int i = key == "default" ? 0 : key.toInt();
    if (i < 0 || i >= actions.size() || (i == 0 && key != "default"))
        return;
    const auto run = actions[i].run;
    if (duration != Persistent)
        withdraw();
    run();
}
void Notice::closed(uint id, uint reason) {
    if (id != shown)
        return;
    shown = 0;
    if (duration == Persistent && (reason == answeredOrExpired || reason == byPerson))
        QTimer::singleShot(again, this, &Notice::show);
    else
        emit dismissed();
}
} // namespace shutter
