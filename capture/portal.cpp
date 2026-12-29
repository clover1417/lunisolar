#include "portal.h"
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QUrl>
#include <QUuid>
namespace shutter {
namespace {
const QString requestApi = "org.freedesktop.portal.Request";
}
PortalRequest::PortalRequest(QObject* owner) : QObject(owner) {
    timeout.setSingleShot(true);
    connect(&timeout, &QTimer::timeout, this, [this] {
        QDBusConnection::sessionBus().send(
            QDBusMessage::createMethodCall(desktopService, path, requestApi, "Close"));
        finish(2, {}, "Desktop portal timed out");
    });
}

bool PortalRequest::listen(const QString& requestPath) {
    auto bus = QDBusConnection::sessionBus();
    if (!path.isEmpty())
        bus.disconnect(desktopService, path, requestApi, "Response", this,
                       SLOT(response(uint, QVariantMap)));
    path = requestPath;
    return bus.connect(desktopService, path, requestApi, "Response", this,
                       SLOT(response(uint, QVariantMap)));
}

void PortalRequest::send(QString api, QString method, QVariantList params, QVariantMap options,
                         Reply cb) {
    callback = std::move(cb);
    auto bus = QDBusConnection::sessionBus();
    auto token = "solar_" + QUuid::createUuid().toString(QUuid::Id128);
    const auto sender = bus.baseService().mid(1).replace('.', '_');
    if (!bus.isConnected() || !listen(desktopPath + "/request/" + sender + "/" + token)) {
        finish(2, {}, "No desktop portal connection");
        return;
    }
    auto msg = QDBusMessage::createMethodCall(desktopService, desktopPath, api, method);
    options["handle_token"] = token;
    params << options;
    msg.setArguments(params);
    timeout.start(90000);
    auto* watch = new QDBusPendingCallWatcher(bus.asyncCall(msg, 5000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, watch] {
        QDBusPendingReply<QDBusObjectPath> reply = *watch;
        if (reply.isError())
            finish(2, {}, reply.error().message());
        else if (reply.value().path() != path && !listen(reply.value().path()))
            finish(2, {}, "Failed to subscribe to portal response");
    });
}
void PortalRequest::finish(uint status, QVariantMap results, QString error) {
    if (!callback)
        return;
    timeout.stop();
    deleteLater();
    auto done = std::move(callback);
    callback = {};
    done(status, results, error);
}
void PortalRequest::response(uint status, QVariantMap results) {
    finish(status, std::move(results), status ? "Desktop portal declined the request" : QString());
}

void portalScreenshot(QObject* context, bool window, std::function<void(QString, QString)> done) {
    const QString api = "org.freedesktop.portal.Screenshot";
    QVariantMap options{{"interactive", false}};
    if (window) {
        QDBusInterface interface(desktopService, desktopPath, api, QDBusConnection::sessionBus());
        interface.setTimeout(3000);
        if (!(interface.property("AvailableTargets").toUInt() & 8U)) {
            done({}, "Active window capture is unavailable on this desktop");
            return;
        }
        options["target"] = 8U;
    }
    auto* request = new PortalRequest(context);
    request->send(api, "Screenshot", {QString()}, options,
                  [done = std::move(done)](uint status, const QVariantMap& results, QString error) {
                      if (status) {
                          done({}, status == 1 ? QString() : error);
                          return;
                      }
                      const QUrl uri(results.value("uri").toString());
                      if (!uri.isLocalFile() || uri.toLocalFile().isEmpty())
                          done({}, "Desktop portal returned no local image");
                      else
                          done(uri.toLocalFile(), {});
                  });
}
} // namespace shutter
