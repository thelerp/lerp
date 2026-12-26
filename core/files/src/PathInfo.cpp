#include "PathInfo.h"

#include "FileUtils.h"
#include "PosixHelpers.h"
#include "ThumbnailService.h"

#include <QColor>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QMimeDatabase>
#include <QMimeType>
#include <QMutex>
#include <QMutexLocker>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QTimer>
#include <QXmlStreamReader>
#include <QtEndian>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <fcntl.h>
#include <limits>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

namespace {

constexpr qint64 kMaxXbelBytes = 8 * 1024 * 1024;
constexpr int kMaxToneSampleDim = 256;
constexpr qint64 kMaxToneFileBytes = 64 * 1024 * 1024;
constexpr int kMaxToneImageDim = 16384;
constexpr qint64 kMaxToneImagePixels = 64000000;


QString resolveXdgDataHome()
{
    const QString envVal = qEnvironmentVariable("XDG_DATA_HOME").trimmed();
    if (!envVal.isEmpty() && QDir::isAbsolutePath(envVal))
        return QDir::cleanPath(envVal);
    return QDir::cleanPath(QDir::homePath() + QStringLiteral("/.local/share"));
}

int hexNibble(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F')
        return 10 + (c - 'A');
    return -1;
}

QString decodeFileUrl(const QString &href)
{
    if (!href.startsWith(QLatin1String("file://")))
        return {};

    QString rest = href.mid(7);
    const qsizetype qPos = rest.indexOf(QLatin1Char('?'));
    const qsizetype hPos = rest.indexOf(QLatin1Char('#'));
    qsizetype cut = -1;
    if (qPos >= 0 && hPos >= 0)
        cut = std::min(qPos, hPos);
    else if (qPos >= 0)
        cut = qPos;
    else if (hPos >= 0)
        cut = hPos;
    if (cut >= 0)
        rest.truncate(cut);

    if (rest.startsWith(QLatin1String("localhost/")))
        rest = rest.mid(9);
    if (!rest.startsWith(QLatin1Char('/')))
        return {};

    for (const QChar ch : rest) {
        const char16_t u = ch.unicode();
        if (u == 0 || u == '\n' || u == '\r')
            return {};
    }

    const QByteArray utf8 = rest.toUtf8();
    QByteArray decoded;
    decoded.reserve(utf8.size());
    for (qsizetype i = 0; i < utf8.size(); ++i) {
        const char c = utf8.at(i);
        if (c == '%' && i + 2 < utf8.size()) {
            const int hi = hexNibble(utf8.at(i + 1));
            const int lo = hexNibble(utf8.at(i + 2));
            if (hi >= 0 && lo >= 0) {
                const int code = (hi << 4) | lo;
                if (code == 0 || code == '\n' || code == '\r' || code == '/')
                    return {};
                decoded.append(static_cast<char>(code));
                i += 2;
                continue;
            }
        }
        decoded.append(c);
    }

    const QString path = QFile::decodeName(decoded);
    if (!path.startsWith(QLatin1Char('/')))
        return {};
    return QDir::cleanPath(path);
}

qint64 parseXbelTimestamp(QStringView raw)
{
    const QString text = raw.toString().trimmed();
    if (text.isEmpty())
        return 0;
    QDateTime dt = QDateTime::fromString(text, Qt::ISODateWithMs);
    if (!dt.isValid())
        dt = QDateTime::fromString(text, Qt::ISODate);
    if (!dt.isValid())
        return 0;
    const qint64 secs = dt.toSecsSinceEpoch();
    return secs > 0 ? secs : 0;
}

bool isExcludedRecentPath(const QString &path)
{
    if (path.endsWith(QLatin1String(".part"))
        || path.endsWith(QLatin1String(".crdownload"))
        || path.endsWith(QLatin1String(".tmp"))
        || path.endsWith(QLatin1String(".swp"))) {
        return true;
    }
    if (path.contains(QLatin1String("/.cache/"))
        || path.contains(QLatin1String("/.local/share/Trash/"))) {
        return true;
    }
    return false;
}

QVariantMap invalidToneResult()
{
    return {
        {QStringLiteral("valid"), false},
        {QStringLiteral("luma"), 0.0},
        {QStringLiteral("value"), 0.0},
        {QStringLiteral("spread"), 0.0},
        {QStringLiteral("tone"), QString()},
    };
}

QString formatPerms(mode_t mode)
{
    char buf[11];
    if (S_ISDIR(mode))
        buf[0] = 'd';
    else if (S_ISLNK(mode))
        buf[0] = 'l';
    else if (S_ISCHR(mode))
        buf[0] = 'c';
    else if (S_ISBLK(mode))
        buf[0] = 'b';
    else if (S_ISFIFO(mode))
        buf[0] = 'p';
    else if (S_ISSOCK(mode))
        buf[0] = 's';
    else
        buf[0] = '-';

    buf[1] = (mode & S_IRUSR) ? 'r' : '-';
    buf[2] = (mode & S_IWUSR) ? 'w' : '-';
    buf[3] = (mode & S_ISUID) ? ((mode & S_IXUSR) ? 's' : 'S')
                              : ((mode & S_IXUSR) ? 'x' : '-');
    buf[4] = (mode & S_IRGRP) ? 'r' : '-';
    buf[5] = (mode & S_IWGRP) ? 'w' : '-';
    buf[6] = (mode & S_ISGID) ? ((mode & S_IXGRP) ? 's' : 'S')
                              : ((mode & S_IXGRP) ? 'x' : '-');
    buf[7] = (mode & S_IROTH) ? 'r' : '-';
    buf[8] = (mode & S_IWOTH) ? 'w' : '-';
    buf[9] = (mode & S_ISVTX) ? ((mode & S_IXOTH) ? 't' : 'T')
                              : ((mode & S_IXOTH) ? 'x' : '-');
    buf[10] = '\0';
    return QString::fromLatin1(buf, 10);
}

QStringList defaultApplicationDirs(bool includeFlatpak)
{
    QString dataHome = qEnvironmentVariable("XDG_DATA_HOME").trimmed();
    if (dataHome.isEmpty())
        dataHome = QDir::homePath() + QStringLiteral("/.local/share");

    QStringList dirs{
        dataHome + QStringLiteral("/applications"),
        QStringLiteral("/usr/local/share/applications"),
        QStringLiteral("/usr/share/applications"),
    };
    if (includeFlatpak) {
        dirs << QStringLiteral("/var/lib/flatpak/exports/share/applications")
             << (dataHome + QStringLiteral("/flatpak/exports/share/applications"));
    }
    return dirs;
}

} // namespace

