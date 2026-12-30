#include <QGuiApplication>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QPainter>
#include <QQuickFramebufferObject>
#include <QQuickOpenGLUtils>
#include <QQuickPaintedItem>
#include <QQuickWindow>
#include <QtQml>
#include <array>
#include <memory>
#include <mpv/client.h>
#include <mpv/render_gl.h>
#include <utility>

namespace {
class Engine : public QObject {
    Q_OBJECT
  public:
    mpv_handle* mp = mpv_create();
    QString path;
    bool defaultScaler = true;
    bool defaultQuality = true;
    bool defaultDecoder = true;
    static constexpr std::array qualityFields{"current-tracks/video/demux-w",
                                               "current-tracks/video/demux-h",
                                               "current-tracks/video/demux-fps"};
    std::array<double, qualityFields.size()> videoMetrics{};
    const char* direction = "play-direction";
    QString propertyName(const QString& key) const {
        return key == "play-direction" ? QString::fromLatin1(direction) : key;
    }
    mpv_render_param display{MPV_RENDER_PARAM_INVALID, nullptr};
    bool played = false;
    bool loading = false;
    bool retryMatroska = false;
    ~Engine() {
        if (mp) {
            mpv_set_wakeup_callback(mp, nullptr, nullptr);
            mpv_terminate_destroy(mp);
        }
    }
    static void redraw(void* ptr) {
        emit static_cast<Engine*>(ptr)->frame();
    }
    void option(const QString& k, const QString& v) {
        int res = mpv_set_option_string(mp, k.toUtf8().constData(), v.toUtf8().constData());
        if (res < 0)
            qWarning() << "mpv:" << k << mpv_error_string(res);
    }
    bool init(QVariantMap opts, bool muted) {
        if (!mp)
            return false;
        defaultScaler = !opts.contains("scale");
        defaultQuality = defaultScaler;
        defaultDecoder = opts.value("hwdec", "auto-safe") == "auto-safe";
        for (const auto* key : {"profile", "cscale", "dscale", "dither", "correct-downscaling",
                                "linear-downscaling", "sigmoid-upscaling", "hdr-compute-peak"})
            defaultQuality = defaultQuality && !opts.contains(key);
        retryMatroska = !opts.contains("demuxer") && QDir::isAbsolutePath(path) &&
                        path.endsWith(".mkv", Qt::CaseInsensitive);
#if defined(QT_FEATURE_xcb) && QT_FEATURE_xcb == 1
        if (auto x = qGuiApp->nativeInterface<QNativeInterface::QX11Application>())
            display = {MPV_RENDER_PARAM_X11_DISPLAY, x->display()};
#endif
#if defined(QT_FEATURE_wayland) && QT_FEATURE_wayland == 1 && QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
        if (auto wl = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>())
            display = {MPV_RENDER_PARAM_WL_DISPLAY, wl->display()};
#endif
        option("config", "no");
        option("load-scripts", "no");
        option("input-default-bindings", "no");
        option("input-vo-keyboard", "no");
        option("vo", "libmpv");
        option("osd-level", "0");
        option("keep-open", "yes");
        option("idle", "yes");
        option("hwdec", "auto-safe");
        // mpv 0.35 exposes only play-dir. Newer releases deprecate that spelling.
        if (mpv_set_option_string(mp, direction, "forward") == MPV_ERROR_OPTION_NOT_FOUND)
            direction = "play-dir";
        for (auto it = opts.cbegin(); it != opts.cend(); it++)
            option(propertyName(it.key()), it.value().toString());
        if (muted) {
            option("mute", "yes");
            option("ao", "null");
        }
        if (mpv_initialize(mp) < 0)
            return false;
        mpv_set_wakeup_callback(
            mp,
            [](void* obj) {
                auto self = static_cast<Engine*>(obj);
                QMetaObject::invokeMethod(self, &Engine::receive, Qt::QueuedConnection);
            },
            this);
        for (const auto* key : {"time-pos", "duration", "volume", "speed", "video-params/w",
                                "video-params/h", "demuxer-cache-duration", "frame-drop-count",
                                "decoder-frame-drop-count", "estimated-vf-fps", "video-params/rotate"})
            mpv_observe_property(mp, 0, key, MPV_FORMAT_DOUBLE);
        for (const auto* key : {"pause", "mute", "eof-reached", "paused-for-cache"})
            mpv_observe_property(mp, 0, key, MPV_FORMAT_FLAG);
        for (const auto* key : {"media-title", "video-codec", "audio-codec-name", "hwdec-current",
                                direction, "loop-file", "sid", "aid", "sub-text"})
            mpv_observe_property(mp, 0, key, MPV_FORMAT_STRING);
        mpv_observe_property(mp, 0, "track-list", MPV_FORMAT_NODE);
        return true;
    }
    static QVariantList trackChoices(const mpv_node& node) {
        QVariantList result;
        if (node.format != MPV_FORMAT_NODE_ARRAY)
            return result;
        for (int i = 0; i < node.u.list->num; ++i) {
            const auto& item = node.u.list->values[i];
            if (item.format != MPV_FORMAT_NODE_MAP)
                continue;
            const auto& fields = *item.u.list;
            QVariantMap track;
            for (int j = 0; j < fields.num; ++j) {
                const auto key = QString::fromUtf8(fields.keys[j]);
                const auto& field = fields.values[j];
                if (key == "id" && field.format == MPV_FORMAT_INT64)
                    track[key] = QString::number(field.u.int64);
                if ((key == "type" || key == "title" || key == "lang" || key == "codec") &&
                    field.format == MPV_FORMAT_STRING)
                    track[key] = QString::fromUtf8(field.u.string);
            }
            if (track.contains("id") &&
                (track.value("type") == "audio" || track.value("type") == "sub"))
                result << track;
        }
        return result;
    }
    bool send(const QStringList& args, uint64_t id = 0) {
        if (!mp || args.isEmpty())
            return false;
        std::vector<QByteArray> storage;
        for (const auto& arg : args)
            storage.push_back(arg.toUtf8());
        std::vector<const char*> data;
        for (const auto& arg : storage)
            data.push_back(arg.constData());
        data.push_back(nullptr);
        auto rc = mpv_command_async(mp, id, data.data());
        if (rc < 0)
            emit warning(QString::fromUtf8(mpv_error_string(rc)));
        return rc >= 0;
    }
  public slots:
    void begin(bool softwareGl) {
        if (softwareGl && defaultScaler)
            mpv_set_property_string(mp, "scale", "bilinear");
        // Without a graphics card FFmpeg may still pick Mesa's software Vulkan driver, and an FFV1
        // movie then stays black for seconds while its shaders compile.
        if (softwareGl && defaultDecoder)
            mpv_set_property_string(mp, "hwdec", "no");
        if (!loading) {
            loading = true;
            send({"loadfile", path});
        }
    }
    // Qt needs the GUI thread to schedule the next render. Never wait here for the mpv core.
    void requestQuality() {
        if (!defaultQuality)
            return;
        for (size_t i = 0; i < qualityFields.size(); ++i)
            mpv_get_property_async(mp, i, qualityFields[i], MPV_FORMAT_DOUBLE);
    }
    void matchQuality(const mpv_event& event) {
        if (event.error < 0 || event.reply_userdata >= qualityFields.size())
            return;
        const auto* property = static_cast<const mpv_event_property*>(event.data);
        if (!property || property->format != MPV_FORMAT_DOUBLE || !property->data)
            return;
        videoMetrics[event.reply_userdata] = *static_cast<const double*>(property->data);
        // Integrated GPUs miss frames of 4K video above 30 fps at mpv's default quality.
        constexpr double limit = 3840. * 2160 * 31;
        const auto [width, height, fps] = videoMetrics;
        if (width * height * fps > limit)
            send({"apply-profile", "fast"});
    }
    void receive() {
        for (;;) {
            auto ev = mpv_wait_event(mp, 0);
            if (ev->event_id == MPV_EVENT_NONE)
                return;
            if (ev->event_id == MPV_EVENT_PROPERTY_CHANGE) {
                auto* prop = static_cast<mpv_event_property*>(ev->data);
                if (!prop->data)
                    continue;
                QVariant value;
                switch (prop->format) {
                case MPV_FORMAT_NODE:
                    value = trackChoices(*static_cast<mpv_node*>(prop->data));
                    break;
                case MPV_FORMAT_DOUBLE:
                    value = *static_cast<double*>(prop->data);
                    break;
                case MPV_FORMAT_FLAG:
                    value = (bool)*static_cast<int*>(prop->data);
                    break;
                case MPV_FORMAT_STRING:
                    value = QString::fromUtf8(*static_cast<char**>(prop->data));
                    break;
                default:
                    continue;
                }
                const QString key = QString::fromUtf8(prop->name);
                emit property(key == "play-dir" ? QStringLiteral("play-direction") : key, value);
            } else if (ev->event_id == MPV_EVENT_FILE_LOADED) {
                requestQuality();
            } else if (ev->event_id == MPV_EVENT_GET_PROPERTY_REPLY) {
                matchQuality(*ev);
            } else if (ev->event_id == MPV_EVENT_PLAYBACK_RESTART && !played) {
                played = true;
                emit playing();
            } else if (ev->event_id == MPV_EVENT_END_FILE) {
                auto* end = static_cast<mpv_event_end_file*>(ev->data);
                if (end->reason != MPV_END_FILE_REASON_ERROR)
                    continue;
                // Older mpv Matroska readers reject the V_FFV1 ID written by newer FFmpeg.
                if (end->error == MPV_ERROR_NOTHING_TO_PLAY && !played &&
                    std::exchange(retryMatroska, false) && QFileInfo(path).isFile() &&
                    mpv_set_property_string(mp, "demuxer", "lavf") >= 0 && send({"loadfile", path}))
                    continue;
                emit failure(QString::fromUtf8(mpv_error_string(end->error)));
            } else if (ev->event_id == MPV_EVENT_COMMAND_REPLY) {
                if (ev->reply_userdata == FrameReply) {
                    const auto file = std::exchange(saving, QString());
                    if (ev->error >= 0 && QFileInfo::exists(file))
                        emit snapshot(file, action);
                    else {
                        QFile::remove(file);
                        emit warning("Could not capture the current frame");
                    }
                } else if (ev->error < 0)
                    emit warning(QString::fromUtf8(mpv_error_string(ev->error)));
            }
        }
    }

