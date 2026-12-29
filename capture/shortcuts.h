#pragma once
#include <QDBusObjectPath>
#include <QLocalServer>
#include <QLockFile>
#include <QVariantMap>
#include <functional>
#include <memory>
namespace shutter {
// Letters that reach the callback: p, e and w for Print down on its own, with Ctrl and with Shift,
// r and u for Print up, t and y for the record key down and up, s for saving a replay.
class Shortcuts final : public QObject {
    Q_OBJECT
  public:
    explicit Shortcuts(QObject* parent);
    ~Shortcuts() override;
    bool start(bool automatic, std::function<void(char)> callback);
    static bool send(char input);
    static bool running();

  private:
    std::function<void(char)> trigger;
    std::unique_ptr<QLockFile> lock;
    QLocalServer control;
    QString session;
    void portal();
    bool x11();
  private slots:
    void activated(QDBusObjectPath handle, QString shortcut, qulonglong time, QVariantMap options);
    void deactivated(QDBusObjectPath handle, QString shortcut, qulonglong time, QVariantMap options);
};
} // namespace shutter
