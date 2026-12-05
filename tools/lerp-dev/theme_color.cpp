#include "theme_internal.h"

#include <QRegularExpression>
#include <QtGlobal>

#include <cmath>

namespace theme_detail {

bool validHex(const QString &value)
{
    static const QRegularExpression hex(QStringLiteral("^#(?:[0-9a-fA-F]{3}|[0-9a-fA-F]{6})$"));
    return hex.match(value).hasMatch();
}

QString normalizeHex(const QJsonValue &value, const QString &key, const QString &where)
{
    if (!value.isString())
        fail(QStringLiteral("%1: '%2' must be a hex colour string").arg(where, key));
    QString raw = value.toString().trimmed().toLower();
    if (!validHex(raw))
        fail(QStringLiteral("%1: '%2' is not a valid #rgb/#rrggbb colour: '%3'")
                 .arg(where, key, value.toString()));
    if (raw.size() == 4) {
        raw = QLatin1Char('#') + QString(raw.at(1)) + raw.at(1) + raw.at(2) + raw.at(2)
            + raw.at(3) + raw.at(3);
    }
    return raw;
}

Rgb hexToRgb(const QString &value)
{
    QString text = value;
    if (text.size() == 4) {
        text = QLatin1Char('#') + QString(text.at(1)) + text.at(1) + text.at(2) + text.at(2)
            + text.at(3) + text.at(3);
    }
    Rgb rgb;
    rgb.r = text.mid(1, 2).toInt(nullptr, 16);
    rgb.g = text.mid(3, 2).toInt(nullptr, 16);
    rgb.b = text.mid(5, 2).toInt(nullptr, 16);
    return rgb;
}

QString rgbToHex(const Rgb &rgb)
{
    const auto channel = [](double value) {
        return qBound(0, int(std::nearbyint(value)), 255);
    };
    return QStringLiteral("#%1%2%3")
        .arg(channel(rgb.r), 2, 16, QLatin1Char('0'))
        .arg(channel(rgb.g), 2, 16, QLatin1Char('0'))
        .arg(channel(rgb.b), 2, 16, QLatin1Char('0'));
}

QString mix(const QString &a, const QString &b, double t)
{
    const Rgb left = hexToRgb(a);
    const Rgb right = hexToRgb(b);
    t = qBound(0.0, t, 1.0);
    return rgbToHex({left.r + (right.r - left.r) * t,
                     left.g + (right.g - left.g) * t,
                     left.b + (right.b - left.b) * t});
}

double relativeLuminance(const QString &value)
{
    const auto channel = [](double part) {
        const double c = part / 255.0;
        return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
    };
    const Rgb rgb = hexToRgb(value);
    return 0.2126 * channel(rgb.r) + 0.7152 * channel(rgb.g) + 0.0722 * channel(rgb.b);
}

double contrastRatio(const QString &a, const QString &b)
{
    const double la = relativeLuminance(a);
    const double lb = relativeLuminance(b);
    const double light = qMax(la, lb);
    const double dark = qMin(la, lb);
    return (light + 0.05) / (dark + 0.05);
}

QString readableOn(const QString &background)
{
    return contrastRatio(QStringLiteral("#ffffff"), background)
            >= contrastRatio(QStringLiteral("#000000"), background)
        ? QStringLiteral("#ffffff") : QStringLiteral("#000000");
}

Hls rgbToHls(const Rgb &rgb)
{
    const double r = rgb.r / 255.0, g = rgb.g / 255.0, b = rgb.b / 255.0;
    const double max = qMax(r, qMax(g, b));
    const double min = qMin(r, qMin(g, b));
    const double light = (max + min) / 2.0;
    double hue = 0.0, saturation = 0.0;
    if (max != min) {
        const double delta = max - min;
        saturation = light > 0.5 ? delta / (2.0 - max - min) : delta / (max + min);
        if (max == r)
            hue = (g - b) / delta + (g < b ? 6.0 : 0.0);
        else if (max == g)
            hue = (b - r) / delta + 2.0;
        else
            hue = (r - g) / delta + 4.0;
        hue /= 6.0;
    }
    return {hue, light, saturation};
}

Rgb hlsToRgb(const Hls &hls)
{
    if (hls.s == 0.0) {
        const double value = hls.l * 255.0;
        return {value, value, value};
    }
    const double m2 = hls.l <= 0.5 ? hls.l * (1.0 + hls.s)
                                   : hls.l + hls.s - hls.l * hls.s;
    const double m1 = 2.0 * hls.l - m2;
    const auto hueToRgb = [&](double hue) {
        hue = hue < 0 ? hue + 1 : (hue > 1 ? hue - 1 : hue);
        if (hue < 1.0 / 6.0)
            return m1 + (m2 - m1) * hue * 6.0;
        if (hue < 0.5)
            return m2;
        if (hue < 2.0 / 3.0)
            return m1 + (m2 - m1) * (2.0 / 3.0 - hue) * 6.0;
        return m1;
    };
    return {hueToRgb(hls.h + 1.0 / 3.0) * 255.0,
            hueToRgb(hls.h) * 255.0,
            hueToRgb(hls.h - 1.0 / 3.0) * 255.0};
}

QString ensureContrast(const QString &foreground, const QString &background, double minimum)
{
    if (contrastRatio(foreground, background) >= minimum)
        return foreground;
    const Hls hls = rgbToHls(hexToRgb(foreground));
    const int direction = relativeLuminance(background) < 0.5 ? 1 : -1;
    for (int attempt = 1; attempt <= 50; ++attempt) {
        for (int sign : {direction, -direction}) {
            const double lightness = qBound(0.03, hls.l + sign * 0.02 * attempt, 0.97);
            const Rgb rgb = hlsToRgb({hls.h, lightness, hls.s});
            const QString candidate = rgbToHex(rgb);
            if (contrastRatio(candidate, background) >= minimum)
                return candidate;
        }
    }
    return {};
}

QString adjustedAccent(const QString &accent, const QString &background, const QString &fallback)
{
    for (double minimum : {4.5, 3.0}) {
        const QString result = ensureContrast(accent, background, minimum);
        if (!result.isEmpty())
            return result;
    }
    if (!fallback.isEmpty()) {
        for (double minimum : {4.5, 3.0}) {
            const QString result = ensureContrast(fallback, background, minimum);
            if (!result.isEmpty())
                return result;
        }
        return fallback;
    }
    return relativeLuminance(background) < 0.5 ? QStringLiteral("#0a84ff")
                                               : QStringLiteral("#1a73e8");
}

QString hueColor(double hue, double saturation, double lightness, const QString &background)
{
    const QString base = rgbToHex(hlsToRgb({hue, lightness, saturation}));
    const QString checked = ensureContrast(base, background, 3.0);
    return checked.isEmpty() ? base : checked;
}

} // namespace theme_detail
