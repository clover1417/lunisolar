#pragma once
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTimer>
#include <functional>
#include <unistd.h>
#include <vector>

namespace shutter {

class Reload final : public QObject {
    QString launcher;
    QStringList launch, files;
    QByteArray current;
    QFileSystemWatcher watcher;
    QTimer settle;
    std::function<bool()> idle;
    std::function<void(QString)> rejected;

    QByteArray contents() const {
        QByteArray all;
        for (const auto& path : files) {
            QFile file(path);
            all += file.open(QFile::ReadOnly) ? file.readAll() : QByteArray();
            all += '\0';
        }
        return all;
    }
    void watch() {
        for (const auto& path : files) {
            QFileInfo folder(QFileInfo(path).absolutePath());
            while (!folder.exists() && !folder.isRoot())
                folder.setFile(folder.absolutePath());
            QStringList targets{folder.absoluteFilePath()};
            if (QFileInfo::exists(path))
                targets << path;
            for (const auto& target : targets)
                if (!watcher.files().contains(target) && !watcher.directories().contains(target))
                    watcher.addPath(target);
        }
    }
    void check() {
        watch();
        const auto now = contents();
        if (now == current)
            return;
        if (!idle()) {
            settle.start(1000);
            return;
        }
        current = now;
        QProcess test;
        test.start(launcher, {"config", "check"});
        if (!test.waitForFinished(3000) || test.exitStatus() != QProcess::NormalExit || test.exitCode()) {
            rejected(QString::fromUtf8(test.readAllStandardError()).trimmed());
            return;
        }
        QCoreApplication::exit(code);
    }

  public:
    static constexpr int code = 75;

    Reload(QString program, std::function<bool()> idle, std::function<void(QString)> rejected)
        : launcher(std::move(program)), idle(std::move(idle)), rejected(std::move(rejected)) {
        const auto plan = QJsonDocument::fromJson(qgetenv("SOLAR_RELOAD")).object();
        for (const auto& value : plan["launch"].toArray())
            launch << value.toString();
        for (const auto& value : plan["files"].toArray())
            files << value.toString();
        if (launch.isEmpty())
            return;
        settle.setSingleShot(true);
        connect(&settle, &QTimer::timeout, this, [this] { check(); });
        const auto changed = [this] { settle.start(200); };
        connect(&watcher, &QFileSystemWatcher::fileChanged, this, changed);
        connect(&watcher, &QFileSystemWatcher::directoryChanged, this, changed);
        current = contents();
        watch();
    }
    int restart() const {
        QList<QByteArray> words{QFile::encodeName(launcher)};
        for (const auto& word : launch)
            words << word.toLocal8Bit();
        std::vector<char*> argv;
        for (auto& word : words)
            argv.push_back(word.data());
        argv.push_back(nullptr);
        execv(argv[0], argv.data());
        qCritical("Solar could not restart with the new settings");
        return 1;
    }
};
} // namespace shutter
