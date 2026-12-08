#include "tone.h"

#include "io.h"

#include <QFile>
#include <QTextStream>

#include <algorithm>
#include <cmath>

namespace {

constexpr int kMaxImageDim = 32768;

bool isPpmSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

struct Image {
    int width = 0;
    int height = 0;
    QByteArray rgb;
};

bool readPpm(const QString &path, Image *image, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("cannot read %1").arg(path);
        return false;
    }
    const QByteArray data = file.readAll();
    if (!data.startsWith("P6")) {
        *error = QStringLiteral("the capture is not a PPM image");
        return false;
    }
    qsizetype position = 2;
    QList<int> tokens;
    while (tokens.size() < 3) {
        while (position < data.size() && isPpmSpace(data.at(position)))
            ++position;
        if (position < data.size() && data.at(position) == '#') {
            while (position < data.size() && data.at(position) != '\r'
                   && data.at(position) != '\n')
                ++position;
            continue;
        }
        const qsizetype start = position;
        while (position < data.size() && !isPpmSpace(data.at(position)))
            ++position;
        bool ok = false;
        const int value = data.mid(start, position - start).toInt(&ok);
        if (!ok) {
            *error = QStringLiteral("invalid PPM header");
            return false;
        }
        tokens << value;
    }
    if (position >= data.size() || !isPpmSpace(data.at(position))) {
        *error = QStringLiteral("invalid PPM header");
        return false;
    }
    ++position;
    image->width = tokens.at(0);
    image->height = tokens.at(1);
    const int maxval = tokens.at(2);
    image->rgb = data.mid(position);
    if (image->width <= 0 || image->height <= 0 || image->width > kMaxImageDim
        || image->height > kMaxImageDim || maxval <= 0 || maxval > 255) {
        *error = QStringLiteral("the capture is not a valid 8-bit PPM image");
        return false;
    }
    const qint64 requiredBytes = qint64(image->width) * qint64(image->height) * 3;
    if (requiredBytes <= 0 || qint64(image->rgb.size()) < requiredBytes) {
        *error = QStringLiteral("truncated PPM pixel data");
        return false;
    }
    return true;
}

double luminance(int r, int g, int b)
{
    return (0.299 * r + 0.587 * g + 0.114 * b) / 255.0;
}

void regionStats(const Image &image, int x0, int y0, int x1, int y1, double *mean,
                 double *spread)
{
    const int cx0 = std::clamp(x0, 0, image.width);
    const int cy0 = std::clamp(y0, 0, image.height);
    const int cx1 = std::clamp(x1, cx0, image.width);
    const int cy1 = std::clamp(y1, cy0, image.height);
    double total = 0.0, totalSquared = 0.0;
    qint64 count = 0;
    const qsizetype rgbSize = image.rgb.size();
    for (int y = cy0; y < cy1; ++y) {
        const qint64 row = (qint64(y) * qint64(image.width) + qint64(cx0)) * 3;
        for (int x = cx0; x < cx1; ++x) {
            const qint64 index = row + qint64(x - cx0) * 3;
            if (index < 0 || index + 2 >= qint64(rgbSize))
                break;
            const qsizetype idx = qsizetype(index);
            const double value = luminance(static_cast<unsigned char>(image.rgb.at(idx)),
                                           static_cast<unsigned char>(image.rgb.at(idx + 1)),
                                           static_cast<unsigned char>(image.rgb.at(idx + 2)));
            total += value;
            totalSquared += value * value;
            ++count;
        }
    }
    if (count == 0) {
        *mean = 0.0;
        *spread = 0.0;
        return;
    }
    *mean = total / double(count);
    const double variance = qMax(0.0, totalSquared / double(count) - (*mean) * (*mean));
    *spread = std::sqrt(variance);
}

} // namespace

int toneMain(const QStringList &arguments)
{
    const int n = arguments.size();
    if (n != 5 && n != 9) {
        err() << "usage: lerp-dev tone IMAGE X Y W H [IX IY IW IH]\n";
        return 2;
    }
    const QString path = arguments.at(0);
    const double x = arguments.at(1).toDouble();
    const double y = arguments.at(2).toDouble();
    const double width = arguments.at(3).toDouble();
    const double height = arguments.at(4).toDouble();
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(width) || !std::isfinite(height)) {
        err() << "tone: invalid non-finite coordinates\n";
        return 2;
    }
    QList<double> inner;
    if (n == 9) {
        for (int i = 5; i < 9; ++i) {
            const double v = arguments.at(i).toDouble();
            if (!std::isfinite(v)) {
                err() << "tone: invalid non-finite inner coordinates\n";
                return 2;
            }
            inner << v;
        }
    }
    Image image;
    QString error;
    if (!readPpm(path, &image, &error)) {
        err() << "tone: " << error << '\n';
        return 1;
    }
    double mean = 0.0, spread = 0.0;
    regionStats(image, 0, 0, image.width, image.height, &mean, &spread);
    if (inner.size() == 4 && inner.at(2) > 0 && inner.at(3) > 0) {
        const double rx = image.width / (width == 0 ? 1.0 : width);
        const double ry = image.height / (height == 0 ? 1.0 : height);
        const double dx0 = std::clamp((inner.at(0) - x) * rx, 0.0, double(image.width));
        const double dy0 = std::clamp((inner.at(1) - y) * ry, 0.0, double(image.height));
        const double dx1 = std::clamp((inner.at(0) - x + inner.at(2)) * rx, dx0, double(image.width));
        const double dy1 = std::clamp((inner.at(1) - y + inner.at(3)) * ry, dy0, double(image.height));
        const int cx = int(dx0);
        const int cy = int(dy0);
        const int cw = qMax(0, int(dx1) - cx);
        const int ch = qMax(0, int(dy1) - cy);
        if (cw > 0 && ch > 0) {
            double insideMean = 0.0, insideSpread = 0.0;
            regionStats(image, cx, cy, cx + cw, cy + ch, &insideMean, &insideSpread);
            const double total = double(image.width) * image.height;
            const double inside = double(cw) * ch;
            if (total - inside >= total * 0.08 && total > inside)
                mean = (mean * total - insideMean * inside) / (total - inside);
        }
    }
    out() << QString::number(mean, 'f', 6) << ' ' << QString::number(spread, 'f', 6) << '\n';
    return 0;
}