QVariantMap PathInfo::info(const QString &path) const
{
    const QFileInfo fi(path);
    const QString key = path.isEmpty() ? path : fi.absoluteFilePath();
    if (!fi.exists()) {
        return {
            {QStringLiteral("path"), key},
            {QStringLiteral("kind"), QStringLiteral("x")},
        };
    }
    if (fi.isDir()) {
        return {
            {QStringLiteral("path"), key},
            {QStringLiteral("kind"), QStringLiteral("d")},
            {QStringLiteral("mime"), QStringLiteral("inode/directory")},
            {QStringLiteral("icon"), QStringLiteral("folder")},
        };
    }
    const QMimeType mime = QMimeDatabase().mimeTypeForFile(fi);
    return {
        {QStringLiteral("path"), key},
        {QStringLiteral("kind"), QStringLiteral("f")},
        {QStringLiteral("mime"), mime.name()},
        {QStringLiteral("icon"), mime.iconName()},
        {QStringLiteral("genericIcon"), mime.genericIconName()},
        {QStringLiteral("thumb"), ThumbnailService::sharedThumbnail(key)},
    };
}

QVariantMap PathInfo::stat(const QString &path) const
{
    if (path.isEmpty())
        return {{QStringLiteral("ready"), false}};

    const QByteArray native = QFile::encodeName(path);
    struct stat st{};
    bool followed = true;
    if (::stat(native.constData(), &st) != 0) {
        followed = false;
        if (::lstat(native.constData(), &st) != 0)
            return {{QStringLiteral("ready"), false}};
    }

    qint64 birth = 0;
#ifdef STATX_BTIME
    struct statx stx{};
    const int stxFlags = followed ? 0 : AT_SYMLINK_NOFOLLOW;
    if (::statx(AT_FDCWD, native.constData(), stxFlags, STATX_BTIME, &stx) == 0
        && (stx.stx_mask & STATX_BTIME)) {
        birth = static_cast<qint64>(stx.stx_btime.tv_sec);
    }
#endif

    const passwd *pw = ::getpwuid(st.st_uid);
    const QString owner = pw ? QString::fromLocal8Bit(pw->pw_name)
                             : QString::number(st.st_uid);

    const QFileInfo fi(path);
    QString extra;
    if (S_ISDIR(st.st_mode)) {
        const QDir dir(path);
        extra = QString::number(dir.entryList(QDir::AllEntries | QDir::Hidden | QDir::System
                                              | QDir::NoDotAndDotDot).size());
    } else {
        extra = QMimeDatabase().mimeTypeForFile(fi).name();
    }

    QString link;
    struct stat lst{};
    if (::lstat(native.constData(), &lst) == 0 && S_ISLNK(lst.st_mode)) {
        link = fi.canonicalFilePath();
        if (link.isEmpty())
            link = fi.symLinkTarget();
    }

    return {
        {QStringLiteral("size"), static_cast<qint64>(st.st_size)},
        {QStringLiteral("birth"), birth},
        {QStringLiteral("mod"), static_cast<qint64>(st.st_mtim.tv_sec)},
        {QStringLiteral("perms"), formatPerms(st.st_mode)},
        {QStringLiteral("owner"), owner},
        {QStringLiteral("extra"), extra},
        {QStringLiteral("link"), link},
        {QStringLiteral("ready"), true},
    };
}

