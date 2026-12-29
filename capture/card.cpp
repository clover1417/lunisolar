#include "card.h"
#include "delivery.h"
#include "kit.h"
#include "library.h"
#include "surface.h"
#include <QApplication>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDrag>
#include <QFile>
#include <QFileInfo>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMimeData>
#include <QMouseEvent>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <memory>

namespace shutter {
namespace {
using namespace look;

const QString& cardSocket() {
    static const auto path = [] {
        const auto seat = qApp->platformName() == "wayland" ? qgetenv("WAYLAND_DISPLAY") + ":"
                                                             : ":" + qgetenv("DISPLAY");
        const auto id = QCryptographicHash::hash(seat, QCryptographicHash::Sha256).toHex().left(12);
        return runtime("solar-saved-" + id + ".sock");
    }();
    return path;
}

class Result final : public Surface {
    QString file, detail, warning;
    Delivery delivery;
    QImage cover;
    QTimer dismiss;
    QProcess preview, probe;
    QLocalServer turn;
    QPoint pressed;
    bool dragging = false, copied = false;
    enum Page { Actions, More, Confirm };
    Page page = Actions;
    int inset = 0, start = 0;
    void replacePrevious() {
        const auto& name = cardSocket();
        QLocalSocket previous;
        previous.connectToServer(name);
        if (previous.waitForConnected(200)) {
            if (previous.state() == QLocalSocket::ConnectedState)
                previous.waitForDisconnected(400);
        } else if (previous.error() == QLocalSocket::ConnectionRefusedError)
            QLocalServer::removeServer(name);
        turn.setSocketOptions(QLocalServer::UserAccessOption);
        connect(&turn, &QLocalServer::newConnection, this, [this] { finish(); });
        if (!turn.listen(name))
            qWarning() << "Solar saved recording:" << turn.errorString();
    }
    void hidden() {
        // A disconnect releases all pending captures, even if we must keep serving the clipboard.
        while (auto* client = turn.nextPendingConnection())
            client->deleteLater();
        turn.close();
        if (!copied || !qApp->clipboard()->ownsClipboard())
            qApp->quit();
    }
    void finish() {
        if (cleared())
            return;
        dismiss.stop();
        if (translucent())
            return vanish([this] { hidden(); });
        hide();
        QGuiApplication::sync();
        hidden();
    }
    void showDetail(QString message) {
        detail = message;
        update();
        dismiss.start();
    }
    QMimeData* urls() const {
        auto* data = new QMimeData;
        data->setUrls({QUrl::fromLocalFile(file)});
        return data;
    }
    void copy() {
        const auto wl = QStandardPaths::findExecutable("wl-copy");
        if (qApp->platformName() == "wayland" && !wl.isEmpty() &&
            Delivery::detach(wl, {"--type", "text/uri-list",
                                  QUrl::fromLocalFile(file).toString(QUrl::FullyEncoded) + "\r\n"})) {
            showDetail("Copied");
            return;
        }
        auto* clipboard = QApplication::clipboard();
        clipboard->setMimeData(urls());
        copied = clipboard->ownsClipboard();
        showDetail(copied ? "Copied" : "Clipboard unavailable");
    }
    void launch(const QString& action) {
        if (delivery.launch(action, file))
            finish();
        else
            showDetail("Could not open file");
    }
    void buttons(Page which) {
        page = which;
        for (auto* child : findChildren<Tap*>()) {
            child->hide();
            child->deleteLater();
        }
        int x = width() - 6;
        const int step = width() < 445 ? 34 : 41;
        auto add = [&](QString name, QString glyph, std::function<void()> use,
                       Tap::Kind type = Tap::Plain) {
            const bool confirm = which == Confirm;
            const int w = confirm ? qBound(2 * step, (width() - inset - 122) / 2, 108) : step;
            if (confirm && textWidth(name, 15, bold) + 39 > w)
                glyph.clear();
            auto* b = Tap::action(this, confirm ? name : "", glyph, type, confirm ? 15 : 16);
            b->setToolTip(name);
            b->setAccessibleName(name);
            x -= w;
            b->setGeometry(x, 22, w, 40);
            connect(b, &Tap::clicked, this, use);
            b->show();
        };
        if (which == Actions) {
            add("More", "more", [this] { buttons(More); });
            add("Copy file", "copy", [this] { copy(); });
            if (delivery.hasEditor())
                add("Trim", "trim", [this] { launch("edit"); });
            add("Play", "play", [this] { launch("open"); });
        } else if (which == More) {
            add("Dismiss", "close", [this] { finish(); });
            add("Move to Trash", "trash", [this] { buttons(Confirm); }, Tap::Danger);
            add("Show in folder", "folder", [this] { launch("reveal"); });
            add("Back", "left", [this] { buttons(Actions); });
        } else {
            // Keep covers the previous trash target, so a double click cannot confirm deletion.
            add("Keep", "check", [this] { buttons(Actions); });
            add(
                "Trash", "trash",
                [this] {
                    if (QFile::moveToTrash(file))
                        finish();
                    else {
                        buttons(Actions);
                        showDetail("Could not move to Trash");
                    }
                },
                Tap::Danger);
        }
        start = x;
        dismiss.start();
        update();
    }
    void inspect() {
        connect(&preview, &QProcess::finished, this, [this] {
            cover.loadFromData(preview.readAllStandardOutput(), "PNG");
            update();
        });
        preview.start("ffmpeg", {"-nostdin", "-loglevel", "error", "-i", file, "-frames:v", "1", "-vf",
                                 "scale=200:124:force_original_aspect_ratio=decrease", "-c:v", "png",
                                 "-f", "image2pipe", "pipe:1"});
        connect(&probe, &QProcess::finished, this, [this] {
            const qint64 ms = qRound64(1000 * probe.readAllStandardOutput().trimmed().toDouble());
            if (ms > 0 && !copied)
                detail = timeText(ms) + "   ·   " + sizeText(QFileInfo(file).size());
            update();
        });
        probe.start("ffprobe",
                    {"-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", file});
    }

