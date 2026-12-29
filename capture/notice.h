#pragma once
#include <QObject>
#include <functional>

namespace shutter {
// A desktop notification with buttons. The first action also answers a click on the notification,
// because some desktops show no buttons.
class Notice final : public QObject {
    Q_OBJECT
  public:
    enum Duration { Brief = 2000, Saved = 5000, Standard = 12000, Persistent = 0 };
    struct Action {
        QString name;
        std::function<void()> run;
    };
    Notice(QObject* parent, QString title, QString body, QList<Action> actions,
           Duration duration = Standard);
    static uint post(const QString& title, const QString& body, const QStringList& actions,
                     Duration duration, uint replace = 0);
    static void listen(QObject* receiver, const char* token = nullptr);
    void show();
    void withdraw();

  signals:
    void dismissed();

  private slots:
    void clicked(uint id, QString key);
    void closed(uint id, uint reason);

  private:
    QString title, body;
    QList<Action> actions;
    Duration duration;
    uint shown = 0;
};
} // namespace shutter
