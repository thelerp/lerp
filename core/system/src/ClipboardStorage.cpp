#include "ClipboardStorage.h"
#include "PosixHelpers.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QRandomGenerator>

#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace lerp::core::clipboard {

QString defaultCacheDir()
{
    return lerp::core::posix::xdgDir("XDG_CACHE_HOME", QStringLiteral(".cache"))
        + QStringLiteral("/lerp/bar");
}

bool isValidCacheDirPath(const QString &path)
{
    if (path.isEmpty() || path.contains(QChar::Null))
        return false;
    if (!QDir::isAbsolutePath(path) || lerp::core::posix::hasParentTraversalSegment(path))
        return false;
    const QString clean = QDir::cleanPath(path);
    return !clean.isEmpty() && clean != QLatin1String("/");
}

int openClipDirNoFollow(const QString &cacheDir)
{
    const int cacheFd = lerp::core::posix::openDirNoFollow(cacheDir);
    if (cacheFd < 0)
        return -1;
    const int clipFd = lerp::core::posix::openDirNoFollow(cacheFd, "clip");
    ::close(cacheFd);
    return clipFd;
}

bool writeAllFd(int fd, const char *data, size_t size)
{
    size_t written = 0;
    while (written < size) {
        const ssize_t n = ::write(fd, data + written, size - written);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return false;
        }
        if (n == 0)
            return false;
        written += static_cast<size_t>(n);
    }
    return true;
}

bool writePrivateFileAtomic(const QString &path, const QByteArray &data)
{
    if (path.isEmpty() || path.contains(QChar::Null) || lerp::core::posix::hasParentTraversalSegment(path))
        return false;

    const QString clean = QDir::cleanPath(path);
    if (!QDir::isAbsolutePath(clean))
        return false;

    const QFileInfo info(clean);
    const QString dir = info.path();
    const QString name = info.fileName();
    if (dir.isEmpty() || name.isEmpty()
        || name.contains(QLatin1Char('/'))
        || name == QLatin1String(".")
        || name == QLatin1String("..")) {
        return false;
    }

    const int dirFd = lerp::core::posix::openDirNoFollow(dir);
    if (dirFd < 0)
        return false;

    struct stat dirSt{};
    if (::fstat(dirFd, &dirSt) != 0 || !S_ISDIR(dirSt.st_mode) || dirSt.st_uid != ::geteuid()) {
        ::close(dirFd);
        return false;
    }

    int fd = -1;
    QByteArray tmpName;
    for (int attempt = 0; attempt < 16; ++attempt) {
        tmpName = QFile::encodeName(
            QStringLiteral(".%1.tmp.%2.%3")
                .arg(name)
                .arg(static_cast<qulonglong>(::getpid()))
                .arg(QRandomGenerator::global()->generate64(), 0, 16));
        do {
            fd = ::openat(dirFd, tmpName.constData(),
                          O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
                          0600);
        } while (fd < 0 && errno == EINTR);
        if (fd >= 0)
            break;
        if (errno != EEXIST) {
            ::close(dirFd);
            return false;
        }
    }
    if (fd < 0) {
        ::close(dirFd);
        return false;
    }

    bool ok = (::fchmod(fd, 0600) == 0)
        && writeAllFd(fd, data.constData(), static_cast<size_t>(data.size()));

    if (::close(fd) != 0)
        ok = false;

    if (!ok) {
        ::unlinkat(dirFd, tmpName.constData(), 0);
        ::close(dirFd);
        return false;
    }

    const QByteArray targetName = QFile::encodeName(name);
    if (::renameat(dirFd, tmpName.constData(), dirFd, targetName.constData()) != 0) {
        ::unlinkat(dirFd, tmpName.constData(), 0);
        ::close(dirFd);
        return false;
    }

    ::close(dirFd);
    return true;
}

bool readBoundedRegularFd(int fd, qsizetype maxBytes, QByteArray *out)
{
    if (out)
        out->clear();
    if (fd < 0 || maxBytes < 0)
        return false;

    struct stat st{};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode))
        return false;

    if (st.st_size < 0 || st.st_size > maxBytes)
        return false;

    QByteArray buffer;
    if (st.st_size > 0)
        buffer.reserve(static_cast<qsizetype>(st.st_size));

    char chunk[16384];
    for (;;) {
        const ssize_t n = ::read(fd, chunk, sizeof(chunk));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return false;
        }
        if (n == 0)
            break;
        if (buffer.size() + static_cast<qsizetype>(n) > maxBytes)
            return false;
        buffer.append(chunk, static_cast<qsizetype>(n));
    }

    if (out)
        *out = std::move(buffer);
    return true;
}

