#pragma once
#include "core.h"
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <functional>

namespace shutter {
class Delivery final : public QObject {
    Q_OBJECT
  public:
    explicit Delivery(QObject* parent, const Options& options);
    bool copyPixels(const QImage& image, bool standalone);
    void publish(const QString& path, const QString& color, bool standalone, bool edit);
    void deliver(const QString& path, const QString& color, bool temporary);
    void report(const QString& error);
    bool recorded(const QString& path, const QString& warning, bool replay, std::function<void()> more);
    bool waiting() const;
    bool hasEditor() const;
    bool launch(const QString& action, const QString& path);
    static bool detach(const QString& program, const QStringList& args);
    static QString cli();
  private slots:
    void clicked(uint id, QString key);
    void closed(uint id, uint reason);
    void token(uint id, QString value);

  private:
    Options config;
    struct Item {
        QString path, activation;
        std::function<void()> more;
    };
    QHash<uint, Item> pending;
    QElapsedTimer shown;
    bool transient = false;
    bool owns = false;
    QString activation;
    void idle();
    static QString lunar();
    bool notify(const QString& title, const QString& body, const QString& path,
                std::function<void()> more = {});
    void copy(const QString& path, const QString& color);
};
} // namespace shutter
