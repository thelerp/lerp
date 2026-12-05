#include "theme_internal.h"

#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QStandardPaths>
#include <QtGlobal>

#include <algorithm>

namespace theme_detail {

QList<WeightedColor> ffmpegWeighted(const QString &path)
{
    const QString ffmpeg = qEnvironmentVariable("LERP_THEME_FFMPEG", QStringLiteral("ffmpeg"));
    const QString executable = QStandardPaths::findExecutable(ffmpeg);
    if (executable.isEmpty())
        return {};
    constexpr int size = 64;
    QProcess process;
    process.start(executable, {QStringLiteral("-v"), QStringLiteral("error"),
                               QStringLiteral("-nostdin"), QStringLiteral("-y"),
                               QStringLiteral("-i"), path, QStringLiteral("-frames:v"),
                               QStringLiteral("1"), QStringLiteral("-vf"),
                               QStringLiteral("scale=64:64:flags=area"),
                               QStringLiteral("-f"), QStringLiteral("rawvideo"),
                               QStringLiteral("-pix_fmt"), QStringLiteral("rgb24"),
                               QStringLiteral("-")});
    if (!process.waitForFinished(25000)) {
        process.kill();
        return {};
    }
    const QByteArray data = process.readAllStandardOutput();
    if (process.exitCode() != 0 || data.size() < size * size * 3)
        return {};
    QHash<QString, WeightedColor> counts;
    for (int offset = 0; offset + 2 < size * size * 3; offset += 3) {
        const auto quantize = [&](int at) {
            const int value = static_cast<unsigned char>(data.at(at));
            return qMin(255, (value >> 5) * 32 + 16);
        };
        const Rgb rgb{double(quantize(offset)), double(quantize(offset + 1)),
                      double(quantize(offset + 2))};
        const QString key = rgbToHex(rgb);
        counts[key].count++;
        counts[key].rgb = rgb;
    }
    QList<WeightedColor> result = counts.values();
    std::sort(result.begin(), result.end(), [](const WeightedColor &a, const WeightedColor &b) {
        if (a.count != b.count)
            return a.count > b.count;
        if (a.rgb.r != b.rgb.r) return a.rgb.r < b.rgb.r;
        if (a.rgb.g != b.rgb.g) return a.rgb.g < b.rgb.g;
        return a.rgb.b < b.rgb.b;
    });
    return result;
}

DerivedPalette derivePalette(const QList<WeightedColor> &raw, const QString &fallbackAccent)
{
    QList<WeightedColor> weighted;
    qint64 total = 0;
    for (const WeightedColor &item : raw) {
        if (item.count > 0) {
            weighted << item;
            total += item.count;
        }
    }
    if (weighted.isEmpty())
        fail(QStringLiteral("wallpaper has no usable colours"));
    if (total <= 0)
        total = 1;
    int dominantIndex = 0;
    double averageLuminance = 0.0;
    for (int i = 0; i < weighted.size(); ++i) {
        const WeightedColor &item = weighted.at(i);
        averageLuminance += item.count * relativeLuminance(rgbToHex(item.rgb));
        if (item.count > weighted.at(dominantIndex).count
            || (item.count == weighted.at(dominantIndex).count
                && (item.rgb.r > weighted.at(dominantIndex).rgb.r
                    || (item.rgb.r == weighted.at(dominantIndex).rgb.r
                        && (item.rgb.g > weighted.at(dominantIndex).rgb.g
                            || (item.rgb.g == weighted.at(dominantIndex).rgb.g
                                && item.rgb.b > weighted.at(dominantIndex).rgb.b))))))
            dominantIndex = i;
    }
    averageLuminance /= total;
    const bool dark = averageLuminance < 0.5;
    const Hls dominant = rgbToHls(weighted.at(dominantIndex).rgb);
    QString background;
    if (dark) {
        background = rgbToHex(hlsToRgb({dominant.h, qMin(0.12, qMax(0.035, dominant.l * 0.30)),
                                       qMin(dominant.s, 0.30)}));
    } else {
        background = rgbToHex(hlsToRgb({dominant.h, qMax(0.92, qMin(0.98, 0.90 + dominant.l * 0.06)),
                                       qMin(dominant.s, 0.18)}));
    }
    const QString surface = mix(background, dark ? QStringLiteral("#ffffff")
                                                 : QStringLiteral("#000000"), 0.075);
    const QString foreground = dark ? QStringLiteral("#f4f4f4") : QStringLiteral("#1b1b1b");
    const QString muted = mix(foreground, background, 0.55);

    QList<WeightedColor> sorted = weighted;
    std::sort(sorted.begin(), sorted.end(), [](const WeightedColor &a, const WeightedColor &b) {
        if (a.rgb.r != b.rgb.r) return a.rgb.r < b.rgb.r;
        if (a.rgb.g != b.rgb.g) return a.rgb.g < b.rgb.g;
        if (a.rgb.b != b.rgb.b) return a.rgb.b < b.rgb.b;
        return a.count > b.count;
    });
    bool haveAccent = false;
    Rgb accentCandidate{};
    double bestScore = -1.0;
    for (const WeightedColor &item : sorted) {
        const Hls hls = rgbToHls(item.rgb);
        if (hls.s < 0.22 || hls.l < 0.15 || hls.l > 0.92)
            continue;
        const double score = hls.s * 0.75 + (1.0 - qAbs(hls.l - 0.55)) * 0.15
            + qMin(double(item.count) / total, 0.10) * 0.10;
        if (score > bestScore) {
            bestScore = score;
            accentCandidate = item.rgb;
            haveAccent = true;
        }
    }
    if (!haveAccent) {
        accentCandidate = weighted.at(dominantIndex).rgb;
        const Hls hls = rgbToHls(accentCandidate);
        accentCandidate = hlsToRgb({hls.h, qMax(0.42, qMin(0.68, hls.l)),
                                    qMax(0.55, hls.s)});
    }
    const QString rawAccent = rgbToHex(accentCandidate);
    const QString accent = adjustedAccent(rawAccent, background, fallbackAccent);
    const Hls accentHls = rgbToHls(hexToRgb(accent));
    const double saturation = qMax(0.45, qMin(0.85, accentHls.s));
    const double lightness = qMax(0.38, qMin(0.72, accentHls.l));
    DerivedPalette result;
    result.dark = dark;
    result.accent = accent;
    result.colors.insert(QStringLiteral("accent"), accent);
    result.colors.insert(QStringLiteral("background"), background);
    result.colors.insert(QStringLiteral("surface"), surface);
    result.colors.insert(QStringLiteral("foreground"), foreground);
    result.colors.insert(QStringLiteral("muted"), muted);
    const QHash<QString, double> hues = {
        {QStringLiteral("red"), 0.0}, {QStringLiteral("green"), 1.0 / 3.0},
        {QStringLiteral("yellow"), 1.0 / 6.0}, {QStringLiteral("blue"), 0.60},
        {QStringLiteral("magenta"), 0.83}, {QStringLiteral("cyan"), 0.50},
    };
    for (auto it = hues.begin(); it != hues.end(); ++it)
        result.colors.insert(it.key(), hueColor(it.value(), saturation, lightness, background));
    return result;
}

DerivedPalette extractPalette(const QString &path, const QString &fallbackAccent)
{
    if (!QFileInfo::exists(path))
        fail(QStringLiteral("wallpaper not found: %1").arg(path));
    if (!QFileInfo(path).isFile())
        fail(QStringLiteral("wallpaper is not a regular file: %1").arg(path));
    const QList<WeightedColor> weighted = ffmpegWeighted(path);
    if (weighted.isEmpty())
        fail(QStringLiteral("could not extract colours from %1 (install ffmpeg)").arg(path));
    return derivePalette(weighted, fallbackAccent);
}

} // namespace theme_detail