QVariantList PathInfo::listStack(const QString &dirPath, int limit) const
{
    QVariantList out;
    if (dirPath.isEmpty() || limit == 0)
        return out;

    const QFileInfo rootInfo(dirPath);
    if (!rootInfo.isDir())
        return out;

    const QDir dir(dirPath);
    const QStringList names = dir.entryList(QDir::AllEntries | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &name : names) {
        if (name.startsWith(QLatin1Char('.')))
            continue;
        const QString full = dir.filePath(name);
        const QFileInfo info(full);
        if (!info.exists())
            continue;
        const bool isDir = info.isDir();
        const QString suffix = info.suffix();
        const bool isImage = !isDir
            && (FileUtils::isImageSuffix(suffix)
                || suffix.compare(QLatin1String("svg"), Qt::CaseInsensitive) == 0);
        out << QVariantMap{
            {QStringLiteral("name"), name},
            {QStringLiteral("path"), full},
            {QStringLiteral("isDir"), isDir},
            {QStringLiteral("isImage"), isImage},
        };
        if (limit > 0 && out.size() >= limit)
            break;
    }
    return out;
}

QVariantList PathInfo::scanDesktopEntries(const QStringList &dirs,
                                          const QVariantMap &options) const
{
    const bool includeFlatpak = options.value(QStringLiteral("includeFlatpak")).toBool();
    const QString mimePattern = options.value(QStringLiteral("mimeRegex")).toString();
    const bool requireExec = options.value(QStringLiteral("requireExec")).toBool();
    const int limit = options.value(QStringLiteral("limit")).toInt();

    QRegularExpression mimeRx;
    if (!mimePattern.isEmpty()) {
        mimeRx = QRegularExpression(mimePattern);
        if (!mimeRx.isValid())
            return {};
    }

    const QStringList searchDirs = dirs.isEmpty() ? defaultApplicationDirs(includeFlatpak) : dirs;

    struct DesktopEntryRow {
        QString path;
        QString id;
        QString name;
        QString exec;
        QString icon;
        QString flatpak;
        QString mimeType;
    };

    QList<DesktopEntryRow> rows;
    QSet<QString> seenNames;
    for (const QString &dirPath : searchDirs) {
        if (dirPath.isEmpty() || !QFileInfo(dirPath).isDir())
            continue;
        const QDir dir(dirPath);
        const QStringList files =
            dir.entryList({QStringLiteral("*.desktop")}, QDir::Files | QDir::Readable, QDir::Name);
        for (const QString &file : files) {
            const QString full = dir.filePath(file);
            const QHash<QString, QString> entry =
                FileUtils::readIniSection(full, QStringLiteral("[Desktop Entry]"));
            if (entry.value(QStringLiteral("NoDisplay")).compare(QLatin1String("true"),
                                                                 Qt::CaseInsensitive) == 0)
                continue;
            if (entry.value(QStringLiteral("Hidden")).compare(QLatin1String("true"),
                                                              Qt::CaseInsensitive) == 0)
                continue;
            if (entry.value(QStringLiteral("Type")) != QLatin1String("Application"))
                continue;

            const QString name = entry.value(QStringLiteral("Name"));
            if (name.isEmpty())
                continue;

            const QString exec = entry.value(QStringLiteral("Exec"));
            if (requireExec && exec.isEmpty())
                continue;

            const QString mimeType = entry.value(QStringLiteral("MimeType"));
            if (!mimePattern.isEmpty() && !mimeRx.match(mimeType).hasMatch())
                continue;

            const QString lowerName = name.toLower();
            if (seenNames.contains(lowerName))
                continue;
            seenNames.insert(lowerName);

            QString id = file;
            if (id.endsWith(QLatin1String(".desktop"), Qt::CaseInsensitive))
                id.chop(8);

            rows.append(DesktopEntryRow{
                full,
                id,
                name,
                exec,
                entry.value(QStringLiteral("Icon")),
                entry.value(QStringLiteral("X-Flatpak")),
                mimeType,
            });
        }
    }

    std::sort(rows.begin(), rows.end(), [](const DesktopEntryRow &a, const DesktopEntryRow &b) {
        const int cmp = QString::compare(a.name, b.name, Qt::CaseInsensitive);
        if (cmp != 0)
            return cmp < 0;
        if (a.id != b.id)
            return a.id < b.id;
        return a.path < b.path;
    });

    if (limit > 0 && rows.size() > limit)
        rows.resize(limit);

    QVariantList out;
    out.reserve(rows.size());
    for (const DesktopEntryRow &r : rows) {
        out << QVariantMap{
            {QStringLiteral("path"), r.path},
            {QStringLiteral("id"), r.id},
            {QStringLiteral("name"), r.name},
            {QStringLiteral("exec"), r.exec},
            {QStringLiteral("icon"), r.icon},
            {QStringLiteral("flatpak"), r.flatpak},
            {QStringLiteral("mimeType"), r.mimeType},
        };
    }
    return out;
}

