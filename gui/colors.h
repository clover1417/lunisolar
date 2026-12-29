#pragma once

#include <QColor>
#include <QRegularExpression>
#include <QSettings>
#include <QStringList>
#include <algorithm>
#include <cmath>

namespace Colors {
struct Hue {
    QString name;
    QColor color;
};
inline const QList<Hue> hues{
    {"Red", "#ff5d62"},    {"Orange", "#ff9f45"}, {"Yellow", "#ffe776"}, {"Green", "#3fcf6e"},
    {"Mint", "#65dfb4"},   {"Teal", "#32c7bf"},   {"Sky", "#61c2ff"},    {"Blue", "#697eff"},
    {"Violet", "#a998ff"}, {"Pink", "#f092c1"},   {"Brown", "#b5835a"},  {"Gray", "#8d96a5"},
    {"White", "#ffffff"},  {"Black", "#181818"},
};
constexpr int perRow = 7;

// OKLab keeps the steps between shades even to the eye, whatever the hue.
struct Lab {
    double l = 0, a = 0, b = 0;
    double chroma() const {
        return std::hypot(a, b);
    }
};
inline Lab lab(const QColor& color) {
    const auto linear = [](double v) {
        return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4);
    };
    const double r = linear(color.redF()), g = linear(color.greenF()), b = linear(color.blueF());
    const double l = std::cbrt(.4122214708 * r + .5363325363 * g + .0514459929 * b);
    const double m = std::cbrt(.2119034982 * r + .6806995451 * g + .1073969566 * b);
    const double s = std::cbrt(.0883024619 * r + .2817188376 * g + .6299787005 * b);
    return {.2104542553 * l + .7936177850 * m - .0040720468 * s,
            1.9779984951 * l - 2.4285922050 * m + .4505937099 * s,
            .0259040371 * l + .7827717662 * m - .8086757660 * s};
}
inline QColor color(Lab c) {
    for (int step = 0;; ++step) {
        const double l = std::pow(c.l + .3963377774 * c.a + .2158037573 * c.b, 3);
        const double m = std::pow(c.l - .1055613458 * c.a - .0638541728 * c.b, 3);
        const double s = std::pow(c.l - .0894841775 * c.a - 1.2914855480 * c.b, 3);
        const double rgb[] = {4.0767416621 * l - 3.3077115913 * m + .2309699292 * s,
                              -1.2684380046 * l + 2.6097574011 * m - .3413193965 * s,
                              -.0041960863 * l - .7034186147 * m + 1.7076147010 * s};
        const auto [low, high] = std::minmax({rgb[0], rgb[1], rgb[2]});
        if ((low >= -.0005 && high <= 1.0005) || step == 48) {
            const auto channel = [](double v) {
                v = std::clamp(v, 0., 1.);
                return int(std::lround(
                    255 * (v <= .0031308 ? 12.92 * v : 1.055 * std::pow(v, 1 / 2.4) - .055)));
            };
            return QColor(channel(rgb[0]), channel(rgb[1]), channel(rgb[2]));
        }
        c.a *= .94;
        c.b *= .94;
    }
}
inline QColor opaque(QColor color) {
    color = color.toRgb();
    color.setAlpha(255);
    return color;
}

