// Adapted from Glim's shared-memory Wayland capture path.
#include "backends.h"
#include "ext-foreign-toplevel-list-v1.h"
#include "ext-image-capture-source-v1.h"
#include "ext-image-copy-capture-v1.h"
#include "screencopy.h"
#include <QDeadlineTimer>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QTransform>
#include <optional>
#include <poll.h>
#include <sys/mman.h>
#include <sys/sysmacros.h>
#include <unistd.h>
#include <wayland-client.h>

namespace shutter {
namespace {
QString hyprlandWindow() {
    const auto signature = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
    if (signature.isEmpty() || signature.contains('/'))
        return {};
    QLocalSocket socket;
    socket.connectToServer(qEnvironmentVariable("XDG_RUNTIME_DIR") + "/hypr/" + signature +
                           "/.socket.sock");
    if (!socket.waitForConnected(200))
        return {};
    socket.write("j/activewindow");
    QByteArray data;
    QDeadlineTimer deadline(400);
    while (socket.state() == QLocalSocket::ConnectedState && !deadline.hasExpired())
        if (socket.waitForReadyRead(int(deadline.remainingTime())))
            data += socket.readAll();
    return QJsonDocument::fromJson(data + socket.readAll()).object()["stableId"].toString();
}

QRect swayWindow() {
    const auto path = qEnvironmentVariable("SWAYSOCK");
    if (path.isEmpty())
        return {};
    QLocalSocket socket;
    socket.connectToServer(path);
    if (!socket.waitForConnected(200))
        return {};
    // Sway GET_TREE uses the i3 IPC header with two native-endian uint32 fields.
    constexpr uint32_t request[]{0, 4};
    socket.write("i3-ipc", 6);
    socket.write(reinterpret_cast<const char*>(request), sizeof request);
    QDeadlineTimer deadline(400);
    auto wait = [&](qint64 size) {
        while (socket.bytesAvailable() < size)
            if (deadline.hasExpired() || !socket.waitForReadyRead(int(deadline.remainingTime())))
                return false;
        return true;
    };
    if (!wait(14) || socket.read(6) != "i3-ipc")
        return {};
    uint32_t header[2];
    if (socket.read(reinterpret_cast<char*>(header), sizeof header) != sizeof header ||
        header[1] != 4 || header[0] > 16 * 1024 * 1024 || !wait(header[0]))
        return {};
    QList<QJsonObject> nodes{QJsonDocument::fromJson(socket.read(header[0])).object()};
    while (!nodes.isEmpty()) {
        auto node = nodes.takeLast();
        if (node["focused"].toBool() && node["type"].toString().endsWith("con")) {
            const auto bounds = node["rect"].toObject(), content = node["window_rect"].toObject();
            return {bounds["x"].toInt() + content["x"].toInt(),
                    bounds["y"].toInt() + content["y"].toInt(), content["width"].toInt(),
                    content["height"].toInt()};
        }
        for (const auto* key : {"nodes", "floating_nodes"})
            for (const auto& child : node[key].toArray())
                nodes.append(child.toObject());
    }
    return {};
}

struct Toplevel {
    ext_foreign_toplevel_handle_v1* handle;
    QString id;
};
struct Output {
    wl_output* handle;
    uint32_t global;
    QString name;
    uint32_t transform = 0;
};
QImage::Format formatOf(uint32_t shm) {
    switch (shm) {
    case WL_SHM_FORMAT_ARGB8888:
    case WL_SHM_FORMAT_XRGB8888:
        return QImage::Format_RGB32;
    case WL_SHM_FORMAT_ABGR8888:
    case WL_SHM_FORMAT_XBGR8888:
        return QImage::Format_RGBX8888;
    case WL_SHM_FORMAT_ARGB2101010:
    case WL_SHM_FORMAT_XRGB2101010:
        return QImage::Format_RGB30;
    case WL_SHM_FORMAT_ABGR2101010:
    case WL_SHM_FORMAT_XBGR2101010:
        return QImage::Format_BGR30;
    default:
        return QImage::Format_Invalid;
    }
}

struct Capture {
    dev_t device = 0;
    QSize size;
    std::optional<uint32_t> format;
    int stride = 0;
    uint32_t transform = 0;
    bool flipped = false, described = false, ready = false, failed = false;
    wl_buffer* buffer = nullptr;
    QImage original;

