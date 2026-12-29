#include "desktop.h"
#include "library.h"
#include "shortcuts.h"
#include <QApplication>
#include <QCursor>
#include <QDeadlineTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocalSocket>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#ifdef HAVE_XCB
#include "backends.h"
#include <xcb/xcb.h>
#endif

namespace shutter {
namespace {
bool onHyprland() {
    return !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE");
}
bool onSway() {
    return !qEnvironmentVariableIsEmpty("SWAYSOCK");
}
bool onX11() {
    return qApp->platformName() == "xcb" && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY");
}
QRect rectOf(const QJsonObject& data) {
    return {data["x"].toInt(), data["y"].toInt(), data["width"].toInt(), data["height"].toInt()};
}
QByteArray askHyprland(const QByteArray& request) {
    const auto signature = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
    if (signature.isEmpty() || signature.contains('/'))
        return {};
    QLocalSocket socket;
    socket.connectToServer(runtime("hypr/" + signature + "/.socket.sock"));
    if (!socket.waitForConnected(200))
        return {};
    socket.write(request);
    QByteArray data;
    QDeadlineTimer deadline(400);
    while (socket.state() == QLocalSocket::ConnectedState && !deadline.hasExpired())
        if (socket.waitForReadyRead(int(deadline.remainingTime())))
            data += socket.readAll();
    return data + socket.readAll();
}
} // namespace

QJsonDocument hyprland(const QByteArray& request) {
    return QJsonDocument::fromJson(askHyprland("j/" + request));
}
QJsonDocument sway(quint32 request) {
    QLocalSocket socket;
    socket.connectToServer(qEnvironmentVariable("SWAYSOCK"));
    if (!onSway() || !socket.waitForConnected(200))
        return {};
    // Messages start with the i3 mark and two numbers in the byte order of this machine.
    const quint32 head[]{0, request};
    socket.write("i3-ipc", 6);
    socket.write(reinterpret_cast<const char*>(head), sizeof head);
    QDeadlineTimer deadline(400);
    const auto wait = [&](qint64 size) {
        while (socket.bytesAvailable() < size)
            if (deadline.hasExpired() || !socket.waitForReadyRead(int(deadline.remainingTime())))
                return false;
        return true;
    };
    quint32 answer[2];
    if (!wait(14) || socket.read(6) != "i3-ipc" ||
        socket.read(reinterpret_cast<char*>(answer), sizeof answer) != sizeof answer ||
        answer[0] > 16 * 1024 * 1024 || !wait(answer[0]))
        return {};
    return QJsonDocument::fromJson(socket.read(answer[0]));
}

QList<Room> rooms() {
    QList<Room> list;
    for (const auto* screen : QGuiApplication::screens())
        list << Room{screen->name(), screen->geometry(), screen->availableGeometry()};
    if (qApp->platformName() != "wayland")
        return list;
    if (onHyprland()) {
        for (const QJsonValue monitor : hyprland("monitors").array())
            for (auto& room : list)
                if (const auto taken = monitor["reserved"].toArray();
                    room.name == monitor["name"].toString() && taken.size() == 4)
                    room.usable = room.area.adjusted(taken[0].toInt(), taken[1].toInt(),
                                                     -taken[2].toInt(), -taken[3].toInt());
    } else if (onSway()) {
        constexpr quint32 workspaces = 1;
        for (const QJsonValue space : sway(workspaces).array())
            for (auto& room : list)
                if (space["visible"].toBool() && room.name == space["output"].toString())
                    room.usable = rectOf(space["rect"].toObject()) & room.area;
    }
    return list;
}
QScreen* screenOf(const Room& room) {
    for (auto* screen : QGuiApplication::screens())
        if (screen->name() == room.name)
            return screen;
    return QGuiApplication::primaryScreen();
}

namespace {
QRect scaled(const QRect& area, bool toPixels) {
    if (!onX11() || area.isEmpty())
        return area;
    for (const auto* screen : QGuiApplication::screens()) {
        const auto ratio = screen->devicePixelRatio();
        const auto origin = screen->geometry().topLeft();
        const QRect pixels(origin, (QSizeF(screen->geometry().size()) * ratio).toSize());
        if (!(toPixels ? screen->geometry() : pixels).contains(area.center()))
            continue;
        const auto by = toPixels ? ratio : 1 / ratio;
        const QPointF from = QPointF(area.topLeft() - origin) * by;
        const QPointF to = QPointF(area.topLeft() + QPoint(area.width(), area.height()) - origin) * by;
        return {origin + from.toPoint(), origin + to.toPoint() - QPoint(1, 1)};
    }
    return area;
}
} // namespace
QRect fromRecorder(const QRect& area) {
    return scaled(area, false);
}
QRect toRecorder(const QRect& area) {
    return scaled(area, true);
}

std::optional<QPoint> pointer() {
    if (onX11())
        return QCursor::pos();
    if (!onHyprland())
        return {};
    const auto at = hyprland("cursorpos").object();
    return at.isEmpty() ? std::optional<QPoint>() : QPoint(at["x"].toInt(), at["y"].toInt());
}

QString frontApp() {
    if (onHyprland())
        return hyprland("activewindow")["class"].toString();
    if (onSway()) {
        constexpr quint32 tree = 4;
        QList<QJsonObject> nodes{sway(tree).object()};
        while (!nodes.isEmpty()) {
            const auto node = nodes.takeLast();
            if (node["focused"].toBool() && node["type"].toString().endsWith("con")) {
                const auto name = node["app_id"].toString();
                return name.isEmpty() ? node["window_properties"]["class"].toString() : name;
            }
            for (const auto* branch : {"nodes", "floating_nodes"})
                for (const auto& child : node[branch].toArray())
                    nodes << child.toObject();
        }
        return {};
    }
#ifdef HAVE_XCB
    if (auto* x = qApp->nativeInterface<QNativeInterface::QX11Application>();
        x && onX11() && x->connection()) {
        auto* c = x->connection();
        const auto window = activeX11Window();
        if (!window)
            return {};
        auto* reply = xcb_get_property_reply(
            c, xcb_get_property(c, 0, window, XCB_ATOM_WM_CLASS, XCB_ATOM_STRING, 0, 256), nullptr);
        const QByteArray names(reply ? static_cast<const char*>(xcb_get_property_value(reply)) : "",
                               reply ? xcb_get_property_value_length(reply) : 0);
        std::free(reply);
        return QString::fromUtf8(names.split('\0').value(1));
    }
#endif
    return {};
}

QString keyName(const QString& trigger) {
    static const QHash<QString, QString> names{
        {"logo", "Super"}, {"super", "Super"},  {"meta", "Super"},  {"mod4", "Super"},
        {"ctrl", "Ctrl"},  {"control", "Ctrl"}, {"shift", "Shift"}, {"alt", "Alt"},
        {"mod1", "Alt"},   {"print", "Print"}};
    QStringList parts;
    for (const auto& part : trigger.split('+', Qt::SkipEmptyParts)) {
        const auto word = part.trimmed().remove('<').remove('>');
        parts << names.value(word.toLower(), word.size() == 1 ? word.toUpper() : word);
    }
    return parts.join(" + ");
}
namespace {
QString bindName(const QJsonValue& bind) {
    static constexpr std::pair<int, const char*> held[]{
        {64, "Super"}, {4, "Ctrl"}, {8, "Alt"}, {1, "Shift"}};
    QStringList parts;
    for (const auto& [bit, name] : held)
        if (bind["modmask"].toInt() & bit)
            parts << name;
    return keyName((parts << bind["key"].toString()).join('+'));
}
QJsonObject serviceKeys() {
    QFile file(runtime("solar-keys.json"));
    return file.open(QFile::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object()
                                      : QJsonObject();
}
} // namespace
void rememberKey(const QString& id, const QString& name) {
    auto all = serviceKeys();
    if (all[id].toString() == name)
        return;
    all[id] = name;
    QSaveFile file(runtime("solar-keys.json"));
    if (file.open(QFile::WriteOnly)) {
        file.write(QJsonDocument(all).toJson(QJsonDocument::Compact));
        file.commit();
    }
}
void forgetKeys() {
    QFile::remove(runtime("solar-keys.json"));
}
Keys keys() {
    Keys found;
    const bool service = Shortcuts::running();
    if (service) {
        const auto known = serviceKeys();
        found.capture = known["capture"].toString();
        found.edit = known["edit"].toString();
        found.window = known["window"].toString();
        found.record = known["record"].toString();
        found.recordNow = known["record-now"].toString();
        found.replay = known["save-replay"].toString();
    }
    const auto sort = [&](const QString& command, const QString& name) {
        if (command.contains("record choose"))
            found.record = name;
        else if (command.contains("record toggle"))
            found.recordNow = name;
        else if (command.contains("record save"))
            found.replay = name;
        else if (command.contains("solar --press") && service)
            (command.contains("--edit")     ? found.edit
             : command.contains("--window") ? found.window
                                            : found.capture) = name;
    };
    // Lua binds hide the command they run, so those are known by the description in our examples.
    static const QHash<QString, QString> described{{"Solar record", "record choose"},
                                                   {"Solar record now", "record toggle"},
                                                   {"Solar replay", "record save"}};
    for (const QJsonValue bind : hyprland("binds").array()) {
        const auto said = bind["description"].toString();
        const int held = bind["modmask"].toInt();
        if (service && said.isEmpty() && bind["key"].toString() == "Print" && !bind["release"].toBool())
            sort(held == 4   ? "solar --press --edit"
                 : held == 1 ? "solar --press --window"
                 : !held     ? "solar --press"
                             : "",
                 bindName(bind));
        else
            sort(described.value(said, bind["arg"].toString()), bindName(bind));
    }
    if (onSway()) {
        constexpr quint32 config = 9;
        static const QRegularExpression bind(R"(^\s*bindsym\s+((?:--\S+\s+)*)(\S+)\s+exec\s+(.*)$)",
                                             QRegularExpression::MultilineOption);
        const auto text = sway(config)["config"].toString();
        for (const auto& match : bind.globalMatch(text))
            sort(match.captured(3), keyName(match.captured(2)));
    }
    found.print = !found.capture.isEmpty();
    return found;
}
} // namespace shutter