bool readBoundedRegularFileAt(int dirFd, const char *fileName, qsizetype maxBytes, QByteArray *out)
{
    if (out)
        out->clear();
    if (dirFd < 0 || !fileName || fileName[0] == '\0' || maxBytes < 0)
        return false;

    int fd = -1;
    do {
        fd = ::openat(dirFd, fileName, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0)
        return false;

    const bool ok = readBoundedRegularFd(fd, maxBytes, out);
    ::close(fd);
    return ok;
}

bool readBoundedRegularFile(const QString &path, qsizetype maxBytes, bool noFollow, QByteArray *out)
{
    if (out)
        out->clear();
    if (path.isEmpty() || maxBytes < 0)
        return false;

    const QByteArray encoded = QFile::encodeName(path);
    int flags = O_RDONLY | O_CLOEXEC | O_NONBLOCK;
    if (noFollow)
        flags |= O_NOFOLLOW;

    int fd = -1;
    do {
        fd = ::open(encoded.constData(), flags);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0)
        return false;

    const bool ok = readBoundedRegularFd(fd, maxBytes, out);
    ::close(fd);
    return ok;
}

bool isSafeImageExt(const QString &ext)
{
    return ext == QLatin1String("png")
        || ext == QLatin1String("jpeg")
        || ext == QLatin1String("webp")
        || ext == QLatin1String("bmp")
        || ext == QLatin1String("gif");
}

QString extForImageMime(const QString &mime)
{
    const QString lower = mime.trimmed().section(QLatin1Char(';'), 0, 0).trimmed().toLower();
    if (lower == QLatin1String("image/png"))
        return QStringLiteral("png");
    if (lower == QLatin1String("image/jpeg") || lower == QLatin1String("image/jpg"))
        return QStringLiteral("jpeg");
    if (lower == QLatin1String("image/webp"))
        return QStringLiteral("webp");
    if (lower == QLatin1String("image/bmp") || lower == QLatin1String("image/x-bmp"))
        return QStringLiteral("bmp");
    if (lower == QLatin1String("image/gif"))
        return QStringLiteral("gif");
    return {};
}

QString mimeForSafeImageExt(const QString &ext)
{
    if (ext == QLatin1String("png"))
        return QStringLiteral("image/png");
    if (ext == QLatin1String("jpeg"))
        return QStringLiteral("image/jpeg");
    if (ext == QLatin1String("webp"))
        return QStringLiteral("image/webp");
    if (ext == QLatin1String("bmp"))
        return QStringLiteral("image/bmp");
    if (ext == QLatin1String("gif"))
        return QStringLiteral("image/gif");
    return {};
}

QString computeSha256Hex(const QByteArray &data)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

bool isAcceptableImageSize(const QSize &sz)
{
    return sz.isValid()
        && sz.width() > 0 && sz.height() > 0
        && sz.width() <= kMaxImageDim && sz.height() <= kMaxImageDim
        && static_cast<qint64>(sz.width()) * sz.height() <= kMaxImagePixels;
}

QSize inspectImageDimensions(const QByteArray &data)
{
    QByteArray copy = data;
    QBuffer buffer(&copy);
    if (buffer.open(QIODevice::ReadOnly)) {
        QImageReader reader(&buffer);
        const QSize sz = reader.size();
        if (sz.isValid())
            return isAcceptableImageSize(sz) ? sz : QSize();
    }

    const QImage image = QImage::fromData(data);
    if (!image.isNull() && isAcceptableImageSize(image.size()))
        return image.size();
    return {};
}

MimeChoice pickPreferredMime(const QStringList &mimeTypes)
{
    auto findMatch = [&](const QString &target) -> QString {
        for (const QString &m : mimeTypes) {
            if (m.compare(target, Qt::CaseInsensitive) == 0)
                return m;
        }
        return {};
    };

    static const std::pair<const char *, const char *> kImagePrefs[] = {
        {"image/png", "png"},
        {"image/jpeg", "jpeg"},
        {"image/webp", "webp"},
        {"image/bmp", "bmp"},
        {"image/gif", "gif"},
    };
    for (const auto &pref : kImagePrefs) {
        const QString target = QLatin1String(pref.first);
        const QString hit = findMatch(target);
        if (!hit.isEmpty()) {
            return {hit, target, QStringLiteral("image"), QLatin1String(pref.second), kMaxImageBytes};
        }
    }

    for (const QString &m : mimeTypes) {
        const QString compact = m.trimmed().toLower().remove(QLatin1Char(' '));
        if (compact == QLatin1String("text/plain;charset=utf-8")) {
            return {m, QStringLiteral("text/plain;charset=utf-8"), QStringLiteral("text"), QString(), kMaxTextBytes};
        }
    }
    if (const QString hit = findMatch(QStringLiteral("text/plain")); !hit.isEmpty())
        return {hit, QStringLiteral("text/plain"), QStringLiteral("text"), QString(), kMaxTextBytes};
    if (const QString hit = findMatch(QStringLiteral("UTF8_STRING")); !hit.isEmpty())
        return {hit, QStringLiteral("text/plain;charset=utf-8"), QStringLiteral("text"), QString(), kMaxTextBytes};

    return {};
}

} // namespace lerp::core::clipboard
