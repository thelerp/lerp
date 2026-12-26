#include "ThemeIconCache.h"

#include "FileUtils.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHashFunctions>
#include <QIcon>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPixmap>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <memory>
#include <sys/stat.h>

namespace {

constexpr int kMetaVersion = 3;

struct DirId {
    dev_t dev = 0;
    ino_t ino = 0;

    bool operator==(const DirId &other) const
    {
        return dev == other.dev && ino == other.ino;
    }
};

size_t qHash(const DirId &id, size_t seed = 0) noexcept
{
    return qHashMulti(seed, static_cast<quint64>(id.dev), static_cast<quint64>(id.ino));
}

QString cleanName(const QString &name)
{
    // Keep names within a single path component so '/' and '..' cannot escape the cache.
    const QByteArray encoded = QUrl::toPercentEncoding(name);
    return QString::fromLatin1(encoded).replace(QLatin1Char('%'), QLatin1Char('_'));
}

QString stripVariant(const QString &name)
{
    const int at = name.indexOf(QLatin1Char('@'));
    return at > 0 ? name.left(at) : name;
}

QStringList inheritsOf(const QString &indexPath)
{
    QStringList out;
    const QString raw = FileUtils::readIniSection(
        indexPath, QStringLiteral("[Icon Theme]"), Qt::CaseInsensitive)
                            .value(QStringLiteral("inherits"));
    for (const QString &value : raw.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString v = value.trimmed();
        if (!v.isEmpty())
            out << v;
    }
    return out;
}

QStringList themeChain(const QString &theme)
{
    QStringList chain;
    QSet<QString> seen;
    QStringList todo{theme};
    while (!todo.isEmpty() && chain.size() < 16) {
        const QString current = todo.takeFirst();
        if (current.isEmpty() || seen.contains(current))
            continue;
        seen.insert(current);
        chain << current;
        for (const QString &root : ThemeIconCache::themeSearchPaths()) {
            const QString index = root + QLatin1Char('/') + current + QStringLiteral("/index.theme");
            if (QFileInfo::exists(index)) {
                todo << inheritsOf(index);
                break;
            }
        }
    }
    if (!seen.contains(QStringLiteral("hicolor")))
        chain << QStringLiteral("hicolor");
    return chain;
}

QString entryStem(const QString &theme, int px, const QString &name)
{
    return ThemeIconCache::themeDir(theme) + QLatin1Char('/') + QString::number(px) + QLatin1Char('/') + cleanName(name);
}

bool validSuffix(const QString &suffix)
{
    const QString s = suffix.toLower();
    return s == QLatin1String("png") || s == QLatin1String("svg") || s == QLatin1String("svgz") ||
           s == QLatin1String("xpm");
}

bool mtimeMatches(const QJsonObject &json, const QString &pathKey, const QString &mtimeKey)
{
    const QString path = json.value(pathKey).toString();
    if (path.isEmpty())
        return true;
    const QFileInfo info(path);
    return info.isFile() && info.lastModified().toMSecsSinceEpoch() == json.value(mtimeKey).toVariant().toLongLong();
}

QString stripThemeVariant(const QString &theme)
{
    QString base = theme;
    for (const QLatin1String suffix : {QLatin1String("-Clear-Dark"), QLatin1String("-Clear-Light"),
                                       QLatin1String("-clear-dark"), QLatin1String("-clear-light"),
                                       QLatin1String("-Dark"), QLatin1String("-dark"),
                                       QLatin1String("-Light"), QLatin1String("-light")}) {
        if (base.endsWith(suffix) && base.size() > suffix.size()) {
            base.chop(suffix.size());
            break;
        }
    }
    return base;
}

struct AlphaBounds {
    int minX = 0;
    int minY = 0;
    int maxX = -1;
    int maxY = -1;
    int visibleSpan = 0;

    bool valid() const { return maxX >= minX && maxY >= minY; }
    int span() const { return valid() ? std::max(maxX - minX + 1, maxY - minY + 1) : 0; }
};

AlphaBounds measureAlphaBounds(const QImage &image)
{
    AlphaBounds b;
    b.minX = image.width();
    b.minY = image.height();
    int visMinX = image.width(), visMinY = image.height();
    int visMaxX = -1, visMaxY = -1;
    for (int y = 0; y < image.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const int a = qAlpha(row[x]);
            if (a >= 24) {
                visMinX = std::min(visMinX, x);
                visMinY = std::min(visMinY, y);
                visMaxX = std::max(visMaxX, x);
                visMaxY = std::max(visMaxY, y);
                if (a >= 128) {
                    b.minX = std::min(b.minX, x);
                    b.minY = std::min(b.minY, y);
                    b.maxX = std::max(b.maxX, x);
                    b.maxY = std::max(b.maxY, y);
                }
            }
        }
    }
    if (visMaxX >= visMinX && visMaxY >= visMinY)
        b.visibleSpan = std::max(visMaxX - visMinX + 1, visMaxY - visMinY + 1);
    return b;
}