  public:
    static constexpr uint64_t FrameReply = 1;
    QString saving, action;
  signals:
    void playing();
    void frame();
    void property(QString key, QVariant value);
    void failure(QString reason);
    void warning(QString reason);
    void snapshot(QString file, QString task);
};
using Shared = std::shared_ptr<Engine>;
struct RenderContext {
    Shared engine;
    mpv_render_context* ctx = nullptr;
    explicit RenderContext(Shared e) : engine(std::move(e)) {}
    ~RenderContext() {
        if (ctx) {
            mpv_render_context_set_update_callback(ctx, nullptr, nullptr);
            mpv_render_context_free(ctx);
        }
    }
    void initialize(mpv_render_param* args, bool softwareGl = false) {
        const int rc = mpv_render_context_create(&ctx, engine->mp, args);
        if (rc < 0) {
            emit engine->failure(QString("Video rendering: ") + mpv_error_string(rc));
            return;
        }
        mpv_render_context_set_update_callback(ctx, &Engine::redraw, engine.get());
        QMetaObject::invokeMethod(
            engine.get(), [e = engine.get(), softwareGl]() { e->begin(softwareGl); },
            Qt::QueuedConnection);
    }
};
class GlSurface : public QQuickFramebufferObject {
    Shared engine;
    class Renderer : public QQuickFramebufferObject::Renderer {
        RenderContext renderContext;

