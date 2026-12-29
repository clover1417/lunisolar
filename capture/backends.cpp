#include "backends.h"
#include <QDBusConnection>
#include <QDBusReply>
#include <QDBusUnixFileDescriptor>
#include <QDeadlineTimer>
#include <QGuiApplication>
#include <QImageReader>
#include <QPainter>
#include <QScreen>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#ifdef HAVE_XCB
#include <xcb/xcb.h>
#ifdef HAVE_XFIXES
#include <xcb/xfixes.h>
#endif
#endif

namespace shutter {
QList<Display> displays() {
    QList<Display> list;
    const bool x11 = qApp->platformName() == "xcb";
    for (const auto* screen : QGuiApplication::screens())
        list << Display{screen->name(), screen->geometry(), x11 ? screen->devicePixelRatio() : 0};
    return list;
}

Snapshot imported(const QList<Display>& displays, const QString& path, bool window) {
    QImageReader reader(path);
    reader.setAutoTransform(true);
    QImage image = reader.read();
    if (image.isNull())
        return {{}, false, reader.errorString()};
    image.setDevicePixelRatio(1);
    Snapshot result;
    if (window || displays.isEmpty()) {
        result.frames << Frame{{{}, image.rect()}, image};
        return result;
    }
    QRect total;
    for (const auto& display : displays)
        total |= display.area;
    const Frame all{{{}, total}, image};
    for (auto display : displays) {
        auto part = displays.size() == 1 ? image : image.copy(all.pixels(display.area));
        // Imported images can have arbitrary dimensions. Compare in Qt's rounded logical space.
        if (display.x11Scale && part.size() / display.x11Scale == display.area.size())
            display.area.setSize(part.size());
        else
            display.x11Scale = 0;
        result.frames << Frame{display, part};
    }
    return result;
}

#ifdef HAVE_XCB
namespace {
template <typename T> auto freeReply(T* reply) {
    return std::unique_ptr<T, decltype(&std::free)>(reply, &std::free);
}
xcb_window_t focused(xcb_connection_t* c, xcb_window_t root) {
    static constexpr char key[] = "_NET_ACTIVE_WINDOW";
    const auto a =
        freeReply(xcb_intern_atom_reply(c, xcb_intern_atom(c, 1, sizeof(key) - 1, key), nullptr));
    if (a && a->atom) {
        auto cookie = xcb_get_property(c, 0, root, a->atom, XCB_ATOM_WINDOW, 0, 1);
        const auto prop = freeReply(xcb_get_property_reply(c, cookie, nullptr));
        if (prop && xcb_get_property_value_length(prop.get()) == sizeof(xcb_window_t))
            return *static_cast<xcb_window_t*>(xcb_get_property_value(prop.get()));
    }
    auto focus = freeReply(xcb_get_input_focus_reply(c, xcb_get_input_focus(c), nullptr));
    if (!focus || focus->focus == root || focus->focus <= 1)
        return 0;
    return focus->focus;
}

#ifdef HAVE_XFIXES
void addCursor(xcb_connection_t* c, Snapshot& snapshot, xcb_window_t root, xcb_window_t window) {
    if (!xcb_get_extension_data(c, &xcb_xfixes_id)->present)
        return;
    const auto ver =
        freeReply(xcb_xfixes_query_version_reply(c, xcb_xfixes_query_version(c, 2, 0), nullptr));
    if (!ver || ver->major_version < 2)
        return;
    const auto cursor =
        freeReply(xcb_xfixes_get_cursor_image_reply(c, xcb_xfixes_get_cursor_image(c), nullptr));
    if (!cursor || !cursor->width || !cursor->height)
        return;
    QImage image(reinterpret_cast<const uchar*>(xcb_xfixes_get_cursor_image_cursor_image(cursor.get())),
                 cursor->width, cursor->height, QImage::Format_ARGB32_Premultiplied);
    QPoint pos(cursor->x - cursor->xhot, cursor->y - cursor->yhot);
    if (window) {
        const auto local = freeReply(xcb_translate_coordinates_reply(
            c, xcb_translate_coordinates(c, root, window, pos.x(), pos.y()), nullptr));
        if (!local)
            return;
        pos = {local->dst_x, local->dst_y};
    }
    for (auto& frame : snapshot.frames) {
        QPainter draw(&frame.image);
        draw.drawImage(pos - frame.display.area.topLeft(), image);
    }
}
#endif
} // namespace
#endif

quint32 activeX11Window() {
#ifdef HAVE_XCB
    int index = 0;
    auto connection = std::unique_ptr<xcb_connection_t, decltype(&xcb_disconnect)>(
        xcb_connect(nullptr, &index), &xcb_disconnect);
    auto* c = connection.get();
    if (xcb_connection_has_error(c))
        return 0;
    auto it = xcb_setup_roots_iterator(xcb_get_setup(c));
    while (index-- > 0 && it.rem)
        xcb_screen_next(&it);
    if (it.rem) {
        auto window = focused(c, it.data->root);
        if (window != it.data->root && window > 1)
            return window;
    }
#endif
    return 0;
}
Snapshot screenX11(bool window, bool cursor) {
    Snapshot result;
    WId id = 0;
#ifdef HAVE_XCB
    int index = 0;
    auto connection = std::unique_ptr<xcb_connection_t, decltype(&xcb_disconnect)>(
        xcb_connect(nullptr, &index), &xcb_disconnect);
    auto* c = connection.get();
    if (xcb_connection_has_error(c))
        return {{}, false, "Cannot connect to X11"};
    auto it = xcb_setup_roots_iterator(xcb_get_setup(c));
    while (index-- > 0 && it.rem)
        xcb_screen_next(&it);
    if (!it.rem)
        return {{}, false, "No X11 root screen"};
    const auto root = it.data->root;
    if (window)
        id = focused(c, root);
#endif
    if (window && !id)
        return {{}, false, "No active X11 window"};
    for (auto* screen : QGuiApplication::screens()) {
        QImage image = screen->grabWindow(id).toImage();
        if (image.isNull())
            return {{}, false, "Failed to capture X11 screen or window"};
        image.setDevicePixelRatio(1);
        const auto origin = window ? QPoint{} : screen->geometry().topLeft();
        result.frames << Frame{
            {screen->name(), QRect(origin, image.size()), screen->devicePixelRatio()}, image};
        if (window)
            break;
    }
#ifdef HAVE_XFIXES
    if (cursor)
        addCursor(c, result, root, id);
#else
    Q_UNUSED(cursor);
#endif
    return result;
}

Snapshot screenKWin(const QList<Display>& displays, bool window, bool cursor) {
    Snapshot result;
    const QString api = "org.kde.KWin.ScreenShot2";
    for (const auto& display : displays) {
        int fds[2];
        if (pipe2(fds, O_CLOEXEC) < 0)
            return {{}, false, "Cannot create capture pipe"};
        QDBusUnixFileDescriptor readEnd, writeEnd;
        readEnd.giveFileDescriptor(fds[0]);
        writeEnd.giveFileDescriptor(fds[1]);
        auto msg = QDBusMessage::createMethodCall(api, "/org/kde/KWin/ScreenShot2", api,
                                                  window ? "CaptureActiveWindow" : "CaptureScreen");
        if (!window)
            msg << display.name;
        msg << QVariantMap{{"include-cursor", cursor},
                           {"native-resolution", true},
                           {"include-shadow", false}}
            << QVariant::fromValue(writeEnd);
        const QDBusReply<QVariantMap> reply =
            QDBusConnection::sessionBus().call(msg, QDBus::Block, 3000);
        if (!reply.isValid())
            return {{}, false, "KWin: " + reply.error().message()};
        const auto map = reply.value();
        int w = map["width"].toInt(), h = map["height"].toInt(), stride = map["stride"].toInt(),
            format = map["format"].toInt();
        if (w < 1 || w > 32768 || h < 1 || h > 32768 || stride < w || qint64(stride) * h > 536870912 ||
            format <= 0 || format >= QImage::NImageFormats)
            return {{}, false, "KWin returned invalid image metadata"};
        auto bytes = std::make_unique<uchar[]>(size_t(stride) * h);
        pollfd fd{fds[0], POLLIN, 0};
        QDeadlineTimer timeout(3000);
        for (int n = 0; n < stride * h;) {
            if (timeout.hasExpired() || ::poll(&fd, 1, int(timeout.remainingTime())) <= 0)
                return {{}, false, "KWin capture timed out"};
            const auto amount = ::read(fd.fd, bytes.get() + n, stride * h - n);
            if (amount <= 0)
                return {{}, false, "Incomplete KWin capture"};
            n += int(amount);
        }
        QImage image(
            bytes.get(), w, h, stride, QImage::Format(format),
            [](void* p) { delete[] static_cast<uchar*>(p); }, bytes.get());
        if (image.isNull())
            return {{}, false, "Unsupported KWin screenshot format"};
        bytes.release();
        result.frames << Frame{window ? Display{{}, image.rect()} : display, image};
        if (window)
            break;
    }
    return result;
}

#ifndef HAVE_WAYLAND
bool layerShell() {
    return false;
}
DirectCapture recordingDevice(const QString&) {
    return {};
}
Snapshot screenWayland(const QList<Display>&, bool, bool) {
    return {{}, false, "Wayland capture backend was not built"};
}
#endif
} // namespace shutter