  public:
    Result(QString path, QString alert, bool replay, const Options& settings)
        : Surface("solar-saved", Pointer), file(path), warning(alert), delivery(this, settings) {
        auto* target = QGuiApplication::screenAt(QCursor::pos());
        if (!target)
            target = QGuiApplication::primaryScreen();
        const auto area = target->availableGeometry();
        const int w = qMin(530, area.width() - 36);
        const int h = 84 + (warning.isEmpty() ? 0 : 56);
        inset = w >= 440 ? 116 : 16;
        place(target, {area.right() - w - 17, area.bottom() - h - 17, w, h});
        accept(rect());
        setCursor(Qt::PointingHandCursor);
        setToolTip(warning.isEmpty() ? file : warning);
        dismiss.setInterval(cardStay);
        connect(&dismiss, &QTimer::timeout, this, [this] {
            if (!underMouse() && !dragging)
                finish();
        });
        connect(qApp->clipboard(), &QClipboard::dataChanged, this, [this] {
            if (!isVisible() && copied && !qApp->clipboard()->ownsClipboard())
                qApp->quit();
        });
        detail = replay ? "Replay saved" : "Recording saved";
        buttons(Actions);
        inspect();
        replacePrevious();
        show();
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        if (cleared()) {
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.fillRect(rect(), Qt::transparent);
            return;
        }
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        drawBox(p, rect(), panel, translucent() ? 11 : 0);
        if (inset > 20) {
            const QRect slot(12, 12, 91, 60);
            if (cover.isNull())
                drawIcon(p, "audio", slot.center(), 28, blue);
            else {
                QRect box(QPoint(), cover.size().scaled(slot.size(), Qt::KeepAspectRatio));
                box.moveCenter(slot.center());
                p.drawImage(box, cover);
            }
        }
        const auto fileName = QFileInfo(file).fileName();
        const auto name = page == Confirm ? QString("Move to Trash?") : fileName;
        drawText(p, {double(inset), 29}, fitted(name, 15, firm, start - inset - 5, Qt::ElideMiddle), 15,
                 ink, firm);
        drawText(p, {double(inset), 55},
                 fitted(page == Confirm ? fileName : detail, 14, thin, start - inset - 5, Qt::ElideMiddle),
                 14, muted);
        if (!warning.isEmpty()) {
            p.setPen(amber);
            p.setFont(textFont(14, thin));
            p.drawText(QRect(14, 80, width() - 28, height() - 85), Qt::TextWordWrap, warning);
        }
    }
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton)
            pressed = e->position().toPoint();
        if (e->button() == Qt::RightButton)
            finish();
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (dragging || !(e->buttons() & Qt::LeftButton) || page == Confirm ||
            (e->position().toPoint() - pressed).manhattanLength() < qApp->startDragDistance())
            return;
        dragging = true;
        QDrag drag(this);
        drag.setMimeData(urls());
        if (!cover.isNull())
            drag.setPixmap(QPixmap::fromImage(cover));
        drag.exec(Qt::CopyAction);
        dragging = false;
        pressed = {-100, -100};
        dismiss.start();
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton && page != Confirm &&
            (e->position().toPoint() - pressed).manhattanLength() < qApp->startDragDistance())
            launch("open");
    }
};
} // namespace

void dismissSavedCard(QObject* owner, std::function<void()> ready) {
    const auto& name = cardSocket();
    if (!QFileInfo::exists(name))
        return ready();
    auto* client = new QLocalSocket(owner);
    QObject::connect(client, &QObject::destroyed, owner, std::move(ready));
    QObject::connect(client, &QLocalSocket::disconnected, client, &QObject::deleteLater);
    QObject::connect(client, &QLocalSocket::errorOccurred, client, &QObject::deleteLater);
    QTimer::singleShot(200, client, &QObject::deleteLater);
    client->connectToServer(name);
}

int savedCard(const QString& path, const QString& warning, bool replay, bool recalled,
              const Options& options) {
    if (!recalled && lastRecording() != path)
        recall("last", {{"file", path}, {"bytes", QFileInfo(path).size()}});
    if (!recalled && (!options.notify || qgetenv("SOLAR_NOTIFY") == "0"))
        return 0;
    std::unique_ptr<Result> card;
    std::function<void()> show;
    if (Surface::placeable())
        show = [&] { card = std::make_unique<Result>(path, warning, replay, options); };
    Delivery delivery(qApp, options);
    if ((recalled && show) || !options.notify || !delivery.recorded(path, warning, replay, show)) {
        if (!show)
            return 0;
        show();
    }
    return QApplication::exec();
}
} // namespace shutter