inline QList<QColor> shades(const QColor& base) {
    const auto mix = [](const Lab& from, const Lab& to, double t) {
        return color(
            {from.l + (to.l - from.l) * t, from.a + (to.a - from.a) * t, from.b + (to.b - from.b) * t});
    };
    const Lab own = lab(base);
    if (own.chroma() < .03) {
        const Lab white = lab(hues[12].color), gray = lab(hues[11].color), black = lab(hues[13].color);
        return {hues[12].color, mix(white, gray, 1 / 3.), mix(white, gray, 2 / 3.),
                hues[11].color, mix(gray, black, 1 / 3.), mix(gray, black, 2 / 3.),
                hues[13].color};
    }
    const Lab light{.97, own.a * .16, own.b * .16}, dark{.27, own.a * .52, own.b * .52};
    return {mix(own, light, .84), mix(own, light, .58), mix(own, light, .3), opaque(base),
            mix(own, dark, .3),   mix(own, dark, .58),  mix(own, dark, .84)};
}
inline QColor family(const QColor& color) {
    const QColor plain = opaque(color);
    for (const Hue& hue : hues)
        if (shades(hue.color).contains(plain))
            return lab(hue.color).chroma() < .03 ? plain : hue.color;
    return plain;
}
inline QString name(const QColor& color) {
    const Lab own = lab(color);
    if (own.chroma() < .03)
        return own.l > .98   ? "White"
               : own.l > .75 ? "Light gray"
               : own.l > .55 ? "Gray"
               : own.l > .25 ? "Dark gray"
                             : "Black";
    double best = 1e9;
    QString found;
    for (const Hue& hue : hues) {
        if (lab(hue.color).chroma() < .03)
            continue;
        const auto row = shades(hue.color);
        for (int i = 0; i < row.size(); ++i) {
            const Lab other = lab(row[i]);
            const double away = std::hypot(own.l - other.l, own.a - other.a, own.b - other.b);
            if (away >= best)
                continue;
            best = away;
            found = i == 3 ? hue.name : (i < 3 ? "Light " : "Dark ") + hue.name.toLower();
        }
    }
    return found;
}

inline QString text(const QColor& color) {
    return color.name(color.alpha() == 255 ? QColor::HexRgb : QColor::HexArgb).toUpper();
}
inline QColor parse(const QString& written) {
    QString s = written.trimmed().toLower();
    while (s.endsWith(';') || s.endsWith(','))
        s.chop(1);
    static const QRegularExpression hex("^(?:#|0x)?((?:[0-9a-f]{3,4}){1,2})$");
    if (const auto found = hex.match(s); found.hasMatch()) {
        QString digits = found.captured(1);
        if (digits.size() < 6) {
            QString twice;
            for (QChar c : digits)
                twice += QString(2, c);
            digits = twice;
        }
        return QColor('#' + digits);
    }
    static const QRegularExpression call("^(rgb|hsl)a?\\(([^()]*)\\)$"), gap("[\\s,/]+");
    if (const auto found = call.match(s); found.hasMatch()) {
        const auto parts = found.captured(2).split(gap, Qt::SkipEmptyParts);
        if (parts.size() < 3 || parts.size() > 4)
            return {};
        double values[4] = {0, 0, 0, 1};
        const bool rgb = found.captured(1) == "rgb";
        for (int i = 0; i < parts.size(); ++i) {
            QString part = parts[i];
            const bool percent = part.endsWith('%');
            if (percent)
                part.chop(1);
            else if (part.endsWith("deg"))
                part.chop(3);
            bool good = false;
            const double v = part.toDouble(&good);
            if (!good || !std::isfinite(v))
                return {};
            values[i] = percent ? v / 100 : i == 3 ? v : rgb ? v / 255 : i == 0 ? v / 360 : v / 100;
        }
        if (!rgb)
            values[0] -= std::floor(values[0]);
        const auto fit = [&values](int i) { return float(std::clamp(values[i], 0., 1.)); };
        const QColor color = rgb ? QColor::fromRgbF(fit(0), fit(1), fit(2), fit(3))
                                 : QColor::fromHslF(fit(0), fit(1), fit(2), fit(3));
        return QColor::fromRgba(color.rgba());
    }
    static const QStringList named = QColor::colorNames();
    s.remove(' ');
    return named.contains(s) && s != "transparent" ? QColor(s) : QColor();
}

class Recent {
    QSettings settings{QSettings::IniFormat, QSettings::UserScope, "lunar-solar", "brushes"};

  public:
    QList<QColor> list() const {
        QList<QColor> colors;
        for (const auto& name : settings.value("recent").toStringList())
            if (const QColor color(name); color.isValid() && colors.size() < perRow)
                colors << color;
        return colors;
    }
    void add(const QColor& color) {
        if (!color.isValid())
            return;
        settings.sync();
        QStringList names{color.name(QColor::HexArgb)};
        for (const auto& old : list())
            if (old.rgba() != color.rgba() && names.size() < perRow)
                names << old.name(QColor::HexArgb);
        settings.setValue("recent", names);
    }
};
} // namespace Colors