      public:
        explicit Renderer(const Shared& engine) : renderContext(engine) {
            mpv_opengl_init_params gl{[](void*, const char* name) -> void* {
                                          return reinterpret_cast<void*>(
                                              QOpenGLContext::currentContext()->getProcAddress(name));
                                      },
                                      nullptr};
            mpv_render_param p[] = {
                {MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_OPENGL)},
                {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl},
                engine->display,
                {MPV_RENDER_PARAM_INVALID, nullptr}};
            const auto glApi = QOpenGLContext::currentContext()->functions();
            const auto renderer =
                QByteArray(reinterpret_cast<const char*>(glApi->glGetString(GL_RENDERER))).toLower();
            emit engine->property("renderer", QString::fromUtf8(renderer));
            renderContext.initialize(p, renderer.contains("llvmpipe") ||
                                            renderer.contains("softpipe") ||
                                            renderer.contains("swrast"));
        }
        void render() override {
            if (!renderContext.ctx)
                return;
            QQuickOpenGLUtils::resetOpenGLState();
            auto f = framebufferObject();
            mpv_opengl_fbo data{int(f->handle()), f->width(), f->height(), 0};
            int flip = 0, wait = 0;
            mpv_render_param p[] = {{MPV_RENDER_PARAM_OPENGL_FBO, &data},
                                    {MPV_RENDER_PARAM_FLIP_Y, &flip},
                                    {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &wait},
                                    {MPV_RENDER_PARAM_INVALID, nullptr}};
            mpv_render_context_update(renderContext.ctx);
            mpv_render_context_render(renderContext.ctx, p);
            QQuickOpenGLUtils::resetOpenGLState();
        }
    };