    ~Capture() {
        if (buffer)
            wl_buffer_destroy(buffer);
    }

    bool allocate(wl_shm* shm) {
        if (!format || formatOf(*format) == QImage::Format_Invalid || size.isEmpty() ||
            size.width() > 32768 || size.height() > 32768)
            return false;
        if (stride == 0)
            stride = size.width() * 4;
        const qint64 length = qint64(stride) * size.height();
        if (stride < size.width() * 4 || length > 512 * 1024 * 1024)
            return false;
        const int fd = memfd_create("solar-capture", MFD_CLOEXEC);
        if (fd < 0)
            return false;
        void* shared = ftruncate(fd, length)
                           ? MAP_FAILED
                           : mmap(nullptr, length, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (shared != MAP_FAILED) {
            auto* pool = wl_shm_create_pool(shm, fd, int(length));
            buffer = wl_shm_pool_create_buffer(pool, 0, size.width(), size.height(), stride, *format);
            wl_shm_pool_destroy(pool);
            struct Mapping {
                void* ptr;
                size_t length;
            };
            original = QImage(
                static_cast<uchar*>(shared), size.width(), size.height(), stride, formatOf(*format),
                [](void* raw) {
                    std::unique_ptr<Mapping> mapping(static_cast<Mapping*>(raw));
                    munmap(mapping->ptr, mapping->length);
                },
                new Mapping{shared, size_t(length)});
        }
        ::close(fd);
        return buffer && !original.isNull();
    }
    QImage image() const {
        QTransform turn;
        // Undo the buffer transform to restore the output's logical orientation.
        if (transform >= WL_OUTPUT_TRANSFORM_FLIPPED)
            turn.scale(-1, 1);
        turn.rotate(90.0 * (transform % 4));
        if (flipped)
            turn.scale(1, -1);
        return original.transformed(turn);
    }
};

const ext_image_copy_capture_session_v1_listener sessionEvents{
    [](void* d, auto*, uint32_t w, uint32_t h) { static_cast<Capture*>(d)->size = QSize(w, h); },
    [](void* d, auto*, uint32_t format) {
        auto& copy = *static_cast<Capture*>(d);
        if (!copy.format && formatOf(format) != QImage::Format_Invalid)
            copy.format = format;
    },
    [](void* d, auto*, wl_array* a) {
        if (a->size == sizeof(dev_t))
            memcpy(&static_cast<Capture*>(d)->device, a->data, sizeof(dev_t));
    },
    [](void*, auto*, uint32_t, wl_array*) {},
    [](void* d, auto*) { static_cast<Capture*>(d)->described = true; },
    [](void* d, auto*) { static_cast<Capture*>(d)->failed = true; }};
const ext_image_copy_capture_frame_v1_listener frameEvents{
    [](void* d, auto*, uint32_t transform) { static_cast<Capture*>(d)->transform = transform; },
    [](void*, auto*, int32_t, int32_t, int32_t, int32_t) {},
    [](void*, auto*, uint32_t, uint32_t, uint32_t) {},
    [](void* d, auto*) { static_cast<Capture*>(d)->ready = true; },
    [](void* d, auto*, uint32_t) { static_cast<Capture*>(d)->failed = true; }};
const zwlr_screencopy_frame_v1_listener screenEvents{
    [](void* d, auto*, uint32_t format, uint32_t w, uint32_t h, uint32_t stride) {
        auto& copy = *static_cast<Capture*>(d);
        copy.size = QSize(w, h);
        copy.format = format;
        copy.stride = int(stride);
        copy.described = true;
    },
    [](void* d, auto*, uint32_t flags) { static_cast<Capture*>(d)->flipped = flags & 1; },
    [](void* d, auto*, uint32_t, uint32_t, uint32_t) { static_cast<Capture*>(d)->ready = true; },
    [](void* d, auto*) { static_cast<Capture*>(d)->failed = true; }};
const ext_foreign_toplevel_handle_v1_listener toplevelEvents{
    [](void* d, auto*) { static_cast<Toplevel*>(d)->id.clear(); }, [](void*, auto*) {},
    [](void*, auto*, const char*) {}, [](void*, auto*, const char*) {},
    [](void* d, auto*, const char* id) { static_cast<Toplevel*>(d)->id = QString::fromUtf8(id); }};

struct Connection {
    wl_display* display = wl_display_connect(nullptr);
    wl_registry* registry = nullptr;
    wl_shm* shm = nullptr;
    uint32_t list = 0;
    ext_image_copy_capture_manager_v1* copier = nullptr;
    ext_foreign_toplevel_image_capture_source_manager_v1* windowSource = nullptr;
    ext_output_image_capture_source_manager_v1* outputSource = nullptr;
    zwlr_screencopy_manager_v1* screens = nullptr;
    std::vector<std::unique_ptr<Output>> outputs;
    bool layered = false;
    bool dmabuf = false;
    QDeadlineTimer deadline{3000};