bool shouldNormalizeIcon(const QString &name, int px)
{
    if (px < 32 || name.endsWith(QLatin1String("-symbolic")))
        return false;

    const QString stem = QFileInfo(name).completeBaseName();
    return !stem.startsWith(QLatin1String("folder")) && !stem.startsWith(QLatin1String("user-trash"));
}

QImage loadHighResSource(const QIcon &icon, const QString &name, bool isAbsPath, int needPx)
{
    const int capped = qBound(32, needPx, 1024);
    if (isAbsPath) {
        const QString suffix = QFileInfo(name).suffix().toLower();
        if (suffix != QLatin1String("svg") && suffix != QLatin1String("svgz")) {
            QImage direct(name);
            if (!direct.isNull() && std::max(direct.width(), direct.height()) >= capped)
                return direct.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        }
    }
    const QPixmap pm = icon.pixmap(QSize(capped, capped), 1.0);
    if (pm.isNull())
        return {};
    return pm.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

QImage normalizeIconBounds(const QImage &image, const QIcon &icon, const QString &theme,
                           const QString &name, bool isAbsPath, int px)
{
    if (!shouldNormalizeIcon(name, px))
        return image;

    const AlphaBounds baseBounds = measureAlphaBounds(image);
    if (!baseBounds.valid())
        return image;

    const int span = baseBounds.span();
    const int targetSpan = std::max(1, static_cast<int>(std::lround(px * 0.875)));
    const int tolerance = std::max(1, static_cast<int>(std::lround(px * 0.015)));
    const bool tooBig = span > targetSpan + tolerance;
    // Only grow genuinely over-padded icons: skip Clear glass-plate themes and translucent plates
    // whose visible bounds already fill the standard icon grid.
    const bool clearTheme = theme.contains(QLatin1String("-Clear-"), Qt::CaseInsensitive);
    const bool tooSmall = !clearTheme
        && span < targetSpan - tolerance
        && baseBounds.visibleSpan < targetSpan - tolerance
        && span >= std::max(4, px / 5);
    if (!tooBig && !tooSmall)
        return image;

    QImage src = image;
    AlphaBounds bounds = baseBounds;
    const int needPx = tooSmall
        ? static_cast<int>(std::ceil(px * (static_cast<double>(targetSpan) / span)))
        : px;
    const QImage hiRes = loadHighResSource(icon, name, isAbsPath, needPx);
    if (!hiRes.isNull() && std::max(hiRes.width(), hiRes.height()) > std::max(image.width(), image.height())) {
        const AlphaBounds hiBounds = measureAlphaBounds(hiRes);
        if (hiBounds.valid()) {
            src = hiRes;
            bounds = hiBounds;
        }
    }

    const double scale = static_cast<double>(targetSpan) / bounds.span();
    const int maxDim = px * 8;
    const int nw = qBound(1, static_cast<int>(std::lround(src.width() * scale)), maxDim);
    const int nh = qBound(1, static_cast<int>(std::lround(src.height() * scale)), maxDim);
    const QImage scaled = src.scaled(nw, nh, Qt::KeepAspectRatio, Qt::SmoothTransformation);

    const double scaleX = static_cast<double>(scaled.width()) / src.width();
    const double scaleY = static_cast<double>(scaled.height()) / src.height();
    const double cx = (bounds.minX + bounds.maxX + 1) / 2.0;
    const double cy = (bounds.minY + bounds.maxY + 1) / 2.0;
    const int dx = static_cast<int>(std::lround(px / 2.0 - cx * scaleX));
    const int dy = static_cast<int>(std::lround(px / 2.0 - cy * scaleY));

    QImage out(px, px, QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    QPainter painter(&out);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.drawImage(dx, dy, scaled);
    return out;
}

} // namespace

QString ThemeIconCache::currentTheme()
{
    QString theme = QIcon::themeName();
    if (theme.isEmpty())
        theme = qEnvironmentVariable("QS_ICON_THEME");
    return theme.isEmpty() ? QStringLiteral("hicolor") : theme;
}

QStringList ThemeIconCache::themeSearchPaths()
{
    QStringList paths = QIcon::themeSearchPaths();
    const QString userIcons = QDir::homePath() + QStringLiteral("/.icons");
    if (!paths.contains(userIcons) && QDir(userIcons).exists())
        paths << userIcons;
    return paths;
}

bool ThemeIconCache::themeExists(const QString &theme)
{
    if (theme.isEmpty())
        return false;
    for (const QString &root : themeSearchPaths()) {
        if (QFileInfo::exists(root + QLatin1Char('/') + theme + QStringLiteral("/index.theme")))
            return true;
    }
    return false;
}

QString ThemeIconCache::resolveVariant(const QString &theme, bool dark)
{
    const QString trimmed = theme.trimmed();
    if (trimmed.isEmpty() || trimmed.compare(QLatin1String("hicolor"), Qt::CaseInsensitive) == 0)
        return trimmed;

    const QString base = stripThemeVariant(trimmed);

    QStringList candidates;
    if (dark) {
        candidates << (base + QStringLiteral("-Dark"))
                   << (base + QStringLiteral("-dark"));
    } else {
        candidates << (base + QStringLiteral("-Light"))
                   << (base + QStringLiteral("-light"))
                   << base;
    }

    for (const QString &candidate : std::as_const(candidates)) {
        if (themeExists(candidate))
            return candidate;
    }
    return trimmed;
}

QString ThemeIconCache::resolveStyle(const QString &theme, const QString &style, bool dark)
{
    const QString trimmed = theme.trimmed();
    if (trimmed.isEmpty() || trimmed.compare(QLatin1String("hicolor"), Qt::CaseInsensitive) == 0)
        return trimmed;

    const QString mode = style.trimmed().toLower();
    if (mode == QLatin1String("clear") || mode == QLatin1String("tinted")) {
        const QString base = stripThemeVariant(trimmed);
        const QStringList candidates = dark
            ? QStringList{base + QStringLiteral("-Clear-Dark"), base + QStringLiteral("-clear-dark")}
            : QStringList{base + QStringLiteral("-Clear-Light"), base + QStringLiteral("-clear-light")};
        for (const QString &candidate : candidates) {
            if (themeExists(candidate))
                return candidate;
        }
        return resolveVariant(trimmed, dark);
    }
    if (mode == QLatin1String("dark"))
        return resolveVariant(trimmed, true);
    return resolveVariant(trimmed, dark);
}

QString ThemeIconCache::cacheRoot()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/lerp/icons");
}

