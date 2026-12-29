#pragma once
#include <QImage>
#include <QMatrix4x4>
#include <QStringList>
#include <QVariantMap>
#include <QVector4D>
#include <array>

// Light, color, detail and filter settings of a picture. photo.frag draws the same formula on screen,
// so change both together.
struct Grade {
    enum Dial { Exposure, Contrast, Highlights, Shadows, Vignette, Saturation, Warmth, Tint, Sharpness };
    static const QStringList dials, filters;

    std::array<int, 9> values{}; // -100 to 100. Vignette and sharpness start at 0.
    QString filter;
    int intensity = 100;

    bool operator==(const Grade&) const = default;
    bool neutral() const {
        return *this == Grade{} || (values == Grade{}.values && (filter.isEmpty() || !intensity));
    }
    bool set(const QString& name, const QVariant& value);
    QVariantMap map() const;

    struct Factors {
        QVector4D light, tone, finish;
        QMatrix4x4 film;
    };
    Factors factors() const;
    QVariantMap uniforms() const;
    QImage apply(const QImage& picture) const;
    static Grade suggest(const QImage& picture);
};
