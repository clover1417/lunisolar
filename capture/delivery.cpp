#include "delivery.h"
#include "notice.h"
#include <QApplication>
#include <QClipboard>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDesktopServices>
#include <QFile>
#include <QFileInfo>
#include <QMimeData>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QTimer>
#include <QUrl>

namespace shutter {
namespace {
bool spawn(const QString& program, const QStringList& args, const QString& token = {},
           const QString& input = {}) {
    QProcess job;
    job.setProgram(program);
    job.setArguments(args);
    job.setStandardInputFile(input.isEmpty() ? QProcess::nullDevice() : input);
    job.setStandardOutputFile(QProcess::nullDevice());
    job.setStandardErrorFile(QProcess::nullDevice());
    if (!token.isEmpty()) {
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("XDG_ACTIVATION_TOKEN", token);
        job.setProcessEnvironment(env);
    }
    return job.startDetached();
}
} // namespace
Delivery::Delivery(QObject* parent, const Options& options) : QObject(parent), config(options) {
    if (config.notify)
        Notice::listen(this, SLOT(token(uint, QString)));
}
QString Delivery::cli() {
    return QCoreApplication::applicationDirPath() + "/solar";
}
bool Delivery::detach(const QString& program, const QStringList& args) {
    return spawn(program, args);
}
QString Delivery::lunar() {
    const QString app = QCoreApplication::applicationDirPath() + "/lunar";
    return QFileInfo(app).isExecutable() && QFileInfo(app + "-gui").isExecutable() ? app : QString();
}
bool Delivery::hasEditor() const {
    return !qEnvironmentVariableIsEmpty("SOLAR_EDIT_PROVIDER") || !lunar().isEmpty() ||
           config.click.startsWith('/');
}
bool Delivery::launch(const QString& action, const QString& path) {
    if (action == "open" || action == "edit") {
        const auto provider =
            qEnvironmentVariable(action == "edit" ? "SOLAR_EDIT_PROVIDER" : "SOLAR_OPEN_PROVIDER");
        if (!provider.isEmpty())
            return spawn(cli(), {"run", provider, "--", path}, activation);
        if (const auto handler = lunar(); !handler.isEmpty())
            return spawn(handler, {action, path}, activation);
        if (action == "edit" && config.click.startsWith('/'))
            return spawn(config.click, {path}, activation);
        return QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    }
    if (action == "reveal") {
        const QString api = "org.freedesktop.FileManager1";
        auto show =
            QDBusMessage::createMethodCall(api, "/org/freedesktop/FileManager1", api, "ShowItems");
        show << QStringList{QUrl::fromLocalFile(path).toString()} << activation;
        auto reply = QDBusConnection::sessionBus().call(show, QDBus::Block, 1000);
        if (reply.type() == QDBusMessage::ReplyMessage)
            return true;
        return QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
    }
    return action.startsWith('/') && spawn(action, {path}, activation);
}
bool Delivery::copyPixels(const QImage& image, bool standalone) {
    if (!standalone && qApp->platformName() != "wayland") {
        QApplication::clipboard()->setImage(image);
    } else {
        QTemporaryFile data;
        if (!data.open() || !image.save(&data, "PNG") || !data.flush())
            return false;
        const auto wl =
            qApp->platformName() == "wayland" ? QStandardPaths::findExecutable("wl-copy") : QString();
        if (wl.isEmpty()) {
            if (!spawn(QCoreApplication::applicationFilePath(), {"--publish", "-", "--no-notify"}, {},
                       data.fileName()))
                return false;
        } else if (!spawn(wl, {"--type", "image/png"}, {}, data.fileName()))
            return false;
    }
    if (config.notify)
        notify("Selection copied", QString("%1 × %2 px").arg(image.width()).arg(image.height()), {});
    return true;
}
void Delivery::copy(const QString& path, const QString& color) {
    if (qApp->platformName() == "wayland" && path != "-") {
        const auto binary = QStandardPaths::findExecutable("wl-copy");
        const QStringList args = path.isEmpty() ? QStringList{"--type", "text/plain", color}
                                                : QStringList{"--type", "image/png"};
        if (!binary.isEmpty() && spawn(binary, args, {}, path))
            return;
        qWarning() << "wl-copy unavailable, attempting Qt clipboard";
    }
    auto* clipboard = QApplication::clipboard();
    if (path.isEmpty())
        clipboard->setText(color);
    else {
        QFile file(path);
        if (!(path == "-" ? file.open(stdin, QIODevice::ReadOnly) : file.open(QIODevice::ReadOnly)))
            return report(file.errorString());
        auto* data = new QMimeData;
        data->setData("image/png", file.readAll());
        clipboard->setMimeData(data);
    }
    if (transient) {
        owns = clipboard->ownsClipboard();
        connect(clipboard, &QClipboard::dataChanged, this, [this, clipboard] {
            owns = clipboard->ownsClipboard();
            idle();
        });
    }
}
void Delivery::publish(const QString& path, const QString& color, bool standalone, bool edit) {
    bool opened = false;
    if (!path.isEmpty()) {
        if (config.hook && !detach(cli(), {"hook", "after_capture", path}))
            report("Cannot start the after_capture hook");
        if (edit) {
            opened = launch("edit", path);
            if (!opened)
                report("Cannot open the screenshot editor");
            else if (!standalone) {
                if (config.copy)
                    copy(path, {});
                return;
            }
        }
    }
    if ((!config.notify || opened) && !config.copy)
        return;
    if (!standalone)
        return deliver(path, color, false);
    QStringList args{"--publish", path.isEmpty() ? color : path, "--on-click", config.click};
    if (!config.notify || opened)
        args << "--no-notify";
    if (!config.copy)
        args << "--no-copy";
    if (!detach(QCoreApplication::applicationFilePath(), args))
        report("Cannot start screenshot delivery");
}
void Delivery::deliver(const QString& path, const QString& color, bool temporary) {
    transient = temporary;
    if (config.copy)
        copy(path, color);
    if (config.notify) {
        if (path.isEmpty())
            notify(config.copy ? "Color copied" : "Color selected", color, {});
        else
            notify("Screenshot saved", QFileInfo(path).fileName(), path);
    }
    idle();
}
bool Delivery::recorded(const QString& path, const QString& warning, bool replay,
                        std::function<void()> more) {
    QString body = QFileInfo(path).fileName();
    if (!warning.isEmpty())
        body += "\n" + warning;
    transient = notify(replay ? "Replay saved" : "Recording saved", body, path, std::move(more));
    return transient;
}
bool Delivery::notify(const QString& title, const QString& body, const QString& path,
                      std::function<void()> more) {
    QStringList actions;
    if (!path.isEmpty()) {
        actions << "default"
                << (config.click == "edit"     ? "Edit"
                    : config.click == "reveal" ? "Show in folder"
                                               : "Open");
        const bool edit = config.click != "edit" && hasEditor();
        if (edit)
            actions << "edit" << "Edit";
        if (config.click != "reveal")
            actions << "reveal" << (more && edit ? "Folder" : "Show in folder");
        if (more)
            actions << "more" << "More";
    }
    const uint id = Notice::post(title, body, actions, Notice::Saved);
    if (!id)
        return false;
    if (path.isEmpty())
        return true;
    pending[id] = {path, {}, std::move(more)};
    shown.start();
    QTimer::singleShot(90000, this, [this, id, path] {
        if (pending.value(id).path == path)
            closed(id, 0);
    });
    return true;
}
void Delivery::report(const QString& error) {
    qCritical().noquote() << "Solar:" << error;
    if (config.notify)
        notify("Capture error", error, {});
}
void Delivery::clicked(uint id, QString key) {
    if (key == "more" && pending.value(id).more) {
        transient = false;
        return pending.take(id).more();
    }
    if (!pending.contains(id) || !(key == "default" || key == "edit" || key == "reveal"))
        return;
    auto item = pending.take(id);
    activation = item.activation;
    if (!launch(key == "default" ? config.click : key, item.path))
        report("Cannot launch the configured capture action");
    activation.clear();
    idle();
}
void Delivery::closed(uint id, uint) {
    pending.remove(id);
    idle();
}
void Delivery::token(uint id, QString value) {
    if (pending.contains(id))
        pending[id].activation = value;
}
bool Delivery::waiting() const {
    return !pending.isEmpty() && shown.elapsed() < 30'000;
}
void Delivery::idle() {
    if (transient && !owns && pending.isEmpty())
        QCoreApplication::quit();
}
} // namespace shutter