QString ThemeIconCache::themeDir(const QString &theme)
{
    return cacheRoot() + QLatin1Char('/') + cleanName(theme.isEmpty() ? QStringLiteral("hicolor") : theme);
}

QString ThemeIconCache::pngPath(const QString &theme, int px, const QString &name)
{
    return entryStem(theme, px, name) + QStringLiteral(".png");
}

QString ThemeIconCache::metaPath(const QString &theme, int px, const QString &name)
{
    return entryStem(theme, px, name) + QStringLiteral(".json");
}

ThemeIconCache::ThemeIndex::ThemeIndex(const QString &theme)
{
    const QStringList chain = themeChain(theme);
    const QStringList roots = themeSearchPaths();

    // First index.theme in search order is the one QIconLoader reads.
    for (const QString &root : roots) {
        for (const QString &t : chain) {
            const QFileInfo info(root + QLatin1Char('/') + t + QStringLiteral("/index.theme"));
            if (info.isFile()) {
                m_indexPath = info.absoluteFilePath();
                m_indexMtime = info.lastModified().toMSecsSinceEpoch();
                break;
            }
        }
        if (!m_indexPath.isEmpty())
            break;
    }

    QSet<DirId> visitedDirs;
    auto visitDir = [&](const QString &dirPath) -> bool {
        struct stat st{};
        if (::stat(QFile::encodeName(dirPath).constData(), &st) != 0 || !S_ISDIR(st.st_mode))
            return false;
        const DirId id{st.st_dev, st.st_ino};
        if (visitedDirs.contains(id))
            return false;
        visitedDirs.insert(id);
        return true;
    };

    for (const QString &root : roots) {
        for (const QString &t : chain) {
            const QString startDir = root + QLatin1Char('/') + t;
            if (!visitDir(startDir))
                continue;
            QStringList stack{startDir};
            while (!stack.isEmpty()) {
                const QString current = stack.takeLast();
                const QFileInfoList entries = QDir(current).entryInfoList(
                    QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::NoSort);
                for (const QFileInfo &info : entries) {
                    if (info.isDir()) {
                        const QString sub = info.absoluteFilePath();
                        if (visitDir(sub))
                            stack.append(sub);
                        continue;
                    }
                    if (!info.isFile())
                        continue;
                    if (info.fileName() == QLatin1String("index.theme") ||
                        info.fileName() == QLatin1String(".icon-theme.cache") || !validSuffix(info.suffix())) {
                        continue;
                    }
                    const QString key = stripVariant(info.completeBaseName());
                    if (key.isEmpty())
                        continue;
                    const qint64 mtime = info.lastModified().toMSecsSinceEpoch();
                    auto &slot = m_sources[key];
                    if (slot.first.isEmpty() || mtime > slot.second) {
                        slot.first = info.absoluteFilePath();
                        slot.second = mtime;
                    }
                }
            }
        }
    }
}

