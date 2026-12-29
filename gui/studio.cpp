#include "studio.h"
#include "implements.h"
#include "insight.h"
#include "lens.h"
#include "palette.h"
#include <QClipboard>
#include <QCollator>
#include <QColorSpace>
#include <QDateTime>
#include <QDesktopServices>
#include <QDirIterator>
#include <QFile>
#include <QGuiApplication>
#include <QImageReader>
#include <QImageWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLibrary>
#include <QLocale>
#include <QMimeData>
#include <QPainter>
#include <QPluginLoader>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTemporaryFile>
#include <QThread>
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <functional>
#include <poll.h>
#include <unistd.h>

namespace {
QString launcher() {
    return QCoreApplication::applicationDirPath() + "/lunar";
}
QString suffix(const QString& path) {
    return QFileInfo(path).suffix().toLower();
}
bool remote(const QString& path) {
    const auto i = path.indexOf("://");
    return i > 0 &&
           QStringList{"http", "https", "rtsp", "rtmp", "rtsps"}.contains(path.left(i).toLower());
}
QString nameOf(const QString& s) {
    return remote(s) ? QUrl(s).fileName() : QFileInfo(s).fileName();
}
const QSet<QString>& images() {
    static const auto types = [] {
        QSet<QString> r = {"jpg",  "jpeg", "jfif", "svgz", "tif",  "heic", "heif",  "avif", "jxl",
                           "webp", "apng", "ora",  "ico",  "icns", "kra",  "psd",   "xcf",  "dng",
                           "cr2",  "cr3",  "nef",  "arw",  "raf",  "rw2",  "avifs", "jp2",  "j2k",
                           "qoi",  "pcx",  "tga",  "exr",  "tiff", "bmp",  "png",   "gif",  "svg",
                           "pbm",  "pgm",  "ppm",  "xbm",  "xpm"};
        // supportedImageFormats instantiates every codec, including large RAW and HEIF plugins.
        // Discover directory extensions from metadata and load a codec only to read its file.
        for (const auto& root : QCoreApplication::libraryPaths()) {
            QDirIterator files(root + "/imageformats", {"*.so"}, QDir::Files);
            while (files.hasNext()) {
                const auto meta = QPluginLoader(files.next()).metaData()["MetaData"].toObject();
                const auto keys = meta["Keys"].toArray();
                for (const auto& key : keys)
                    r.insert(key.toString().toLower());
            }
        }
        return r;
    }();
    return types;
}
// Fall back only for still formats whose Qt plugins are optional or may reject
// valid subtypes. Run off the GUI thread, never as part of directory prefetch.
QImage readStill(const QString& file, const std::function<bool()>& cancelled) {
    QProcess ffmpeg;
    ffmpeg.setStandardErrorFile(QProcess::nullDevice());
    ffmpeg.start("ffmpeg", {"-nostdin",   "-v",          "error",    "-protocol_whitelist",
                            "file,pipe",  "-max_pixels", "64000000", "-threads",
                            "2",          "-i",          file,       "-map",
                            "0:v:0",      "-frames:v",   "1",        "-c:v",
                            "png",        "-threads",    "2",        "-f",
                            "image2pipe", "pipe:1"});
    if (!ffmpeg.waitForStarted(1500))
        return {};
    QElapsedTimer elapsed;
    elapsed.start();
    while (!ffmpeg.waitForFinished(50) && ffmpeg.state() != QProcess::NotRunning) {
        if (cancelled() || elapsed.elapsed() > 12000 || ffmpeg.bytesAvailable() > 256 * 1024 * 1024) {
            ffmpeg.kill();
            ffmpeg.waitForFinished(500);
            return {};
        }
    }
    if (ffmpeg.exitCode() != 0 || ffmpeg.exitStatus() != QProcess::NormalExit)
        return {};
    auto image = QImage::fromData(ffmpeg.readAllStandardOutput(), "PNG");
    // FFmpeg 5 can omit the linear transfer metadata from the intermediate PNG.
    if (!image.isNull() && !image.colorSpace().isValid() && suffix(file) == "exr") {
        QFile source(file);
        if (source.open(QIODevice::ReadOnly) && source.peek(4) == "\x76\x2f\x31\x01")
            image.setColorSpace(QColorSpace::SRgbLinear);
    }
    return image;
}

const QSet<QString> audio = {"mp3", "m4a",  "m4b", "wav", "aac",  "ac3", "aiff", "aif", "flac", "alac",
                             "ogg", "opus", "oga", "wma", "mka",  "ape", "wv",   "dts", "amr",  "mid",
                             "mpc", "caf",  "au",  "tta", "weba", "dsf", "w64",  "midi"};
const QSet<QString> movies = {"mp4",  "mov",  "avi",  "webm", "mkv", "m4v",  "ts",  "flv",  "mts",
                              "wmv",  "mpg",  "mpeg", "vob",  "ogv", "rmvb", "asf", "m2v",  "m2ts",
                              "m3u8", "m3u",  "f4v",  "mxf",  "3gp", "3g2",  "mpd", "divx", "mjpeg",
                              "mjpg", "h264", "hevc", "h265", "av1", "3gpp", "dv"};
bool isClip(const QString& s) {
    return remote(s) || audio.contains(suffix(s)) || movies.contains(suffix(s));
}
QString pathOf(const QString& p) {
    if (p.startsWith("file://"))
        return QUrl(p).toLocalFile();
    if (remote(p) || p.isEmpty() || p == "-")
        return p;
    return QFileInfo(p).absoluteFilePath();
}
QString cacheKey(const QString& file) {
    const QFileInfo fi(file);
    return file + "|" + QString::number(fi.size()) + "|" +
           QString::number(fi.lastModified().toMSecsSinceEpoch());
}
// Annotations hide pixels, but a PNG text chunk can still contain the original text.
// Keep display metadata and exclude those chunks from edits, exports and the clipboard.
QImage rasterOnly(const QImage& image) {
    if (image.isNull() || image.textKeys().isEmpty())
        return image;
    QImage view(image.constBits(), image.width(), image.height(), image.bytesPerLine(), image.format());
    auto clean = view.copy();
    if (image.colorCount())
        clean.setColorTable(image.colorTable());
    clean.setColorSpace(image.colorSpace());
    clean.setDevicePixelRatio(image.devicePixelRatio());
    clean.setDotsPerMeterX(image.dotsPerMeterX());
    clean.setDotsPerMeterY(image.dotsPerMeterY());
    return clean;
}
void retainClipboard() {
    auto* clipboard = QGuiApplication::clipboard();
    if (!clipboard->ownsClipboard())
        return;
    const auto binary = QStandardPaths::findExecutable("wl-copy");
    const auto* data = clipboard->mimeData();
    if (binary.isEmpty() || !data || (!data->hasImage() && !data->hasText()))
        return;
    QTemporaryFile input;
    if (!input.open())
        return;
    QString type;
    if (data->hasImage()) {
        type = "image/png";
        if (!clipboard->image().save(&input, "PNG"))
            return;
    } else {
        type = "text/plain;charset=utf-8";
        const auto bytes = data->text().toUtf8();
        if (input.write(bytes) != bytes.size())
            return;
    }
    if (!input.flush() || !clipboard->ownsClipboard())
        return;
    QProcess owner;
    owner.setProgram(binary);
    owner.setArguments({"--type", type});
    owner.setStandardInputFile(input.fileName());
    owner.setStandardOutputFile(QProcess::nullDevice());
    owner.setStandardErrorFile(QProcess::nullDevice());
    owner.startDetached();
}
QString failure(const QProcess& p) {
    return p.errorString().isEmpty() ? QStringLiteral("Action failed") : p.errorString();
}
} // namespace

