#pragma once
#include <QBuffer>
#include <QDesktopServices>
#include <QImage>
#include <QNetworkProxy>
#include <QPainter>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUuid>
#include <functional>

namespace Insight {
inline QByteArray lensForm(const QImage& source) {
    if (source.isNull())
        return {};
    const auto box = source.size().boundedTo(QSize(2000, 2000));
    const auto size = source.size().scaled(box, Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
    // Rasterize into a clean buffer to exclude location, camera and file metadata.
    QImage pixels(size, QImage::Format_RGB32);
    pixels.fill(Qt::white);
    {
        QPainter painter(&pixels);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(pixels.rect(), source);
    }
    QBuffer body;
    body.open(QIODevice::WriteOnly);
    if (!pixels.save(&body, "JPEG", 93))
        return {};
    // Lens expects the upload and the results navigation in the same browser session.
    return QByteArray(R"HTML(<!doctype html><meta charset=utf-8><title>Google Lens</title>
<form method="post" enctype="multipart/form-data" action="https://lens.google.com/v3/upload">
<input type="file" name="encoded_image" hidden>
<noscript>Enable JavaScript to search with Google Lens.</noscript>
</form>
<script>
const form = document.forms[0];
const data = new DataTransfer();
const bytes = Uint8Array.from(atob(")HTML") + body.data().toBase64() +
           R"HTML("), c => c.charCodeAt(0));
data.items.add(new File([bytes], "picture.jpg", {type:"image/jpeg"}));
form.elements.encoded_image.files = data.files;
const query = new URLSearchParams({ep:"cntpubb", hl:navigator.language, re:"df", s:"4",
    st:Date.now(), vpw:)HTML" + QByteArray::number(size.width()) +
           ", vph:" + QByteArray::number(size.height()) + R"HTML(});
form.action += "?" + query;
form.submit();
</script>)HTML";
}

// Serve one private navigation, without writing captured pixels to disk or the clipboard.
class Lens final : public QTcpServer {
    QByteArray body, host, path;
    std::function<void(QString)> done;

    void finish(QString error = {}) {
        auto notify = std::move(done);
        cancel();
        if (notify)
            notify(error);
    }
    void receive(QTcpSocket* socket) {
        if (!isListening() || !done)
            return socket->abort();
        const auto request = socket->peek(16384);
        const int end = request.indexOf("\r\n\r\n");
        if (end < 0) {
            if (request.size() >= 16384)
                socket->abort();
            return;
        }
        const auto lines = request.first(end).split('\n');
        bool local = false;
        for (const auto& line : lines)
            if (line.toLower().startsWith("host:"))
                local = line.mid(5).trimmed() == host;
        if (!local || lines.first().trimmed() != "GET " + path + " HTTP/1.1")
            return socket->abort();
        close();
        socket->readAll();
        connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
            finish(socket->bytesToWrite() ? "Browser connection closed." : QString());
        });
        socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
                      "Cache-Control: no-store\r\nConnection: close\r\n"
                      "Referrer-Policy: no-referrer\r\nX-Frame-Options: DENY\r\n"
                      "X-Content-Type-Options: nosniff\r\n"
                      "Content-Security-Policy: default-src 'none'; script-src 'unsafe-inline'; "
                      "form-action https://lens.google.com https://www.google.com; base-uri 'none'\r\n"
                      "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n");
        socket->write(body);
        socket->disconnectFromHost();
    }
    void open() {
        if (!done)
            return;
        if (body.isEmpty())
            return finish("Could not prepare the image.");
        setProxy(QNetworkProxy::NoProxy);
        if (!listen(QHostAddress::LocalHost))
            return finish("Could not start the browser handoff.");
        host = "127.0.0.1:" + QByteArray::number(serverPort());
        path = "/" + QUuid::createUuid().toByteArray(QUuid::Id128);
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (auto* socket = nextPendingConnection()) {
                socket->setReadBufferSize(16384);
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] { receive(socket); });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                if (socket->bytesAvailable())
                    receive(socket);
            }
        });
        QTimer::singleShot(15000, this, [this] { finish("Browser did not respond."); });
        if (!QDesktopServices::openUrl(QUrl::fromEncoded("http://" + host + path)))
            finish("Could not open the browser.");
    }

  public:
    Lens(QObject* owner, const QImage& image, std::function<void(QString)> callback)
        : QTcpServer(owner), body(lensForm(image)), done(std::move(callback)) {
        QTimer::singleShot(0, this, &Lens::open);
    }
    void cancel() {
        done = {};
        close();
        body.clear();
        deleteLater();
    }
};
} // namespace Insight
