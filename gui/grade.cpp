#include "grade.h"
#include <QColorSpace>
#include <QThreadPool>
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

const QStringList Grade::dials{"exposure",   "contrast", "highlights", "shadows",  "vignette",
                               "saturation", "warmth",   "tint",       "sharpness"};
const QStringList Grade::filters{"vivid", "warm", "cool", "soft", "fade", "mono", "noir"};

namespace {
constexpr float red = .2126f, green = .7152f, blue = .0722f;

float curve(float value, float contrast) {
    value = std::clamp(value, 0.f, 1.f);
    const float bent = contrast > 0 ? value * value * (3 - 2 * value) : .5f + (value - .5f) * .45f;
    return value + (bent - value) * std::abs(contrast);
}

QMatrix4x4 colors(float saturation, QVector3D gain = {1, 1, 1}, float scale = 1, float lift = 0) {
    const float rest = 1 - saturation;
    const float weights[]{red * rest, green * rest, blue * rest};
    QMatrix4x4 matrix;
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column)
            matrix(row, column) = (weights[column] + (row == column ? saturation : 0)) * gain[row] * scale;
        matrix(row, 3) = lift;
    }
    return matrix;
}

struct Film {
    QMatrix4x4 matrix;
    float contrast = 0;
};
Film film(const QString& name) {
    if (name == "vivid")
        return {colors(1.38f), .3f};
    if (name == "warm")
        return {colors(1.08f, {1.09f, 1.01f, .84f}, 1, .01f), .08f};
    if (name == "cool")
        return {colors(.96f, {.9f, 1, 1.12f}, 1, .005f), .08f};
    if (name == "soft")
        return {colors(.94f, {1.01f, 1, .98f}, .95f, .05f), -.22f};
    if (name == "fade")
        return {colors(.7f, {1.02f, 1, .97f}, .8f, .13f), 0};
    if (name == "mono")
        return {colors(0), .08f};
    if (name == "noir")
        return {colors(0, {1, 1, 1}, 1.02f, -.04f), .85f};
    return {};
}

template <typename Channel>
void develop(const QImage& from, QImage& to, const Grade::Factors& f, int first, int last) {
    constexpr float top = std::numeric_limits<Channel>::max();
    const int width = from.width(), height = from.height();
    const float sharp = f.finish.x(), dark = f.finish.y(), press = f.finish.z(), mix = f.finish.w();
    const float diagonal = std::hypot(float(width), float(height));
    const auto* m = f.film.constData();
    const auto row = [&](int y) {
        return reinterpret_cast<const Channel*>(from.constScanLine(std::clamp(y, 0, height - 1)));
    };
    for (int y = first; y < last; ++y) {
        const Channel *above = row(y - 1), *here = row(y), *below = row(y + 1);
        auto* out = reinterpret_cast<Channel*>(to.bits() + qsizetype(y) * to.bytesPerLine());
        const float down = (2 * (y + .5f) - height) / diagonal;
        for (int x = 0; x < width; ++x) {
            const auto* pixel = here + 4 * x;
            const float alpha = pixel[3];
            if (alpha == 0) {
                std::fill_n(out + 4 * x, 4, Channel(0));
                continue;
            }
            float c[3]{pixel[0] / alpha, pixel[1] / alpha, pixel[2] / alpha};
            if (sharp > 0) {
                const int left = 4 * std::max(x - 1, 0), right = 4 * std::min(x + 1, width - 1);
                const auto around = [&](int i) {
                    return 2.f * (above[4 * x + i] + below[4 * x + i] + here[left + i] + here[right + i]) +
                           above[left + i] + above[right + i] + below[left + i] + below[right + i];
                };
                const float opaque = std::max(around(3), 1.f);
                for (int i = 0; i < 3; ++i)
                    c[i] = std::max(0.f, c[i] + (c[i] - around(i) / opaque) * sharp);
            }
            for (int i = 0; i < 3; ++i)
                c[i] *= f.light.x() * f.tone[i + 1];

            const float level = red * c[0] + green * c[1] + blue * c[2];
            const float light = std::clamp(level, 0.f, 1.f), shade = 1 - light;
            const float moved = light + f.light.w() * light * shade * shade * shade +
                                f.light.z() * shade * light * light * light;
            const float ratio = level > 0 ? moved / level : 1;
            for (float& value : c)
                value = curve(value * (f.light.z() != 0 || f.light.w() != 0 ? ratio : 1), f.light.y());

            const float grey = red * c[0] + green * c[1] + blue * c[2];
            for (float& value : c)
                value = std::clamp(grey + (value - grey) * f.tone.x(), 0.f, 1.f);

            const float across = (2 * (x + .5f) - width) / diagonal;
            const float edge = std::clamp((std::hypot(across, down) - .3f) / .7f, 0.f, 1.f);
            const float fall = 1 - dark * edge * edge * (3 - 2 * edge);
            float developed[3];
            for (int i = 0; i < 3; ++i) {
                const float filtered =
                    curve(m[i] * c[0] + m[4 + i] * c[1] + m[8 + i] * c[2] + m[12 + i], press);
                developed[i] = (c[i] + (filtered - c[i]) * mix) * fall;
            }
            for (int i = 0; i < 3; ++i)
                out[4 * x + i] = Channel(std::clamp(developed[i], 0.f, 1.f) * alpha + .5f);
            out[4 * x + 3] = Channel(std::min(alpha, top));
        }
    }
}
} // namespace