Studio::Studio(QVariantMap options, bool testMode) : test(testMode), settings(std::move(options)) {
    if (!test && QGuiApplication::platformName() == "wayland")
        connect(qApp, &QCoreApplication::aboutToQuit, this, retainClipboard);
    pool.setMaxThreadCount(3);
    picker = new Words::Picker(launcher(), this);
    connect(picker, &Words::Picker::copied, this, &Studio::copyText);
    connect(picker, &Words::Picker::translated, this, &Studio::translate);
    connect(picker, &Words::Picker::opened, this, [this](const QUrl& url) {
        if (!QDesktopServices::openUrl(url))
            emit toast("Cannot open link");
    });
    inspect.setSingleShot(true);
    connect(this, &Studio::updated, this, [this] {
        clearSearchError();
        inspect.stop();
        if (!link.isEmpty()) {
            link = QUrl();
            emit qrChanged();
        }
        if (has("text") && !video && loaded && !doc.canUndo() && !doc.base().isNull())
            inspect.start(250);
    });
    connect(&inspect, &QTimer::timeout, this, [this] {
        pool.start(
            [this, image = doc.base(), version = rev] {
                const auto url = Insight::scan(image);
                if (url.isEmpty())
                    return;
                QMetaObject::invokeMethod(
                    this,
                    [this, url, version] {
                        if (version != rev)
                            return;
                        link = url;
                        emit qrChanged();
                    },
                    Qt::QueuedConnection);
            },
            -1);
    });
    viewerPreferences = settings.value("viewer").toMap();
    cache.setMaxCost(viewerPreferences.value("image_cache_mib", 128).toInt() * 1024);
    if (!test && settings.contains("config")) {
        const auto path = configPath();
        connect(qApp, &QGuiApplication::applicationStateChanged, this,
                [this, path, last = QFileInfo(path).lastModified()](Qt::ApplicationState state) mutable {
                    if (state != Qt::ApplicationActive)
                        return;
                    const auto current = QFileInfo(path).lastModified();
                    if (current == last)
                        return;
                    last = current;
                    reloadViewer();
                });
    }
    prefetch.setSingleShot(true);
    connect(&prefetch, &QTimer::timeout, this, [this] {
        if (files.size() < 2 || dirty() || !cache.maxCost() || !has("image"))
            return;
        for (int d : {1, -1}) {
            const int pos = idx + d;
            if (pos < 0 || pos >= files.size())
                continue;
            const QString p = files[pos];
            if (isClip(p) || p.startsWith("/run/user/") || p.startsWith("/mnt/") ||
                p.startsWith("/media/"))
                continue;
            int id = requestId;
            pool.start(
                [this, id, p] {
                    if (id != requestId)
                        return;
                    const auto fs = QStorageInfo(p).fileSystemType();
                    if (fs.isEmpty() || fs.startsWith("fuse") || fs.startsWith("nfs") || fs == "cifs")
                        return;
                    const auto key = cacheKey(p);
                    QMetaObject::invokeMethod(
                        this,
                        [this, id, p, key] {
                            if (id == requestId && !cache.contains(key))
                                decode(p, id, true);
                        },
                        Qt::QueuedConnection);
                },
                -2);
        }
    });
}
Studio::~Studio() {
    ++requestId;
    ++directoryId;
    ++comparisonId;
    pool.clear();
    pool.waitForDone();
    if (upload)
        upload->cancel();
    for (auto p : findChildren<QProcess*>())
        if (p->state() != QProcess::NotRunning) {
            p->terminate();
            if (!p->waitForFinished(500)) {
                p->kill();
                p->waitForFinished(200);
            }
        }
}
bool Studio::has(const QString& key) const {
    return settings.value("modules").toMap().value(key, true).toBool();
}
QString Studio::configPath() const {
    return settings
        .value("config", QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) +
                             "/lunar/lunar.toml")
        .toString();
}
QString Studio::local(const QUrl& url) const {
    return url.isLocalFile() ? url.toLocalFile() : url.toString();
}
QUrl Studio::preview(int index) const {
    const auto file = files.value(index);
    if (!QDir::isAbsolutePath(file) || audio.contains(suffix(file)) ||
        !has(isClip(file) ? "playback" : "image"))
        return {};
    return QUrl("image://preview/" +
                QString::fromLatin1(file.toUtf8().toBase64(QByteArray::Base64UrlEncoding |
                                                           QByteArray::OmitTrailingEquals)));
}
namespace {
class PreviewResponse final : public QQuickImageResponse {
    std::atomic_bool cancelled{false};
    QImage image;

