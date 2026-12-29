#pragma once
#include <QDesktopServices>
#include <QImage>
#include <QLibrary>
#include <QLocale>
#include <QPolygonF>
#include <QUrl>
#if __has_include(<zbar.h>)
#include <zbar.h>
#endif

namespace Insight {
inline QUrl translation(const QString& text) {
    if (text.trimmed().isEmpty() || text.size() > 5000)
        return {};
    const auto lang = QLocale::system().name().section('_', 0, 0);
    return QUrl::fromEncoded("https://translate.google.com/?sl=auto&tl=" +
                                 (lang == "C" ? QByteArray("en") : lang.toLatin1()) +
                                 "&text=" + QUrl::toPercentEncoding(text) + "&op=translate",
                             QUrl::StrictMode);
}
inline QUrl web(const QString& value) {
    const QUrl u(value, QUrl::StrictMode);
    if (!u.isValid() || !u.userInfo().isEmpty() || u.host().isEmpty() ||
        (u.scheme() != "https" && u.scheme() != "http"))
        return {};
    return u;
}
inline QUrl lookup(const QString& text) {
    if (text.trimmed().isEmpty())
        return {};
    return QUrl::fromEncoded("https://www.google.com/search?q=" + QUrl::toPercentEncoding(text),
                             QUrl::StrictMode);
}
struct Code {
    QString text;
    QPolygonF shape;
};
inline QList<Code> codes(QImage img) {
#if __has_include(<zbar.h>)
    if (img.isNull())
        return {};
    static QLibrary lib("zbar", 0);
#define API(name)                                                                                      \
    static auto name = reinterpret_cast<decltype(&zbar::name)>(lib.resolve(#name));                    \
    if (!name)                                                                                         \
        return {}
    API(zbar_image_create);
    API(zbar_image_destroy);
    API(zbar_image_scanner_create);
    API(zbar_image_scanner_destroy);
    API(zbar_image_scanner_set_config);
    API(zbar_image_set_format);
    API(zbar_image_set_size);
    API(zbar_image_set_data);
    API(zbar_scan_image);
    API(zbar_image_first_symbol);
    API(zbar_symbol_next);
    API(zbar_symbol_get_data);
    API(zbar_symbol_get_data_length);
    API(zbar_symbol_get_loc_size);
    API(zbar_symbol_get_loc_x);
    API(zbar_symbol_get_loc_y);
#undef API
    const qreal width = img.width();
    if (img.width() > 2400 || img.height() > 2400)
        img = img.scaled(2400, 2400, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    img = img.convertToFormat(QImage::Format_Grayscale8);
    if (img.isNull())
        return {};
    auto* s = zbar_image_scanner_create();
    auto* im = zbar_image_create();
    QList<Code> result;
    if (s && im) {
        zbar_image_scanner_set_config(s, zbar::ZBAR_NONE, zbar::ZBAR_CFG_ENABLE, 0);
        zbar_image_scanner_set_config(s, zbar::ZBAR_QRCODE, zbar::ZBAR_CFG_ENABLE, 1);
        zbar_image_set_format(im, zbar_fourcc('Y', '8', '0', '0'));
        zbar_image_set_size(im, img.bytesPerLine(), img.height());
        zbar_image_set_data(im, img.constBits(), img.sizeInBytes(), nullptr);
        if (zbar_scan_image(s, im) > 0)
            for (auto* it = zbar_image_first_symbol(im); it; it = zbar_symbol_next(it)) {
                Code code{QString::fromUtf8(zbar_symbol_get_data(it), zbar_symbol_get_data_length(it)),
                          {}};
                const int corners = zbar_symbol_get_loc_size(it);
                for (int n = 0; n < corners; n++)
                    code.shape << QPointF(zbar_symbol_get_loc_x(it, n), zbar_symbol_get_loc_y(it, n)) *
                                      (width / img.width());
                if (!code.shape.isEmpty())
                    code.shape << code.shape.first();
                result.append(code);
            }
    }
    if (im)
        zbar_image_destroy(im);
    if (s)
        zbar_image_scanner_destroy(s);
    return result;
#else
    Q_UNUSED(img);
    return {};
#endif
}
inline QUrl scan(const QImage& image) {
    for (const Code& code : codes(image))
        if (const QUrl url = web(code.text); !url.isEmpty())
            return url;
    return {};
}
} // namespace Insight