    template <typename T> void take(T*& slot, uint32_t id, const wl_interface& type) {
        slot = static_cast<T*>(wl_registry_bind(registry, id, &type, 1));
    }
    static void add(void* data, wl_registry* reg, uint32_t id, const char* type, uint32_t version) {
        auto& self = *static_cast<Connection*>(data);
        const QByteArrayView name(type);
        if (name == wl_shm_interface.name)
            self.take(self.shm, id, wl_shm_interface);
        else if (name == wl_output_interface.name && version >= 4) {
            auto& output = self.outputs.emplace_back(std::make_unique<Output>());
            output->handle =
                static_cast<wl_output*>(wl_registry_bind(reg, id, &wl_output_interface, 4));
            output->global = id;
            static constexpr wl_output_listener listener{
                [](void* d, wl_output*, int32_t, int32_t, int32_t, int32_t, int32_t, const char*,
                   const char*,
                   int32_t transform) { static_cast<Output*>(d)->transform = uint32_t(transform); },
                [](void*, wl_output*, uint32_t, int32_t, int32_t, int32_t) {},
                [](void*, wl_output*) {},
                [](void*, wl_output*, int32_t) {},
                [](void* d, wl_output*, const char* text) {
                    static_cast<Output*>(d)->name = QString::fromUtf8(text);
                },
                [](void*, wl_output*, const char*) {}};
            wl_output_add_listener(output->handle, &listener, output.get());
        } else if (name == ext_foreign_toplevel_list_v1_interface.name)
            self.list = id;
        else if (name == ext_image_copy_capture_manager_v1_interface.name)
            self.take(self.copier, id, ext_image_copy_capture_manager_v1_interface);
        else if (name == ext_foreign_toplevel_image_capture_source_manager_v1_interface.name)
            self.take(self.windowSource, id,
                      ext_foreign_toplevel_image_capture_source_manager_v1_interface);
        else if (name == zwlr_screencopy_manager_v1_interface.name)
            self.take(self.screens, id, zwlr_screencopy_manager_v1_interface);
        else if (name == ext_output_image_capture_source_manager_v1_interface.name)
            self.take(self.outputSource, id, ext_output_image_capture_source_manager_v1_interface);
        else if (name == "zwp_linux_dmabuf_v1")
            self.dmabuf = true;
        else if (name == "zwlr_layer_shell_v1")
            self.layered = true;
    }
    static void remove(void* data, wl_registry*, uint32_t id) {
        auto& self = *static_cast<Connection*>(data);
        for (auto& output : self.outputs)
            if (output->global == id)
                output->name.clear();
    }
    Connection() {
        if (!display)
            return;
        registry = wl_display_get_registry(display);
        static constexpr wl_registry_listener listener{add, remove};
        wl_registry_add_listener(registry, &listener, this);
        sync();
        sync();
    }
    ~Connection() {
        for (const auto& output : outputs)
            wl_output_release(output->handle);
        if (screens)
            zwlr_screencopy_manager_v1_destroy(screens);
        if (copier)
            ext_image_copy_capture_manager_v1_destroy(copier);
        if (outputSource)
            ext_output_image_capture_source_manager_v1_destroy(outputSource);
        if (windowSource)
            ext_foreign_toplevel_image_capture_source_manager_v1_destroy(windowSource);
        if (shm)
            wl_shm_destroy(shm);
        if (registry)
            wl_registry_destroy(registry);
        if (display)
            wl_display_disconnect(display);
    }
    bool wait(const bool& done, const bool& failed) {
        while (!done && !failed && !deadline.hasExpired()) {
            if (wl_display_dispatch_pending(display) < 0)
                return false;
            if (done || failed)
                break;
            if (wl_display_flush(display) < 0 && errno != EAGAIN)
                return false;
            pollfd fd{wl_display_get_fd(display), POLLIN, 0};
            if (::poll(&fd, 1, int(deadline.remainingTime())) < 0 && errno == EINTR)
                continue;
            if (!(fd.revents & POLLIN) || wl_display_dispatch(display) < 0)
                break;
        }
        return done && !failed;
    }
    void sync() {
        bool done = false;
        auto* callback = wl_display_sync(display);
        static constexpr wl_callback_listener listener{
            [](void* d, wl_callback*, uint32_t) { *static_cast<bool*>(d) = true; }};
        wl_callback_add_listener(callback, &listener, &done);
        wait(done, false);
        wl_callback_destroy(callback);
    }
    QImage window(const QString& identifier, bool cursor) {
        if (!shm || !list || !copier || !windowSource || identifier.isEmpty())
            return {};
        struct List {
            std::vector<std::unique_ptr<Toplevel>> windows;
            bool complete = false;
        } found;
        ext_foreign_toplevel_list_v1* handle = nullptr;
        take(handle, list, ext_foreign_toplevel_list_v1_interface);
        static constexpr ext_foreign_toplevel_list_v1_listener listener{
            [](void* d, ext_foreign_toplevel_list_v1*, ext_foreign_toplevel_handle_v1* window) {
                auto& entry =
                    static_cast<List*>(d)->windows.emplace_back(std::make_unique<Toplevel>(window));
                ext_foreign_toplevel_handle_v1_add_listener(window, &toplevelEvents, entry.get());
            },
            [](void* d, ext_foreign_toplevel_list_v1*) { static_cast<List*>(d)->complete = true; }};
        ext_foreign_toplevel_list_v1_add_listener(handle, &listener, &found);
        ext_foreign_toplevel_list_v1_stop(handle);
        QImage image;
        if (wait(found.complete, false))
            for (const auto& entry : found.windows)
                if (entry->id == identifier) {
                    image = copy(ext_foreign_toplevel_image_capture_source_manager_v1_create_source(
                                     windowSource, entry->handle),
                                 cursor);
                    break;
                }
        for (const auto& entry : found.windows)
            ext_foreign_toplevel_handle_v1_destroy(entry->handle);
        ext_foreign_toplevel_list_v1_destroy(handle);
        return image;
    }
    QImage copy(ext_image_capture_source_v1* source, bool cursor) {
        Capture state;
        auto* session = ext_image_copy_capture_manager_v1_create_session(
            copier, source, cursor ? EXT_IMAGE_COPY_CAPTURE_MANAGER_V1_OPTIONS_PAINT_CURSORS : 0);
        ext_image_copy_capture_session_v1_add_listener(session, &sessionEvents, &state);
        QImage image;
        if (wait(state.described, state.failed) && state.allocate(shm)) {
            auto* frame = ext_image_copy_capture_session_v1_create_frame(session);
            ext_image_copy_capture_frame_v1_add_listener(frame, &frameEvents, &state);
            ext_image_copy_capture_frame_v1_attach_buffer(frame, state.buffer);
            ext_image_copy_capture_frame_v1_damage_buffer(frame, 0, 0, state.size.width(),
                                                          state.size.height());
            ext_image_copy_capture_frame_v1_capture(frame);
            if (wait(state.ready, state.failed))
                image = state.image();
            ext_image_copy_capture_frame_v1_destroy(frame);
        }
        ext_image_copy_capture_session_v1_destroy(session);
        ext_image_capture_source_v1_destroy(source);
        return image;
    }
    QImage output(const QString& name, bool cursor) {
        if (!shm)
            return {};
        for (const auto& output : outputs) {
            if (output->name != name)
                continue;
            if (screens) {
                Capture state;
                state.transform = output->transform;
                auto* frame =
                    zwlr_screencopy_manager_v1_capture_output(screens, cursor, output->handle);
                zwlr_screencopy_frame_v1_add_listener(frame, &screenEvents, &state);
                QImage image;
                if (wait(state.described, state.failed) && state.allocate(shm)) {
                    zwlr_screencopy_frame_v1_copy(frame, state.buffer);
                    if (wait(state.ready, state.failed))
                        image = state.image();
                }
                zwlr_screencopy_frame_v1_destroy(frame);
                if (!image.isNull())
                    return image;
            }
            if (copier && outputSource)
                return copy(ext_output_image_capture_source_manager_v1_create_source(outputSource,
                                                                                     output->handle),
                            cursor);
        }
        return {};
    }
};
} // namespace
bool layerShell() {
    auto* display = wl_display_connect(nullptr);
    if (!display)
        return false;
    bool found = false;
    auto* registry = wl_display_get_registry(display);
    static constexpr wl_registry_listener listener{
        [](void* data, wl_registry*, uint32_t, const char* name, uint32_t) {
            *static_cast<bool*>(data) |= QByteArrayView(name) == "zwlr_layer_shell_v1";
        },
        [](void*, wl_registry*, uint32_t) {}};
    wl_registry_add_listener(registry, &listener, &found);
    wl_display_roundtrip(display);
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    return found;
}
DirectCapture recordingDevice(const QString& name) {
    Connection c;
    if (!c.display || !c.dmabuf)
        return {};
    if (!c.copier || !c.outputSource)
        return {c.screens != nullptr, {}};
    for (const auto& output : c.outputs) {
        if (!name.isEmpty() && name != output->name)
            continue;
        Capture info;
        auto* source =
            ext_output_image_capture_source_manager_v1_create_source(c.outputSource, output->handle);
        auto* session = ext_image_copy_capture_manager_v1_create_session(c.copier, source, 0);
        ext_image_copy_capture_session_v1_add_listener(session, &sessionEvents, &info);
        bool ok = c.wait(info.described, info.failed);
        ext_image_copy_capture_session_v1_destroy(session);
        ext_image_capture_source_v1_destroy(source);
        if (!ok)
            return {};
        if (!info.device)
            return {true, {}};
        const auto drm =
            QString("/sys/dev/char/%1:%2/device/drm").arg(major(info.device)).arg(minor(info.device));
        for (const auto& node : QDir(drm).entryList({"renderD*"}, QDir::Dirs))
            return {true, "/dev/dri/" + node};
        return {true, {}};
    }
    return {};
}
Snapshot screenWayland(const QList<Display>& displays, bool window, bool cursor) {
    Connection connection;
    Snapshot result;
    result.layered = connection.layered;
    QRect visible;
    if (window) {
        auto image = connection.window(hyprlandWindow(), cursor);
        if (!image.isNull()) {
            result.frames.push_back({{{}, image.rect()}, image});
            return result;
        }
        visible = swayWindow();
        if (visible.isEmpty())
            return {{}, false, "Wayland compositor has no accessible active window"};
    }
    for (const auto& display : displays) {
        if (window && !display.area.intersects(visible))
            continue;
        auto image = connection.output(display.name, cursor);
        if (image.isNull())
            return {{}, false, "Wayland did not share output " + display.name};
        result.frames.push_back({display, image});
    }
    if (window) {
        auto image = result.crop(visible);
        if (image.isNull())
            return {{}, false, "The active window is outside the desktop"};
        result.frames = {{{{}, image.rect()}, image}};
    }
    return result;
}
} // namespace shutter