ThemeIconCache::SourceInfo ThemeIconCache::ThemeIndex::source(const QString &name) const
{
    SourceInfo info;
    if (const auto it = m_sources.constFind(name); it != m_sources.constEnd()) {
        info.path = it->first;
        info.mtime = it->second;
    }
    info.indexPath = m_indexPath;
    info.indexMtime = m_indexMtime;
    return info;
}

bool ThemeIconCache::render(const QString &theme, const QString &name, int px, const QString &png, const QString &meta,
                           QString *error, const ThemeIndex *index)
{
    auto fail = [&](const QString &msg) {
        if (error)
            *error = msg;
        return false;
    };

    if (theme.isEmpty() || name.isEmpty() || px <= 0)
        return fail(QStringLiteral("invalid icon request"));

    const bool isAbsPath = QDir::isAbsolutePath(name);
    QIcon icon;
    if (isAbsPath) {
        if (!QFileInfo(name).isFile())
            return fail(QStringLiteral("icon file not found: %1").arg(name));
        icon = QIcon(name);
    } else {
        QIcon::setThemeName(theme);
        QIcon::setFallbackThemeName(QStringLiteral("hicolor"));
        icon = QIcon::fromTheme(name);
    }
    if (icon.isNull())
        return fail(QStringLiteral("icon not found: %1").arg(name));

    QPixmap pixmap = icon.pixmap(QSize(px, px), 1.0);
    if (pixmap.isNull())
        return fail(QStringLiteral("icon has no pixmap: %1").arg(name));

    QImage image(px, px, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    {
        QPainter painter(&image);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        if (pixmap.width() != px || pixmap.height() != px)
            pixmap = pixmap.scaled(px, px, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        painter.drawPixmap((px - pixmap.width()) / 2, (px - pixmap.height()) / 2, pixmap);
    }
    image = normalizeIconBounds(image, icon, theme, name, isAbsPath, px);

    QString saveError;
    if (!FileUtils::savePngAtomic(image, png, &saveError))
        return fail(saveError);

    SourceInfo source;
    if (isAbsPath) {
        source.path = name;
        source.mtime = QFileInfo(name).lastModified().toMSecsSinceEpoch();
    } else {
        std::unique_ptr<ThemeIndex> built;
        if (!index)
            built = std::make_unique<ThemeIndex>(theme);
        source = (index ? *index : *built).source(name);
    }
    QJsonObject json{
        {QStringLiteral("version"), kMetaVersion},
        {QStringLiteral("theme"), theme},
        {QStringLiteral("name"), name},
        {QStringLiteral("px"), px},
        {QStringLiteral("source"), source.path},
        {QStringLiteral("source_mtime"), source.mtime},
        {QStringLiteral("theme_index"), source.indexPath},
        {QStringLiteral("theme_index_mtime"), source.indexMtime},
        {QStringLiteral("generated"), QDateTime::currentMSecsSinceEpoch()},
    };
    QSaveFile out(meta);
    if (!out.open(QIODevice::WriteOnly))
        return fail(out.errorString());
    const QByteArray data = QJsonDocument(json).toJson(QJsonDocument::Compact) + '\n';
    if (out.write(data) != data.size() || !out.commit())
        return fail(out.errorString());
    return true;
}

bool ThemeIconCache::fresh(const QString &png, const QString &meta, const QString &theme, const QString &name, int px)
{
    const QFileInfo pngInfo(png);
    if (!pngInfo.isFile() || pngInfo.size() <= 0)
        return false;

    QFile file(meta);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject())
        return false;
    const QJsonObject json = doc.object();
    if (json.value(QStringLiteral("version")).toInt() != kMetaVersion ||
        json.value(QStringLiteral("theme")).toString() != theme ||
        json.value(QStringLiteral("name")).toString() != name || json.value(QStringLiteral("px")).toInt() != px) {
        return false;
    }

    return mtimeMatches(json, QStringLiteral("theme_index"), QStringLiteral("theme_index_mtime")) &&
           mtimeMatches(json, QStringLiteral("source"), QStringLiteral("source_mtime"));
}