  public:
    GlSurface(QQuickItem* p, const Shared& e) : QQuickFramebufferObject(p), engine(e) {
        connect(e.get(), &Engine::frame, this, [this] { update(); }, Qt::QueuedConnection);
    }
    Renderer* createRenderer() const override {
        return new Renderer(engine);
    }
};
class CpuSurface : public QQuickPaintedItem {
    RenderContext renderContext;
    QImage pixels;

  public:
    CpuSurface(QQuickItem* parent, const Shared& e) : QQuickPaintedItem(parent), renderContext(e) {
        mpv_render_param p[] = {{MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_SW)},
                                {MPV_RENDER_PARAM_INVALID, nullptr}};
        connect(e.get(), &Engine::frame, this, [this]() { update(); }, Qt::QueuedConnection);
        renderContext.initialize(p);
    }
    void paint(QPainter* painter) override {
        if (!renderContext.ctx || width() < 1 || height() < 1)
            return;
        int size[] = {int(width()), int(height())};
        if (pixels.size() != QSize(size[0], size[1]))
            pixels = QImage(size[0], size[1], QImage::Format_RGB32);
        if (pixels.isNull())
            return;
        size_t stride = pixels.bytesPerLine();
        int wait = 0;
        mpv_render_param p[] = {{MPV_RENDER_PARAM_SW_SIZE, size},
                                {MPV_RENDER_PARAM_SW_FORMAT, const_cast<char*>("bgr0")},
                                {MPV_RENDER_PARAM_SW_STRIDE, &stride},
                                {MPV_RENDER_PARAM_SW_POINTER, pixels.bits()},
                                {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &wait},
                                {MPV_RENDER_PARAM_INVALID, nullptr}};
        mpv_render_context_update(renderContext.ctx);
        mpv_render_context_render(renderContext.ctx, p);
        // libmpv's bgr0 padding byte is undefined. Qt's software compositor uses it as alpha.
        for (int y = 0; y < pixels.height(); ++y) {
            auto row = reinterpret_cast<QRgb*>(pixels.scanLine(y));
            for (int x = 0; x < pixels.width(); ++x)
                row[x] |= 0xff000000;
        }
        painter->drawImage(QPointF(0, 0), pixels);
    }
};
class Player : public QQuickItem {
    Q_OBJECT
    Shared engine;
    QQuickItem* surface = nullptr;

  public:
    Q_INVOKABLE void start(const QString& path, const QVariantMap& options, bool muted) {
        if (engine || !window())
            return;
        engine = Shared(new Engine, [](Engine* e) {
            if (e->thread() == QThread::currentThread())
                delete e;
            else
                e->deleteLater();
        });
        connect(engine.get(), &Engine::property, this, &Player::property);
        connect(engine.get(), &Engine::failure, this, &Player::failure);
        connect(engine.get(), &Engine::warning, this, &Player::warning);
        connect(engine.get(), &Engine::snapshot, this, &Player::snapshot);
        connect(engine.get(), &Engine::playing, this, &Player::playing);
        engine->path = path;
        if (!engine->init(options, muted)) {
            emit failure("Cannot initialize libmpv");
            return;
        }
        if (window()->rendererInterface()->graphicsApi() == QSGRendererInterface::OpenGL)
            surface = new GlSurface(this, engine);
        else
            surface = new CpuSurface(this, engine);
        surface->setSize(size());
    }
    Q_INVOKABLE void command(const QStringList& args) {
        if (engine)
            engine->send(args);
    }
    Q_INVOKABLE void setValue(const QString& key, const QString& value) {
        if (engine)
            engine->send({"set", engine->propertyName(key), value});
    }
    Q_INVOKABLE void grabFrame(const QString& path, const QString& task) {
        if (!engine || path.isEmpty())
            return;
        if (!engine->saving.isEmpty()) {
            emit warning("Finishing the previous frame");
            return;
        }
        if (engine->send({"screenshot-to-file", path, "video"}, Engine::FrameReply)) {
            engine->saving = path;
            engine->action = task;
        }
    }
    void geometryChange(const QRectF& rect, const QRectF& old) override {
        QQuickItem::geometryChange(rect, old);
        if (surface)
            surface->setSize(rect.size());
    }
  signals:
    void property(QString name, QVariant value);
    void playing();
    void failure(QString reason);
    void warning(QString reason);
    void snapshot(QString file, QString task);
};
} // namespace
extern "C" Q_DECL_EXPORT void lunar_register_video() {
    qmlRegisterType<Player>("Lunar.Video", 1, 0, "Player");
}
#include "video.moc"
