#include "shortcuts.h"
#include "desktop.h"
#include "portal.h"
#include <QCryptographicHash>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMetaType>
#include <QDir>
#include <QGuiApplication>
#include <QLocalSocket>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QUuid>
#ifdef HAVE_XCB
#include <xcb/xcb_keysyms.h>
#endif
namespace shutter {
namespace {
const QString shortcutsApi = "org.freedesktop.portal.GlobalShortcuts";
QString socketName() {
    const auto wayland = qgetenv("WAYLAND_DISPLAY");
    const auto seat = wayland.isEmpty() ? ":" + qgetenv("DISPLAY") : wayland + ":";
    const auto hash = QCryptographicHash::hash(seat, QCryptographicHash::Sha256).toHex().left(12);
    return QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/solar-capture-" + hash;
}
using Pairs = QList<std::pair<QString, QVariantMap>>;
void shortcutError(const QString& error) {
    qWarning().noquote() << "Solar shortcuts:" << error
                         << "Manual --press/--release controls remain available.";
}
} // namespace

Shortcuts::Shortcuts(QObject* parent) : QObject(parent) {}
Shortcuts::~Shortcuts() {
    if (control.isListening())
        forgetKeys();
    if (!session.isEmpty())
        QDBusConnection::sessionBus().send(QDBusMessage::createMethodCall(
            desktopService, session, "org.freedesktop.portal.Session", "Close"));
}
bool Shortcuts::running() {
    QLocalSocket socket;
    socket.connectToServer(socketName());
    return socket.waitForConnected(200);
}
bool Shortcuts::send(char input) {
    QLocalSocket socket;
    socket.connectToServer(socketName());
    if (!socket.waitForConnected(500)) {
        qCritical() << "Start solar --serve first.";
        return false;
    }
    socket.write(&input, 1);
    return socket.waitForBytesWritten(500);
}
bool Shortcuts::start(bool automatic, std::function<void(char)> callback) {
    trigger = std::move(callback);
    const auto path = socketName();
    lock = std::make_unique<QLockFile>(path + ".lock");
    lock->setStaleLockTime(0);
    if (!lock->tryLock()) {
        qCritical() << "Cannot lock capture service. Is it already running?";
        return false;
    }
    control.setSocketOptions(QLocalServer::UserAccessOption);
    connect(&control, &QLocalServer::newConnection, this, [this] {
        while (auto* socket = control.nextPendingConnection()) {
            auto read = [this, socket] {
                if (!socket->bytesAvailable())
                    return;
                const auto data = socket->read(1);
                if (data == "p")
                    rememberKey("capture", "Print");
                if (!data.isEmpty())
                    trigger(data.front() == 'r' ? 'u' : data.front());
                socket->deleteLater();
            };
            connect(socket, &QLocalSocket::readyRead, this, read);
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            QTimer::singleShot(2000, socket, &QObject::deleteLater);
            read();
        }
    });
    QLocalServer::removeServer(path);
    if (!control.listen(path)) {
        qCritical().noquote() << "Capture control socket:" << control.errorString();
        return false;
    }
    forgetKeys();
    if (automatic && !(QGuiApplication::platformName() == "xcb" && x11()))
        portal();
    return true;
}

void Shortcuts::portal() {
    auto bus = QDBusConnection::sessionBus();
    qRegisterMetaType<QDBusObjectPath>();
    if (!bus.connect(desktopService, desktopPath, shortcutsApi, "Activated", this,
                     SLOT(activated(QDBusObjectPath, QString, qulonglong, QVariantMap))) ||
        !bus.connect(desktopService, desktopPath, shortcutsApi, "Deactivated", this,
                     SLOT(deactivated(QDBusObjectPath, QString, qulonglong, QVariantMap))))
        return shortcutError("Cannot subscribe to the GlobalShortcuts portal.");
    auto* request = new PortalRequest(this);
    const auto token = "solar_" + QUuid::createUuid().toString(QUuid::Id128);
    request->send(
        shortcutsApi, "CreateSession", {}, {{"session_handle_token", token}},
        [this](uint status, const QVariantMap& response, QString error) {
            if (status)
                return shortcutError(error);
            session = response.value("session_handle").toString();
            if (!session.startsWith(desktopPath + "/session/"))
                return shortcutError("Invalid shortcut session.");
            qDBusRegisterMetaType<std::pair<QString, QVariantMap>>();
            qDBusRegisterMetaType<Pairs>();
            Pairs chords{
                {"capture",
                 {{"description", "Capture screen or hold to select"}, {"preferred_trigger", "Print"}}},
                {"edit",
                 {{"description", "Select region and edit"}, {"preferred_trigger", "CTRL+Print"}}},
                {"window",
                 {{"description", "Capture active window"}, {"preferred_trigger", "SHIFT+Print"}}},
                {"record",
                 {{"description", "Choose what to record, or stop recording"},
                  {"preferred_trigger", "LOGO+SHIFT+r"}}},
                {"record-now",
                 {{"description", "Record right away, or stop recording"},
                  {"preferred_trigger", "LOGO+ALT+r"}}},
                {"save-replay",
                 {{"description", "Save instant replay"}, {"preferred_trigger", "LOGO+ALT+g"}}}};
            auto* bind = new PortalRequest(this);
            bind->send(
                shortcutsApi, "BindShortcuts",
                {QVariant::fromValue(QDBusObjectPath(session)), QVariant::fromValue(chords), QString()},
                {}, [](uint status, const QVariantMap& results, QString error) {
                    if (status)
                        return shortcutError(error);
                    const auto bound = qdbus_cast<Pairs>(results.value("shortcuts"));
                    if (bound.isEmpty())
                        return shortcutError("No global shortcuts were bound.");
                    for (const auto& chord : bound) {
                        const auto keys = chord.second["trigger_description"].toString();
                        qInfo().noquote() << "Solar shortcut:" << chord.first << keys;
                        rememberKey(chord.first, keyName(keys));
                    }
                });
        });
}
void Shortcuts::activated(QDBusObjectPath handle, QString id, qulonglong, QVariantMap) {
    if (handle.path() != session)
        return;
    if (id == "capture")
        trigger('p');
    else if (id == "edit")
        trigger('e');
    else if (id == "window")
        trigger('w');
    else if (id == "record")
        trigger('t');
    else if (id == "record-now")
        trigger('n');
    else if (id == "save-replay")
        trigger('s');
}
void Shortcuts::deactivated(QDBusObjectPath handle, QString id, qulonglong, QVariantMap) {
    if (handle.path() != session)
        return;
    if (id == "capture")
        trigger('r');
    else if (id == "record" || id == "record-now")
        trigger('y');
}

bool Shortcuts::x11() {
#ifdef HAVE_XCB
    int screen = 0;
    auto holder = std::shared_ptr<xcb_connection_t>(xcb_connect(nullptr, &screen), xcb_disconnect);
    auto* x = holder.get();
    if (xcb_connection_has_error(x))
        return false;
    auto root = xcb_setup_roots_iterator(xcb_get_setup(x));
    while (screen-- > 0 && root.rem)
        xcb_screen_next(&root);
    if (!root.rem)
        return false;
    auto* symbols = xcb_key_symbols_alloc(x);
    if (!symbols)
        return false;
    const auto codeOf = [&](xcb_keysym_t symbol) {
        auto* codes = xcb_key_symbols_get_keycode(symbols, symbol);
        const xcb_keycode_t code = codes ? codes[0] : 0;
        std::free(codes);
        return code;
    };
    const auto code = codeOf(0xff61), record = codeOf('r'), save = codeOf('g');
    xcb_key_symbols_free(symbols);
    if (!code)
        return false;
    constexpr int locks[] = {0, XCB_MOD_MASK_LOCK, XCB_MOD_MASK_2, XCB_MOD_MASK_LOCK | XCB_MOD_MASK_2};
    const auto grab = [&](xcb_keycode_t key, int mask) {
        bool grabbed = false;
        for (int lock : locks) {
            auto cookie = xcb_grab_key_checked(x, 0, root.data->root, uint16_t(mask | lock), key,
                                               XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC);
            auto* error = xcb_request_check(x, cookie);
            if (!error)
                grabbed = true;
            std::free(error);
        }
        return grabbed;
    };
    const bool print = grab(code, 0);
    const bool control = grab(code, XCB_MOD_MASK_CONTROL);
    const bool shift = grab(code, XCB_MOD_MASK_SHIFT);
    const bool others = control && shift;
    if (print)
        rememberKey("capture", "Print");
    if (record && grab(record, XCB_MOD_MASK_4 | XCB_MOD_MASK_SHIFT))
        rememberKey("record", "Super + Shift + R");
    if (record && grab(record, XCB_MOD_MASK_4 | XCB_MOD_MASK_1))
        rememberKey("record-now", "Super + Alt + R");
    if (save && grab(save, XCB_MOD_MASK_4 | XCB_MOD_MASK_1))
        rememberKey("save-replay", "Super + Alt + G");
    if (!print && !others)
        return false;
    if (!print || !others)
        shortcutError("Some X11 Print shortcuts are already reserved.");
    auto* listener = new QSocketNotifier(xcb_get_file_descriptor(x), QSocketNotifier::Read, this);
    connect(listener, &QSocketNotifier::activated, this, [=, this] {
        while (auto* event = xcb_poll_for_event(holder.get())) {
            auto* key = reinterpret_cast<xcb_key_press_event_t*>(event);
            int type = event->response_type & 127;
            if (type == XCB_KEY_PRESS && key->detail == code)
                trigger((key->state & XCB_MOD_MASK_CONTROL) ? 'e'
                        : (key->state & XCB_MOD_MASK_SHIFT) ? 'w'
                                                            : 'p');
            if (type == XCB_KEY_RELEASE && key->detail == code)
                trigger('r');
            if (type == XCB_KEY_PRESS && key->detail == record)
                trigger((key->state & XCB_MOD_MASK_1) ? 'n' : 't');
            if (type == XCB_KEY_RELEASE && key->detail == record)
                trigger('y');
            if (type == XCB_KEY_PRESS && key->detail == save)
                trigger('s');
            std::free(event);
        }
        if (xcb_connection_has_error(holder.get()))
            listener->setEnabled(false);
    });
    return true;
#else
    return false;
#endif
}
} // namespace shutter
