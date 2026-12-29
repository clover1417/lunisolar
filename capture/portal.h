#pragma once
#include <QDBusMessage>
#include <QObject>
#include <QTimer>
#include <QVariantMap>
#include <functional>
namespace shutter {
inline const QString desktopService = "org.freedesktop.portal.Desktop";
inline const QString desktopPath = "/org/freedesktop/portal/desktop";
class PortalRequest : public QObject {
    Q_OBJECT
  public:
    using Reply = std::function<void(uint, const QVariantMap&, QString)>;
    explicit PortalRequest(QObject* owner);
    void send(QString api, QString method, QVariantList params, QVariantMap options, Reply callback);
  private slots:
    void response(uint result, QVariantMap data);

  private:
    void finish(uint status, QVariantMap results, QString error);
    bool listen(const QString& requestPath);
    QString path;
    Reply callback;
    QTimer timeout;
};
void portalScreenshot(QObject* context, bool window, std::function<void(QString, QString)> done);
} // namespace shutter