QString PathInfo::writeSolidColorPng(const QString &hex) const
{
    QString clean = hex;
    if (clean.startsWith(QLatin1Char('#')))
        clean.remove(0, 1);
    if (clean.size() != 6)
        return {};
    clean = clean.toLower();
    for (const QChar c : clean) {
        const ushort u = c.unicode();
        if (!((u >= '0' && u <= '9') || (u >= 'a' && u <= 'f')))
            return {};
    }

    bool ok = false;
    const uint rgb = clean.toUInt(&ok, 16);
    if (!ok)
        return {};

    QImage image(64, 64, QImage::Format_RGB888);
    image.fill(QColor(static_cast<int>((rgb >> 16) & 0xff),
                      static_cast<int>((rgb >> 8) & 0xff),
                      static_cast<int>(rgb & 0xff)));

    QString cacheBase = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    if (cacheBase.isEmpty())
        cacheBase = QDir::homePath() + QStringLiteral("/.cache");

    const QString targetPath = cacheBase + QStringLiteral("/lerp/solid-wallpapers/solid-")
                               + clean + QStringLiteral(".png");
    if (!FileUtils::savePngAtomic(image, targetPath))
        return {};
    return targetPath;
}

QVariantList PathInfo::recentFiles(int limit, const QString &xbelPath) const
{
    if (limit <= 0)
        return {};

    const QString resolvedPath = xbelPath.isEmpty()
        ? (resolveXdgDataHome() + QStringLiteral("/recently-used.xbel"))
        : xbelPath;
    if (resolvedPath.isEmpty())
        return {};

    const QByteArray native = QFile::encodeName(resolvedPath);
    int fd = -1;
    do {
        fd = ::open(native.constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0)
        return {};

    struct stat st{};
    if (::fstat(fd, &st) != 0
        || !S_ISREG(st.st_mode)
        || st.st_size < 0
        || st.st_size > kMaxXbelBytes) {
        ::close(fd);
        return {};
    }

    QByteArray raw;
    if (st.st_size > 0)
        raw.reserve(static_cast<qsizetype>(st.st_size));

    char chunk[16384];
    for (;;) {
        const ssize_t n = ::read(fd, chunk, sizeof(chunk));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            ::close(fd);
            return {};
        }
        if (n == 0)
            break;
        if (raw.size() + static_cast<qsizetype>(n) > kMaxXbelBytes) {
            ::close(fd);
            return {};
        }
        raw.append(chunk, static_cast<qsizetype>(n));
    }
    ::close(fd);
    if (raw.isEmpty())
        return {};

    struct RecentEntry {
        qint64 epoch = 0;
        QString kind;
        QString path;
    };

    constexpr auto kBookmarkNs = "http://www.freedesktop.org/standards/desktop-bookmarks";

    QList<RecentEntry> entries;
    QXmlStreamReader xml(raw);
    while (!xml.atEnd() && !xml.hasError()) {
        if (xml.readNext() != QXmlStreamReader::StartElement)
            continue;
        if (xml.name() != QLatin1String("bookmark"))
            continue;

        const QXmlStreamAttributes attrs = xml.attributes();
        qint64 epoch = parseXbelTimestamp(attrs.value(QLatin1String("visited")));
        if (epoch <= 0)
            epoch = parseXbelTimestamp(attrs.value(QLatin1String("modified")));
        if (epoch <= 0)
            epoch = parseXbelTimestamp(attrs.value(QLatin1String("added")));
        const QString href = attrs.value(QLatin1String("href")).toString();

        bool isPrivate = false;
        int depth = 1;
        while (depth > 0 && !xml.atEnd() && !xml.hasError()) {
            const auto token = xml.readNext();
            if (token == QXmlStreamReader::StartElement) {
                ++depth;
                if (xml.name() == QLatin1String("private")
                    && (xml.namespaceUri() == QLatin1String(kBookmarkNs)
                        || xml.qualifiedName() == QLatin1String("bookmark:private"))) {
                    isPrivate = true;
                }
            } else if (token == QXmlStreamReader::EndElement) {
                --depth;
            }
        }
        if (xml.hasError() || isPrivate || epoch <= 0)
            continue;

        const QString path = decodeFileUrl(href);
        if (path.isEmpty() || isExcludedRecentPath(path))
            continue;

        const QFileInfo fi(path);
        if (!fi.exists())
            continue;

        QString kind;
        if (fi.isDir())
            kind = QStringLiteral("d");
        else if (fi.isFile())
            kind = QStringLiteral("f");
        else
            continue;

        entries.append(RecentEntry{epoch, kind, path});
    }

    std::sort(entries.begin(), entries.end(), [](const RecentEntry &a, const RecentEntry &b) {
        if (a.epoch != b.epoch)
            return a.epoch > b.epoch;
        return a.path < b.path;
    });

    QVariantList out;
    out.reserve(std::min<qsizetype>(entries.size(), limit));
    QSet<QString> seen;
    for (const RecentEntry &entry : entries) {
        if (seen.contains(entry.path))
            continue;
        seen.insert(entry.path);
        out << QVariantMap{
            {QStringLiteral("t"), entry.epoch},
            {QStringLiteral("kind"), entry.kind},
            {QStringLiteral("path"), entry.path},
        };
        if (out.size() >= limit)
            break;
    }
    return out;
}