  public:
    void cancel() override { cancelled = true; }
    QQuickTextureFactory* textureFactory() const override {
        return QQuickTextureFactory::textureFactoryForImage(image);
    }
    void load(const QString& id, const std::atomic_bool& closing);
};

void PreviewResponse::load(const QString& id, const std::atomic_bool& closing) {
    const auto stopped = [&] { return cancelled || closing; };
    const auto path =
        QString::fromUtf8(QByteArray::fromBase64(id.toLatin1(), QByteArray::Base64UrlEncoding));
    const QSize limit(200, 134);
    if (!stopped() && QDir::isAbsolutePath(path) && QFileInfo(path).isFile()) {
        if (!isClip(path)) {
            QImageReader reader(path);
            reader.setAutoTransform(true);
            if (reader.size().isValid())
                reader.setScaledSize(reader.size().scaled(limit, Qt::KeepAspectRatio));
            if (!stopped())
                image = reader.read();
        } else if (!QStorageInfo(path).fileSystemType().startsWith("fuse") && !stopped()) {
            QProcess frame;
            frame.setStandardErrorFile(QProcess::nullDevice());
            frame.start("ffmpeg", {"-nostdin",
                                   "-v",
                                   "error",
                                   "-protocol_whitelist",
                                   "file",
                                   "-max_pixels",
                                   "64000000",
                                   "-threads",
                                   "1",
                                   "-i",
                                   path,
                                   "-map",
                                   "0:v:0",
                                   "-frames:v",
                                   "1",
                                   "-vf",
                                   "scale=200:134:force_original_aspect_ratio=decrease",
                                   "-threads",
                                   "1",
                                   "-c:v",
                                   "png",
                                   "-f",
                                   "image2pipe",
                                   "pipe:1"});
            QElapsedTimer elapsed;
            elapsed.start();
            while (frame.state() != QProcess::NotRunning && !frame.waitForFinished(40)) {
                if (stopped() || elapsed.elapsed() >= 1400) {
                    frame.kill();
                    frame.waitForFinished(250);
                    break;
                }
            }
            if (!stopped() && frame.exitStatus() == QProcess::NormalExit && !frame.exitCode())
                image = QImage::fromData(frame.readAllStandardOutput(), "PNG");
        }
    }
    if (image.isNull() && !stopped()) {
        image = QImage(1, 1, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
    }
    emit finished();
}
} // namespace

PreviewProvider::PreviewProvider() {
    workers.setMaxThreadCount(std::clamp(QThread::idealThreadCount() / 2, 1, 3));
    workers.setThreadPriority(QThread::LowPriority);
}
PreviewProvider::~PreviewProvider() {
    closing = true;
    workers.waitForDone();
}
QQuickImageResponse* PreviewProvider::requestImageResponse(const QString& id, const QSize&) {
    auto* response = new PreviewResponse;
    workers.start([this, response, id] { response->load(id, closing); });
    return response;
}

QStringList Studio::names() const {
    QStringList n;
    n.reserve(files.size());
    for (const auto& f : files)
        n << nameOf(f);
    return n;
}
QVariantMap Studio::info() const {
    const auto& img = doc.base();
    return {{"name", nameOf(current)},
            {"file", current},
            {"index", idx},
            {"count", files.size()},
            {"url", QUrl::fromLocalFile(current)},
            {"video", video},
            {"audio", audio.contains(suffix(current))},
            {"remote", remote(current)},
            {"animation", animation},
            {"width", img.width()},
            {"height", img.height()},
            {"format", suffix(current).toUpper()},
            {"ms", decodedAt},
            {"loaded", loaded},
            {"comparison", nameOf(compareFile)}};
}
QImage Studio::getImage(const QString& id) const {
    if (id.startsWith("ambient"))
        return doc.base().scaled(6, 6, Qt::IgnoreAspectRatio, Qt::FastTransformation);
    if (id.startsWith("small") && !doc.base().isNull()) {
        const QSize size(240, 160);
        auto small = doc.base().scaled(size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        return small.copy(QRect({(small.width() - size.width()) / 2, (small.height() - size.height()) / 2}, size));
    }
    return id.startsWith("other") ? reference : doc.base();
}
void Studio::replaceList(QStringList list) {
    files = std::move(list);
    idx = std::max(0, int(files.indexOf(current)));
    emit listChanged();
    emit changed();
}
void Studio::open(const QStringList& paths) {
    if (paths.isEmpty())
        return;
    ++directoryId;
    QStringList list;
    for (const auto& f : paths)
        if (!f.isEmpty())
            list.append(pathOf(f));
    if (list.isEmpty())
        return;
    if (list.contains("-")) {
        if (list.size() != 1)
            return fail("Use standard input by itself");
        compare({});
        replaceList(list);
        if (settings.value("play").toBool()) {
            display("-");
            return;
        }
        if (!has("image") || !scratch.isValid())
            return fail("Image input unavailable");
        const auto path = scratch.filePath("Input-" + QString::number(++counter) + ".png");
        const int id = directoryId;
        pool.start([this, path, id] {
            QFile out(path);
            bool ok = out.open(QIODevice::NewOnly | QIODevice::WriteOnly);
            while (ok && id == directoryId) {
                pollfd descriptor{STDIN_FILENO, POLLIN, 0};
                int ready = ::poll(&descriptor, 1, 100);
                if (!ready || (ready < 0 && errno == EINTR))
                    continue;
                if (ready < 0) {
                    ok = false;
                    break;
                }
                char bytes[65536];
                const auto count = ::read(STDIN_FILENO, bytes, sizeof bytes);
                if (count < 0 && (errno == EINTR || errno == EAGAIN))
                    continue;
                if (count <= 0) {
                    ok = count == 0;
                    break;
                }
                ok = out.size() + count <= 256 * 1024 * 1024 && out.write(bytes, count) == count;
            }
            out.close();
            QMetaObject::invokeMethod(
                this,
                [this, path, id, ok] {
                    if (id != directoryId)
                        return;
                    if (!ok)
                        return fail("Input failed or exceeded 256 MiB");
                    replaceList({path});
                    display(path);
                },
                Qt::QueuedConnection);
        });
        return;
    }
    if (list.size() == 1 && !remote(list[0]) && QFileInfo(list[0]).isDir()) {
        scan(list[0], true);
        return;
    }
    if (settings.value("compare").toBool() && list.size() == 2) {
        replaceList({list.front()});
        display(list.front());
        compare(list.last());
        return;
    }
    compare({});
    replaceList(list);
    display(files.front());
    if (list.size() == 1 && !remote(current))
        scan(QFileInfo(current).absolutePath(), false);
}
void Studio::scan(QString dir, bool choose) {
    int id = ++directoryId;
    const bool pics = has("image"), clips = has("playback");
    pool.start(
        [this, dir, id, choose, pics, clips] {
            QCollator c;
            // Qt's C locale compares code units even with numeric collation enabled.
            if (c.locale().language() == QLocale::C)
                c.setLocale(QLocale(QLocale::English));
            c.setNumericMode(true);
            c.setCaseSensitivity(Qt::CaseInsensitive);
            const auto prefix = dir.size() + (dir.endsWith('/') ? 0 : 1);
            const auto before = [&](const QString& a, const QString& b) {
                const auto order = c.compare(QStringView(a).mid(prefix), QStringView(b).mid(prefix));
                return order == 0 ? a < b : order < 0;
            };

            QString first;
            QStringList paths;
            const auto& pictures = images();
            QDirIterator it(dir, QDir::Files | QDir::NoDotAndDotDot);
            while (it.hasNext()) {
                if (id != directoryId)
                    return;
                const auto file = it.nextFileInfo();
                const auto ext = file.suffix().toLower();
                if (!(pics && pictures.contains(ext)) &&
                    !(clips && (movies.contains(ext) || audio.contains(ext))))
                    continue;
                const auto path = file.filePath();
                if (choose && (first.isEmpty() || before(path, first))) {
                    if (!file.isReadable())
                        continue;
                    first = path;
                }
                paths.append(path);
            }
            // Start decoding the first readable file while the rest of the folder is sorted.
            if (choose) {
                QMetaObject::invokeMethod(
                    this,
                    [this, id, first] {
                        if (id != directoryId)
                            return;
                        if (first.isEmpty())
                            return fail("No supported media in this folder");
                        compare({});
                        replaceList({first});
                        display(first);
                    },
                    Qt::QueuedConnection);
                if (paths.size() < 2)
                    return;
            }

            struct Entry {
                QString path;
                QCollatorSortKey key;
            };
            QList<Entry> sorted;
            sorted.reserve(paths.size());
            for (auto& path : paths) {
                if (id != directoryId)
                    return;
                if (path == first || QFileInfo(path).isReadable())
                    sorted.append(Entry{path, c.sortKey(path.mid(prefix))});
            }
            std::sort(sorted.begin(), sorted.end(), [](const Entry& a, const Entry& b) {
                const auto order = a.key.compare(b.key);
                return order == 0 ? a.path < b.path : order < 0;
            });
            paths.clear();
            for (auto& entry : sorted)
                paths.append(std::move(entry.path));
            QMetaObject::invokeMethod(
                this,
                [this, id, paths] {
                    if (id != directoryId || !paths.contains(current))
                        return;
                    replaceList(paths);
                    if (loaded)
                        prefetch.start(160);
                },
                Qt::QueuedConnection);
        },
        -1);
}
void Studio::select(int i) {
    if (i < 0 || i >= files.size() || i == idx)
        return;
    idx = i;
    if (comparing())
        compare({});
    display(files[i]);
}
void Studio::next(int d) {
    if (files.size() > 1)
        select((idx + d + files.size()) % files.size());
}
void Studio::waveform(double seconds) {
    if (!audio.contains(suffix(current)) || remote(current) || seconds <= 0 || seconds > 3600)
        return;
    pool.start(
        [this, file = current, id = requestId.load()] {
            if (id != requestId || !QFileInfo(file).isFile())
                return;
            const auto fs = QStorageInfo(file).fileSystemType();
            if (fs.startsWith("fuse") || fs.startsWith("nfs") || fs == "cifs")
                return;
            QProcess decoder;
            decoder.setStandardErrorFile(QProcess::nullDevice());
            decoder.start("ffmpeg", {"-v", "error", "-nostdin", "-protocol_whitelist", "file",
                                     "-threads", "1", "-i", file, "-map", "0:a:0", "-ac", "1", "-ar",
                                     "4000", "-f", "u8", "pipe:1"});
            if (!decoder.waitForStarted(600))
                return;
            QElapsedTimer elapsed;
            elapsed.start();
            while (decoder.state() != QProcess::NotRunning && !decoder.waitForFinished(40)) {
                if (id != requestId || elapsed.elapsed() > 6000 ||
                    decoder.bytesAvailable() > 16 * 1024 * 1024) {
                    decoder.kill();
                    decoder.waitForFinished(200);
                    return;
                }
            }
            if (id != requestId || decoder.exitCode() != 0 ||
                decoder.exitStatus() != QProcess::NormalExit)
                return;
            const auto samples = decoder.readAllStandardOutput();
            if (samples.isEmpty())
                return;
            constexpr int bins = 1024;
            QVariantList levels;
            levels.reserve(bins);
            for (int i = 0; i < bins; i++) {
                const auto lo = samples.size() * i / bins, hi = samples.size() * (i + 1) / bins;
                qreal power = 0;
                for (auto j = lo; j < hi; j++) {
                    double sample = (uchar(samples[j]) - 128) / 128.;
                    power += sample * sample;
                }
                levels.push_back(std::sqrt(std::sqrt(power / qMax<qsizetype>(1, hi - lo))));
            }
            QMetaObject::invokeMethod(
                this,
                [this, id, levels] {
                    if (id == requestId)
                        emit envelope(levels);
                },
                Qt::QueuedConnection);
        },
        -2);
}
bool Studio::loadPlayer() {
    static const auto reg = [] {
        QLibrary loader(QCoreApplication::applicationDirPath() + "/../lib/lunar/liblunar-video");
        loader.setLoadHints(QLibrary::PreventUnloadHint);
        auto init = reinterpret_cast<void (*)()>(loader.resolve("lunar_register_video"));
        if (!init) {
            qWarning() << loader.errorString();
            return false;
        }
        init();
        return true;
    }();
    return reg;
}
void Studio::display(const QString& p) {
    prefetch.stop();
    elapsed.start();
    ++requestId;
    current = p;
    video = isClip(p) || p == "-";
    animation = false;
    loaded = false;
    decodedAt = 0;
    if (waiting)
        cancel();
    doc.reset({});
    emit changed();
    ++rev;
    emit updated();
    emit mediaChanged();
    if (video) {
        if (!has("playback"))
            return fail("Playback disabled");
        if (remote(p) && !has("streaming"))
            return fail("Streaming disabled");
        if (!loadPlayer())
            return fail("Install the Lunar playback module to play this file");
        loaded = true;
        emit changed();
        eventHook("on_media_open", p);
        return;
    }
    if (!has("image"))
        return fail("Image module disabled");
    if (const auto* hit = cache.object(cacheKey(p))) {
        accept(*hit, false);
        return;
    }
    decode(p, requestId.load());
}
void Studio::decode(QString path, int id, bool preload, bool second) {
    const auto maxCost = cache.maxCost();
    pool.start(
        [this, path, id, preload, second, maxCost] {
            auto stale = [&]() { return id != (second ? comparisonId : requestId).load(); };
            if (stale())
                return;
            QElapsedTimer decodeTimer;
            decodeTimer.start();
            QFile input(path);
            QImageReader reader(path);
            reader.setAutoTransform(true);
            // Older Qt releases probe every plugin before their built-in PNG reader.
            // Stdin may have been buffered with a .png suffix despite a different format.
            if (suffix(path) == "png" && input.open(QIODevice::ReadOnly)) {
                reader.setDevice(&input);
                if (input.peek(8) == "\x89PNG\r\n\x1a\n") {
                    reader.setFormat("png");
                    reader.setAutoDetectImageFormat(false);
                } else {
                    reader.setDecideFormatFromContent(true);
                }
            } else if (!reader.canRead()) {
                reader.setDecideFormatFromContent(true);
            }
            bool animated = reader.supportsAnimation() && reader.imageCount() != 1;
            if (preload && animated)
                return;
            const auto size = reader.size();
            if (preload && qint64(size.width()) * size.height() * 4 > qint64(maxCost) * 512)
                return;
            if (stale())
                return;
            auto image = reader.read();
            const auto error = reader.errorString();
            if (image.isNull() && !preload && !stale() && images().contains(suffix(path))) {
                image = readStill(path, stale);
                animated = false;
            }
            if (!image.isNull() && image.colorSpace().isValid() &&
                image.colorSpace() != QColorSpace::SRgb)
                image.convertToColorSpace(QColorSpace::SRgb);
            image = rasterOnly(image);
            if (stale())
                return;
            const auto key = cacheKey(path);
            QMetaObject::invokeMethod(
                this,
                [this, id, preload, second, image, animated, error, path, key,
                 millis = decodeTimer.elapsed()] {
                    if (id != (second ? comparisonId : requestId).load())
                        return;
                    if (image.isNull()) {
                        if (second) {
                            compare({});
                            emit toast("Cannot compare: " + error);
                        } else if (!preload) {
                            if (!images().contains(suffix(path)) && has("playback") && loadPlayer()) {
                                video = true;
                                loaded = true;
                                emit changed();
                                emit mediaChanged();
                            } else
                                fail("Cannot open " + nameOf(path) + ": " + error);
                        }
                        return;
                    }
                    if (second) {
                        reference = image;
                        compareFile = path;
                        emit changed();
                        emit updated();
                        return;
                    }
                    if (!animated)
                        cache.insert(key, new QImage(image), int(image.sizeInBytes() / 1024) + 1);
                    if (!preload)
                        accept(image, animated, millis);
                },
                Qt::QueuedConnection);
        },
        preload ? -2 : 1);
}
void Studio::accept(QImage img, bool animated, qint64 decodeTime) {
    doc.reset(std::move(img));
    animation = animated;
    loaded = true;
    decodedAt = decodeTime;
    refresh();
    emit ready();
    eventHook("on_image_open", current);
    prefetch.start(160);
}
void Studio::playbackFailed(const QString& reason) {
    // A backend may fail during Loader.onLoaded. Let the binding finish before unloading it.
    QMetaObject::invokeMethod(
        this,
        [this, id = requestId.load(), reason] {
            if (id != requestId || !video || !loaded)
                return;
            loaded = false;
            emit changed();
            fail(reason);
        },
        Qt::QueuedConnection);
}
void Studio::presented() {
    if (!video || !loaded)
        return;
    decodedAt = elapsed.elapsed();
    emit changed();
    emit ready();
}
void Studio::fail(const QString& msg) {
    emit error(msg);
}
void Studio::compare(const QString& file) {
    if (!has("comparison") && !file.isEmpty())
        return;
    ++comparisonId;
    reference = {};
    compareFile = {};
    if (!file.isEmpty()) {
        auto path = pathOf(file);
        if (isClip(path) != video)
            return fail("Choose two images or two videos");
        if (video) {
            compareFile = path;
            emit changed();
        } else
            decode(path, comparisonId.load(), false, true);
    }
    emit changed();
}
void Studio::refresh() {
    ++rev;
    emit updated();
    emit changed();
}
static Grade gradeOf(const QVariantMap& values) {
    Grade grade;
    for (auto value = values.begin(); value != values.end(); ++value)
        grade.set(value.key(), value.value());
    return grade;
}
QVariantMap Studio::uniforms(const QVariantMap& values) const {
    const auto grade = gradeOf(values);
    auto map = grade.uniforms();
    map["neutral"] = grade.neutral();
    return map;
}
bool Studio::setGrade(const QVariantMap& values) {
    if (!has("annotation") || !doc.setGrade(gradeOf(values)))
        return false;
    animation = false;
    refresh();
    return true;
}
QVariantMap Studio::suggestedGrade() const {
    auto grade = Grade::suggest(doc.base());
    grade.filter = doc.grade().filter;
    grade.intensity = doc.grade().intensity;
    return grade.map();
}
bool Studio::change(const QString& tool, const QVariantList& points, qreal angle) {
    if (!has("annotation"))
        return false;
    QPolygonF polygon;
    for (const auto& point : points)
        polygon << point.toPointF();
    if (polygon.isEmpty())
        polygon << QPointF();
    if (!doc.apply({tool, polygon, {}, 1, {}, angle}))
        return false;
    animation = false;
    refresh();
    return true;
}
bool Studio::commit(const QList<Edit>& marks, const QString& kind) {
    if (!has("annotation") || !doc.commit(marks, kind))
        return false;
    animation = false;
    refresh();
    return true;
}
void Studio::undo() {
    if (doc.undo())
        refresh();
}
void Studio::redo() {
    if (doc.redo())
        refresh();
}
void Studio::revert() {
    if (!current.isEmpty())
        display(current);
}
QString Studio::sample(int x, int y) {
    if (!doc.image().valid(x, y) || !has("color"))
        return {};
    const auto v = doc.image().pixelColor(x, y);
    return v.name(v.alpha() == 255 ? QColor::HexRgb : QColor::HexArgb).toUpper();
}
bool Studio::hasSolar() const {
    const auto apps = settings.value("apps").toMap();
    if (apps.contains("solar"))
        return apps.value("solar").toBool();
    return QFileInfo(QCoreApplication::applicationDirPath() + "/solar").isExecutable();
}
void Studio::visitCode() {
    if (!link.isEmpty() && !QDesktopServices::openUrl(link))
        emit toast("Cannot open link");
}
void Studio::readText(const QString& frame) {
    if (!has("text") || !loaded)
        return;
    if (!frame.isEmpty())
        picker->read(frame, [frame] { return QImage(frame); });
    else if (!video && !doc.image().isNull())
        picker->read(current + '#' + QString::number(rev), [image = doc.image()] { return image; });
}
void Studio::translate(const QString& text) {
    auto url = Insight::translation(text);
    if (url.isEmpty())
        emit toast("Select up to 5,000 characters");
    else if (!QDesktopServices::openUrl(url))
        emit toast("Could not open Google Translate");
}
void Studio::copyText(const QString& text) {
    if (!text.isEmpty()) {
        QGuiApplication::clipboard()->setText(text);
        emit toast("Copied to clipboard");
    }
}
QStringList Studio::annotationTools() const {
    return Implements::tools;
}
QVariantList Studio::pigments() const {
    QVariantList swatches;
    for (const auto& c : Implements::pigments)
        swatches << c.name();
    return swatches;
}
QVariantList Studio::hues() const {
    QVariantList list;
    for (const auto& hue : Colors::hues)
        list << QVariantMap{{"name", hue.name}, {"color", hue.color}};
    return list;
}
QVariantList Studio::shades(const QColor& color) const {
    QVariantList list;
    for (const auto& shade : Colors::shades(color))
        list << QVariantMap{{"name", Colors::text(shade)}, {"color", shade}};
    return list;
}
QVariantList Studio::recentColors() const {
    QVariantList list;
    for (const auto& color : recent.list())
        list << QVariantMap{{"name", Colors::text(color)}, {"color", color}};
    return list;
}
QVariantMap Studio::theme() const {
    return {{"canvas", lunar::canvas},   {"panel", lunar::panel},
            {"header", lunar::header},   {"raised", lunar::raised},
            {"edge", lunar::edge},       {"soft", lunar::soft},
            {"bright", lunar::bright},   {"accent", lunar::accent},
            {"moonlight", lunar::moonlight}, {"destructive", lunar::destructive}};
}
void Studio::copy(const QString& frame) {
    const auto pixels = frame.isEmpty() ? doc.image() : QImage(frame);
    releaseSnapshot(frame);
    if (pixels.isNull()) {
        emit toast("Could not copy these pixels");
        return;
    }
    QGuiApplication::clipboard()->setImage(pixels);
    emit toast(frame.isEmpty() ? "Image copied" : "Frame copied");
}
QUrl Studio::exportTarget(const QString& directory, const QString& name) const {
    QDir folder(directory);
    if (!folder.isAbsolute() || !folder.exists() || name.trimmed().isEmpty() ||
        name != QFileInfo(name).fileName() || name == "." || name == "..")
        return {};
    const QFileInfo file(folder.filePath(name));
    if (file.exists() || file.isSymLink())
        return {};
    return QUrl::fromLocalFile(file.absoluteFilePath());
}
QUrl Studio::suggested(QString ext) const {
    QFileInfo source(current);
    QString dir = source.absolutePath();
    if (remote(current) || dir == scratch.path() || !QFileInfo(dir).isWritable())
        dir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (!QFileInfo(dir).isDir())
        dir = QDir::homePath();
    if (ext.isEmpty())
        ext = video ? (audio.contains(suffix(current)) ? "m4a" : "mp4") : "png";
    const auto base = dir + "/" +
                      (source.completeBaseName().isEmpty() ? "Lunar" : source.completeBaseName()) +
                      "-edit";
    QString file = base + "." + ext;
    for (int i = 2; QFileInfo::exists(file); ++i)
        file = base + QString::number(i) + "." + ext;
    return QUrl::fromLocalFile(file);
}
bool Studio::save(const QUrl& file) {
    if (doc.image().isNull())
        return false;
    const auto path = local(file);
    if (QFileInfo::exists(path)) {
        emit toast("Choose a new file name to preserve existing files");
        return false;
    }
    auto format = suffix(path).toLatin1();
    if (format.isEmpty())
        format = "png";
    QTemporaryFile tmp(QFileInfo(path).absolutePath() + "/.lunar-XXXXXX");
    if (!tmp.open()) {
        emit toast(tmp.errorString());
        return false;
    }
    QImageWriter writer(&tmp, format);
    if (!writer.canWrite() || !writer.write(doc.image()) || !tmp.flush()) {
        emit toast("Could not save: " + writer.errorString());
        return false;
    }
    tmp.close();
    if (!tmp.rename(path)) {
        emit toast(tmp.errorString());
        return false;
    }
    tmp.setAutoRemove(false);
    doc.markExported();
    emit updated();
    emit toast("Saved " + nameOf(path));
    eventHook("after_export", path);
    return true;
}
QString Studio::snapshot() {
    if (!scratch.isValid() || doc.image().isNull())
        return {};
    const auto path = scratch.filePath(QString::number(++counter) + ".png");
    if (!doc.image().save(path))
        return {};
    return path;
}
void Studio::releaseSnapshot(const QString& path) const {
    if (!path.isEmpty() && scratch.isValid() && path != current &&
        QFileInfo(path).absolutePath() == scratch.path())
        QFile::remove(path);
}
void Studio::eventHook(QString name, QString path) {
    if (!test && has("extensions") && settings.value("hooks").toStringList().contains(name))
        newWindow({"hook", name, path});
}
void Studio::newWindow(const QStringList& args) {
    if (!QProcess::startDetached(launcher(), args))
        emit toast("Unable to start Lunar");
}
void Studio::request(const QString& task, const QStringList& args, const QString& input) {
    if (waiting) {
        releaseSnapshot(input);
        emit toast("An action is already running");
        return;
    }
    QStringList command;
    QString temp = input;
    if (task == "modules") {
        command = {"modules"};
        command += args;
    } else if (task == "info" || task == "transcribe") {
        const QString path = input.isEmpty() ? current : input;
        if (path.isEmpty())
            return;
        command = {task, path};
        command += args;
    } else if (task == "export") {
        command = {"export", current};
        command += args;
    } else {
        auto path = input.isEmpty() ? current : input;
        if (doc.canUndo() && input.isEmpty())
            path = temp = snapshot();
        if (path.isEmpty()) {
            emit toast("Unable to prepare action input");
            return;
        }
        const auto provider =
            task == "visual_search" ? settings.value("search_provider").toString() : task.mid(4);
        command = {"run", provider, "--", path};
        command += args;
    }
    auto p = new QProcess(this);
    if (!temp.isEmpty())
        connect(p, &QObject::destroyed, this, [this, temp] { releaseSnapshot(temp); });
    job = p;
    waiting = true;
    emit changed();
    auto finish = [this, p, task](bool ok) {
        if (job != p)
            return;
        waiting = false;
        job = nullptr;
        emit changed();
        auto text = QString::fromUtf8(p->readAllStandardOutput());
        auto err = QString::fromUtf8(p->readAllStandardError()).trimmed();
        if (ok)
            emit completed(task, text);
        else
            emit toast(err.isEmpty() ? failure(*p) : err.left(280));
        p->deleteLater();
    };
    connect(p, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            finish(false);
    });
    connect(p, &QProcess::finished, this, [finish](int code, QProcess::ExitStatus status) {
        finish(code == 0 && status == QProcess::NormalExit);
    });
    p->setProgram(launcher());
    p->setArguments(command);
    p->start();
    p->closeWriteChannel();
}
void Studio::cancel() {
    if (upload) {
        upload->cancel();
        upload = nullptr;
        waiting = false;
        searchPixels = {};
        emit changed();
        return;
    }
    if (!job)
        return;
    auto p = job;
    job = nullptr;
    waiting = false;
    connect(p, &QProcess::finished, p, &QObject::deleteLater);
    p->terminate();
    QTimer::singleShot(1000, p, [p] {
        if (p->state() != QProcess::NotRunning)
            p->kill();
        p->deleteLater();
    });
    emit changed();
}
void Studio::paste() {
    const auto* md = QGuiApplication::clipboard()->mimeData();
    if (!md)
        return;
    if (md->hasUrls()) {
        QStringList paths;
        for (const auto& u : md->urls())
            if (u.isLocalFile())
                paths << local(u);
        if (!paths.isEmpty()) {
            open(paths);
            return;
        }
    }
    const auto img = QGuiApplication::clipboard()->image();
    if (img.isNull()) {
        emit toast("Clipboard has no image");
        return;
    }
    const auto p = scratch.filePath("Clipboard-" + QString::number(++counter) + ".png");
    if (!scratch.isValid() || !img.save(p))
        return fail("Could not open clipboard");
    open({p});
}
void Studio::reveal() {
    if (!remote(current))
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(current).absolutePath()));
}
void Studio::reloadViewer() {
    auto* read = new QProcess(this);
    connect(read, &QProcess::finished, this, [this, read](int code, QProcess::ExitStatus status) {
        read->deleteLater();
        if (code || status != QProcess::NormalExit)
            return;
        QVariantMap next;
        const auto items = QJsonDocument::fromJson(read->readAllStandardOutput()).array();
        for (const QJsonValue item : items) {
            const auto key = item["key"].toString();
            if (key.startsWith("viewer."))
                next.insert(key.mid(7), item["value"].toVariant());
        }
        if (next.isEmpty() || next == viewerPreferences)
            return;
        viewerPreferences = next;
        cache.setMaxCost(next.value("image_cache_mib", 128).toInt() * 1024);
        emit viewerPreferencesChanged();
    });
    connect(read, &QProcess::errorOccurred, read, [read](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            read->deleteLater();
    });
    read->start(launcher(), {"config", "list", "--json"});
}
void Studio::openSettings() {
    newWindow({"preferences"});
}
void Studio::editFrame(const QString& file) {
    QProcess child;
    child.setProgram(launcher());
    child.setArguments({"edit", "-"});
    child.setStandardInputFile(file);
    if (!child.startDetached())
        emit toast("Unable to open this frame");
    releaseSnapshot(file);
}
void Studio::lens(const QString& frame) {
    if (!has("visual_search") || waiting) {
        releaseSnapshot(frame);
        return;
    }
    if (settings.value("providers").toStringList().contains("visual_search")) {
        request("visual_search", {}, frame);
        return;
    }
    lensError.clear();
    searchPixels = frame.isEmpty() ? doc.image() : QImage(frame);
    releaseSnapshot(frame);
    submitSearch();
}
void Studio::clearSearchError() {
    if (lensError.isEmpty())
        return;
    lensError.clear();
    searchPixels = {};
    emit changed();
}
void Studio::retrySearch() {
    if (waiting || lensError.isEmpty())
        return;
    submitSearch();
}
void Studio::submitSearch() {
    lensError.clear();
    waiting = true;
    upload = new Insight::Lens(this, searchPixels, [this](QString error) {
        upload = nullptr;
        waiting = false;
        lensError = std::move(error);
        if (lensError.isEmpty())
            searchPixels = {};
        emit changed();
    });
    emit changed();
}
QString Studio::shortcut(const QString& action) const {
    return settings.value("bindings").toMap().key(action);
}
