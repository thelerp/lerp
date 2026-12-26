#pragma once

// Internal storage, validation, image metadata, and MIME selection helpers
// for ClipboardBridge. Not part of the public C++ API.

#include <QByteArray>
#include <QSize>
#include <QString>
#include <QStringList>

#include <cstddef>

namespace lerp::core::clipboard {

inline constexpr qsizetype kMaxTextBytes = 1024 * 1024;
inline constexpr qsizetype kMaxImageBytes = 16 * 1024 * 1024;
inline constexpr int kMaxImageDim = 16384;
inline constexpr qint64 kMaxImagePixels = 64000000;
inline constexpr qsizetype kMaxHistoryJsonBytes = 64 * 1024 * 1024;

QString defaultCacheDir();
bool isValidCacheDirPath(const QString &path);
int openClipDirNoFollow(const QString &cacheDir);

bool writeAllFd(int fd, const char *data, size_t size);
bool writePrivateFileAtomic(const QString &path, const QByteArray &data);

bool readBoundedRegularFd(int fd, qsizetype maxBytes, QByteArray *out);
bool readBoundedRegularFileAt(int dirFd, const char *fileName, qsizetype maxBytes, QByteArray *out);
bool readBoundedRegularFile(const QString &path, qsizetype maxBytes, bool noFollow, QByteArray *out);

bool isSafeImageExt(const QString &ext);
QString extForImageMime(const QString &mime);
QString mimeForSafeImageExt(const QString &ext);
QString computeSha256Hex(const QByteArray &data);
bool isAcceptableImageSize(const QSize &sz);
QSize inspectImageDimensions(const QByteArray &data);

struct MimeChoice {
    QString offeredMime;
    QString normalizedMime;
    QString kind;
    QString ext;
    qsizetype maxBytes = 0;

    bool valid() const { return !offeredMime.isEmpty(); }
};

MimeChoice pickPreferredMime(const QStringList &mimeTypes);

} // namespace lerp::core::clipboard