bool Grade::set(const QString& name, const QVariant& value) {
    if (name == "filter") {
        const auto wanted = value.toString();
        if (!wanted.isEmpty() && !filters.contains(wanted))
            return false;
        filter = wanted;
        return true;
    }
    if (name == "intensity") {
        intensity = std::clamp(value.toInt(), 0, 100);
        return true;
    }
    const auto dial = dials.indexOf(name);
    if (dial < 0)
        return false;
    values[dial] = std::clamp(value.toInt(), dial == Vignette || dial == Sharpness ? 0 : -100, 100);
    return true;
}

QVariantMap Grade::map() const {
    QVariantMap map{{"filter", filter}, {"intensity", intensity}};
    for (qsizetype i = 0; i < dials.size(); ++i)
        map[dials[i]] = values[i];
    return map;
}

Grade::Factors Grade::factors() const {
    const auto dial = [this](Dial which) { return values[which] / 100.f; };
    const auto reach = [](float value, float up, float down) { return value * (value > 0 ? up : down); };
    const float warmth = dial(Warmth) * .22f, tint = dial(Tint) * .16f;
    float gains[]{1 + warmth + tint / 2, 1 - tint, 1 - warmth + tint / 2};
    const float kept = red * gains[0] + green * gains[1] + blue * gains[2];
    for (float& gain : gains)
        gain /= kept;
    const auto look = film(filter);
    // Doubling the light is a factor of 2^(1/2.2) in encoded values.
    return {{std::exp2(dial(Exposure) * 1.6f / 2.2f), dial(Contrast), reach(dial(Highlights), .9f, 2),
             reach(dial(Shadows), 2, .9f)},
            {1 + reach(dial(Saturation), .9f, 1), gains[0], gains[1], gains[2]},
            {dial(Sharpness) * 1.6f, dial(Vignette) * .9f, look.contrast,
             filter.isEmpty() ? 0 : intensity / 100.f},
            look.matrix};
}

QVariantMap Grade::uniforms() const {
    const auto f = factors();
    return {{"light", f.light}, {"tone", f.tone}, {"finish", f.finish}, {"film", f.film}};
}

QImage Grade::apply(const QImage& picture) const {
    if (picture.isNull() || neutral())
        return picture;
    const bool deep = picture.depth() > 32;
    const auto source = picture.convertToFormat(deep ? QImage::Format_RGBA64_Premultiplied
                                                     : QImage::Format_RGBA8888_Premultiplied);
    QImage result(source.size(), source.format());
    if (result.isNull())
        return picture;
    result.setColorSpace(source.colorSpace());
    result.setDotsPerMeterX(source.dotsPerMeterX());
    result.setDotsPerMeterY(source.dotsPerMeterY());
    result.bits();
    const auto f = factors();
    {
        QThreadPool pool;
        const int rows = std::max(32, source.height() / (pool.maxThreadCount() * 4) + 1);
        for (int first = 0; first < source.height(); first += rows)
            pool.start([&, first] {
                const int last = std::min(source.height(), first + rows);
                deep ? develop<quint16>(source, result, f, first, last)
                     : develop<quint8>(source, result, f, first, last);
            });
    }
    return result.convertToFormat(deep ? QImage::Format_RGBA64_Premultiplied
                                  : picture.hasAlphaChannel() ? QImage::Format_ARGB32_Premultiplied
                                                              : QImage::Format_RGB32);
}

Grade Grade::suggest(const QImage& picture) {
    Grade grade;
    const auto small = picture.scaled(256, 256, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                           .convertToFormat(QImage::Format_ARGB32);
    std::vector<float> levels;
    double chroma = 0;
    for (int y = 0; y < small.height(); ++y) {
        const auto* line = reinterpret_cast<const QRgb*>(small.constScanLine(y));
        for (int x = 0; x < small.width(); ++x) {
            if (qAlpha(line[x]) < 128)
                continue;
            const int r = qRed(line[x]), g = qGreen(line[x]), b = qBlue(line[x]);
            levels.push_back((red * r + green * g + blue * b) / 255);
            chroma += (std::max({r, g, b}) - std::min({r, g, b})) / 255.;
        }
    }
    if (levels.empty())
        return grade;
    std::sort(levels.begin(), levels.end());
    const auto at = [&](double part) { return levels[size_t(part * (levels.size() - 1))]; };
    const float middle = std::max(.02f, at(.5)), low = at(.05), high = at(.95);
    const auto dial = [&](Dial which, float value, int least, int most) {
        grade.values[which] = std::clamp(qRound(value), least, most);
    };
    dial(Exposure, std::log2(.46f / middle) * 2.2f / 1.6f * 45, -30, 40);
    dial(Contrast, (.72f - (high - low)) * 90, 0, 40);
    dial(Highlights, (.9f - high) * 220, -40, 0);
    dial(Shadows, (.16f - low) * 180, 0, 28);
    dial(Saturation, (.3f - float(chroma / levels.size())) * 80, 0, 22);
    return grade;
}