QVariantMap PathInfo::sampleImageTone(const QString &imagePath,
                                      double yFraction,
                                      double heightFraction) const
{
    if (imagePath.isEmpty())
        return invalidToneResult();
    if (!std::isfinite(yFraction) || !std::isfinite(heightFraction))
        return invalidToneResult();
    if (heightFraction <= 0.0 || yFraction >= 1.0)
        return invalidToneResult();

    const QByteArray native = QFile::encodeName(imagePath);
    int fd = -1;
    do {
        fd = ::open(native.constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0)
        return invalidToneResult();

    struct stat st{};
    const bool validFile = (::fstat(fd, &st) == 0)
        && S_ISREG(st.st_mode)
        && st.st_size > 0
        && st.st_size <= kMaxToneFileBytes;
    if (!validFile) {
        ::close(fd);
        return invalidToneResult();
    }

    const double yf = std::clamp(yFraction, 0.0, 1.0);
    const double hf = std::clamp(heightFraction, 0.0, 1.0);
    const QString cacheKey = QStringLiteral("%1|%2|%3|%4|%5|%6")
                                 .arg(imagePath)
                                 .arg(static_cast<qint64>(st.st_mtim.tv_sec))
                                 .arg(static_cast<qint64>(st.st_mtim.tv_nsec))
                                 .arg(static_cast<qint64>(st.st_size))
                                 .arg(qRound(yf * 10000.0))
                                 .arg(qRound(hf * 10000.0));
    static QMutex toneCacheMutex;
    static QHash<QString, QVariantMap> toneCache;
    static QStringList toneCacheOrder;
    {
        QMutexLocker lock(&toneCacheMutex);
        if (auto it = toneCache.constFind(cacheKey); it != toneCache.constEnd()) {
            const QVariantMap cached = it.value();
            lock.unlock();
            ::close(fd);
            return cached;
        }
    }

    QFile file;
    if (!file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
        ::close(fd);
        return invalidToneResult();
    }

    QImageReader reader(&file);
    reader.setAutoTransform(true);
    if (!reader.canRead())
        return invalidToneResult();

    const QSize origSize = reader.size();
    if (!origSize.isValid()
        || origSize.width() <= 0 || origSize.height() <= 0
        || origSize.width() > kMaxToneImageDim || origSize.height() > kMaxToneImageDim
        || static_cast<qint64>(origSize.width()) * origSize.height() > kMaxToneImagePixels) {
        return invalidToneResult();
    }
    if (origSize.width() > kMaxToneSampleDim || origSize.height() > kMaxToneSampleDim) {
        QSize target = origSize.scaled(kMaxToneSampleDim, kMaxToneSampleDim, Qt::KeepAspectRatio);
        target.setWidth(std::max(1, target.width()));
        target.setHeight(std::max(1, target.height()));
        reader.setScaledSize(target);
    }

    QImage image = reader.read();
    if (image.isNull() || image.width() <= 0 || image.height() <= 0)
        return invalidToneResult();

    if (image.width() > kMaxToneSampleDim || image.height() > kMaxToneSampleDim) {
        image = image.scaled(kMaxToneSampleDim, kMaxToneSampleDim,
                             Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    if (image.format() != QImage::Format_RGB888)
        image = image.convertToFormat(QImage::Format_RGB888);

    const int width = image.width();
    const int height = image.height();
    const int y0 = std::clamp(static_cast<int>(std::floor(yf * height)), 0, height - 1);
    const int y1 = std::clamp(static_cast<int>(std::ceil((yf + hf) * height)), y0 + 1, height);

    double sumL = 0.0;
    double sumL2 = 0.0;
    qint64 count = 0;
    for (int y = y0; y < y1; ++y) {
        const uchar *row = image.constScanLine(y);
        for (int x = 0; x < width; ++x) {
            const double r = static_cast<double>(row[x * 3]);
            const double g = static_cast<double>(row[x * 3 + 1]);
            const double b = static_cast<double>(row[x * 3 + 2]);
            const double l = (0.2126 * r + 0.7152 * g + 0.0722 * b) / 255.0;
            sumL += l;
            sumL2 += l * l;
            ++count;
        }
    }
    if (count <= 0)
        return invalidToneResult();

    const double invCount = 1.0 / static_cast<double>(count);
    const double luma = std::clamp(sumL * invCount, 0.0, 1.0);
    const double variance = std::max(0.0, sumL2 * invCount - luma * luma);
    const double spread = std::clamp(std::sqrt(variance), 0.0, 0.5);

    const QVariantMap result = {
        {QStringLiteral("valid"), true},
        {QStringLiteral("luma"), luma},
        {QStringLiteral("value"), luma},
        {QStringLiteral("spread"), spread},
        {QStringLiteral("tone"), luma >= 0.5 ? QStringLiteral("light") : QStringLiteral("dark")},
    };
    {
        QMutexLocker lock(&toneCacheMutex);
        constexpr qsizetype kMaxToneCacheEntries = 32;
        if (!toneCache.contains(cacheKey)) {
            if (toneCacheOrder.size() >= kMaxToneCacheEntries)
                toneCache.remove(toneCacheOrder.takeFirst());
            toneCacheOrder.append(cacheKey);
        }
        toneCache.insert(cacheKey, result);
    }
    return result;
}

bool PathInfo::ensureDir(const QString &path, int mode) const
{
    return lerp::core::posix::ensureOwnedDir(path, static_cast<mode_t>(mode & 0777));
}

QString PathInfo::findExecutable(const QString &name, const QString &preferredDir) const
{
    if (name.isEmpty())
        return {};

    auto fallback = [&]() -> QString {
        if (preferredDir.isEmpty())
            return {};
        const QString clean = QDir::cleanPath(preferredDir);
        return clean == QLatin1String("/") ? (QLatin1Char('/') + name)
                                           : (clean + QLatin1Char('/') + name);
    };

    if (name.contains(QLatin1Char('/'))) {
        const QFileInfo fi(name);
        return (fi.isFile() && fi.isExecutable()) ? name : fallback();
    }

    if (!preferredDir.isEmpty()) {
        const QString clean = QDir::cleanPath(preferredDir);
        const QString candidate = clean == QLatin1String("/")
            ? (QLatin1Char('/') + name)
            : (clean + QLatin1Char('/') + name);
        const QFileInfo fi(candidate);
        if (fi.isFile() && fi.isExecutable())
            return candidate;
    }

    const QString fromPath = QStandardPaths::findExecutable(name);
    if (!fromPath.isEmpty())
        return fromPath;

    static const QStringList kSystemBins{
        QStringLiteral("/opt/lerp/current/bin"),
        QStringLiteral("/usr/local/bin"),
        QStringLiteral("/usr/bin"),
    };
    const QString fromSystem = QStandardPaths::findExecutable(name, kSystemBins);
    if (!fromSystem.isEmpty())
        return fromSystem;

    return fallback();
}

PathInfo::PathInfo(QObject *parent)
    : QObject(parent)
    , m_thumbnails(std::make_unique<ThumbnailService>())
{
    connect(m_thumbnails.get(), &ThumbnailService::thumbnailReady,
            this, &PathInfo::thumbnailReady);
    connect(m_thumbnails.get(), &ThumbnailService::thumbnailFailed,
            this, &PathInfo::thumbnailFailed);
}

PathInfo::~PathInfo() = default;

void PathInfo::requestThumbnail(const QString &path)
{
    m_thumbnails->requestThumbnail(path);
}
