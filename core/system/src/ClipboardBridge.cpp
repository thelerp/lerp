#include "ClipboardBridge.h"
#include "ClipboardStorage.h"
#include "ClipboardWayland.h"
#include "EmojiData.h"
#include "PosixHelpers.h"

#include <QBuffer>
#include <QByteArray>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QMetaObject>
#include <QScopedValueRollback>
#include <QSet>

#include <algorithm>
#include <dirent.h>
#include <fcntl.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {

using namespace lerp::core::clipboard;

constexpr int kMinEntriesLimit = 1;
constexpr int kMaxEntriesLimit = 1000;
constexpr int kPreviewMaxChars = 200;

} // namespace

struct ClipboardBridge::Entry {
    qint64 id = 0;
    qint64 ts = 0;
    QString kind;
    QString text;
    QString preview;
    QString mime;
    qint64 bytes = 0;
    QString path;
    QString ext;
    QString dims;
    QString hash;
};

struct ClipboardBridge::Impl {
    std::vector<Entry> entries;
    WaylandClipboardWorker worker;
    bool starting = false;

    Impl(QString sentinelMime, WaylandCallbacks callbacks)
        : worker(std::move(sentinelMime), std::move(callbacks))
    {
    }
};

ClipboardBridge::ClipboardBridge(QObject *parent)
    : QObject(parent)
    , d(std::make_unique<Impl>(
          QStringLiteral("application/x-lerp-clipboard-self-%1-%2")
              .arg(static_cast<qulonglong>(::getpid()))
              .arg(reinterpret_cast<quintptr>(this), 0, 16),
          WaylandCallbacks{
              [this](quint64 gen, bool hasAvailable, bool availableVal, bool activeVal) {
                  QMetaObject::invokeMethod(
                      this,
                      [this, gen, hasAvailable, availableVal, activeVal]() {
                          if (m_generation != gen)
                              return;
                          if (hasAvailable)
                              setAvailable(availableVal);
                          setActive(activeVal);
                      },
                      Qt::QueuedConnection);
              },
              [this](quint64 gen, const QString &kind, const QString &mime, const QString &ext,
                     QByteArray data, bool initialSelection) {
                  QMetaObject::invokeMethod(
                      this,
                      [this, gen, kind, mime, ext, payload = std::move(data), initialSelection]() {
                          if (m_generation != gen)
                              return;
                          recordCapturedPayload(kind, mime, ext, payload, initialSelection);
                      },
                      Qt::QueuedConnection);
              },
              [](const QStringList &mimeTypes) {
                  return ClipboardBridge::shouldIgnoreMimeTypes(mimeTypes);
              },
          }))
{
#ifdef LERP_HAVE_DATA_CONTROL
    m_available = !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY")
        || !qEnvironmentVariableIsEmpty("WAYLAND_SOCKET");
#else
    m_available = false;
#endif
}

ClipboardBridge::~ClipboardBridge()
{
    stop();
}

int ClipboardBridge::count() const
{
    return static_cast<int>(d->entries.size());
}

void ClipboardBridge::setAvailable(bool value)
{
    if (m_available == value)
        return;
    m_available = value;
    Q_EMIT availableChanged();
}

void ClipboardBridge::setActive(bool value)
{
    if (m_active == value)
        return;
    m_active = value;
    Q_EMIT activeChanged();
}

void ClipboardBridge::notifyEntriesChanged()
{
    Q_EMIT entriesChanged();
}

void ClipboardBridge::start(const QString &cacheDir)
{
    if (d->starting)
        return;
    if (!cacheDir.isEmpty() && !isValidCacheDirPath(cacheDir))
        return;

    QScopedValueRollback<bool> startingGuard(d->starting, true);

#ifndef LERP_HAVE_DATA_CONTROL
    if (cacheDir.isEmpty())
        return;
    const QString resolved = QDir::cleanPath(cacheDir);
    if (m_cacheDir != resolved) {
        m_cacheDir = resolved;
        if (loadHistory())
            notifyEntriesChanged();
    }
    return;
#else
    const QString resolved = cacheDir.isEmpty() ? defaultCacheDir() : QDir::cleanPath(cacheDir);
    if (!isValidCacheDirPath(resolved))
        return;
    if (d->worker.isRunning() && m_cacheDir == resolved)
        return;

    stop();

    m_cacheDir = resolved;
    const bool historyChanged = loadHistory();

    const quint64 nextGen = m_generation + 1;
    if (!d->worker.start(nextGen)) {
        setAvailable(false);
        setActive(false);
    } else {
        m_generation = nextGen;
    }

    if (historyChanged)
        notifyEntriesChanged();
#endif
}

void ClipboardBridge::stop()
{
#ifdef LERP_HAVE_DATA_CONTROL
    ++m_generation;
    d->worker.stop();
    setActive(false);
#endif
}

void ClipboardBridge::setMaxEntries(int limit)
{
    const int clamped = std::clamp(limit, kMinEntriesLimit, kMaxEntriesLimit);
    if (m_maxEntries == clamped)
        return;
    m_maxEntries = clamped;

    bool changed = false;
    pruneEntriesLocked(&changed);
    if (changed) {
        saveHistory();
        notifyEntriesChanged();
    }
}

QVariantList ClipboardBridge::entries() const
{
    QVariantList out;
    out.reserve(static_cast<qsizetype>(d->entries.size()));
    for (const Entry &entry : d->entries) {
        QVariantMap map;
        map.insert(QStringLiteral("id"), entry.id);
        map.insert(QStringLiteral("ts"), entry.ts);
        map.insert(QStringLiteral("kind"), entry.kind);
        map.insert(QStringLiteral("text"), entry.text);
        map.insert(QStringLiteral("preview"), entry.preview);
        map.insert(QStringLiteral("mime"), entry.mime);
        map.insert(QStringLiteral("bytes"), entry.bytes);
        map.insert(QStringLiteral("path"), entry.path);
        map.insert(QStringLiteral("ext"), entry.ext);
        map.insert(QStringLiteral("dims"), entry.dims);
        out.append(map);
    }
    return out;
}

bool ClipboardBridge::copyText(const QString &text)
{
#ifndef LERP_HAVE_DATA_CONTROL
    Q_UNUSED(text);
    return false;
#else
    if (!m_active || !d->worker.isRunning())
        return false;

    auto payload = std::make_shared<const QByteArray>(text.toUtf8());
    SetSelectionCmd cmd;
    cmd.mimeTypes = {
        QStringLiteral("text/plain;charset=utf-8"),
        QStringLiteral("text/plain"),
        QStringLiteral("UTF8_STRING"),
    };
    cmd.primaryMime = QStringLiteral("text/plain;charset=utf-8");
    cmd.hash = computeSha256Hex(*payload);
    cmd.payload = std::move(payload);

    d->worker.submitSelection(std::move(cmd));
    return true;
#endif
}

bool ClipboardBridge::copyEntry(qint64 id)
{
#ifndef LERP_HAVE_DATA_CONTROL
    Q_UNUSED(id);
    return false;
#else
    if (!m_active || !d->worker.isRunning())
        return false;

    const auto it = std::find_if(d->entries.begin(), d->entries.end(),
                                 [id](const Entry &e) { return e.id == id; });
    if (it == d->entries.end())
        return false;

    if (it->kind == QLatin1String("text"))
        return copyText(it->text);

    if (it->kind != QLatin1String("image") || it->path.isEmpty() || m_cacheDir.isEmpty())
        return false;

    const QString clipPrefix = QDir::cleanPath(m_cacheDir + QStringLiteral("/clip")) + QLatin1Char('/');
    const QString cleanPath = QDir::cleanPath(it->path);
    if (!cleanPath.startsWith(clipPrefix))
        return false;
    const QString fileName = cleanPath.mid(clipPrefix.size());
    if (fileName.isEmpty()
        || fileName.contains(QLatin1Char('/'))
        || fileName == QLatin1String(".")
        || fileName == QLatin1String("..")) {
        return false;
    }

    const int clipDirFd = openClipDirNoFollow(m_cacheDir);
    if (clipDirFd < 0)
        return false;
    QByteArray imageBytes;
    const QByteArray fileNameUtf8 = QFile::encodeName(fileName);
    const bool readOk = readBoundedRegularFileAt(clipDirFd, fileNameUtf8.constData(), kMaxImageBytes, &imageBytes);
    ::close(clipDirFd);
    if (!readOk || imageBytes.isEmpty())
        return false;

    const QString primaryMime = it->mime.isEmpty() ? QStringLiteral("image/png") : it->mime;
    QStringList mimeTypes{primaryMime};
    std::shared_ptr<const QByteArray> pngFallback;

    if (primaryMime.compare(QStringLiteral("image/png"), Qt::CaseInsensitive) != 0) {
        QByteArray copy = imageBytes;
        QBuffer headerBuf(&copy);
        QSize headerSize;
        if (headerBuf.open(QIODevice::ReadOnly)) {
            QImageReader reader(&headerBuf);
            headerSize = reader.size();
        }
        if (isAcceptableImageSize(headerSize)) {
            const QImage img = QImage::fromData(imageBytes);
            if (!img.isNull() && isAcceptableImageSize(img.size())) {
                QByteArray pngData;
                QBuffer buf(&pngData);
                if (buf.open(QIODevice::WriteOnly) && img.save(&buf, "PNG") && !pngData.isEmpty()) {
                    pngFallback = std::make_shared<const QByteArray>(std::move(pngData));
                    mimeTypes.append(QStringLiteral("image/png"));
                }
            }
        }
    }

    auto payload = std::make_shared<const QByteArray>(std::move(imageBytes));
    SetSelectionCmd cmd;
    cmd.mimeTypes = std::move(mimeTypes);
    cmd.primaryMime = primaryMime;
    cmd.hash = computeSha256Hex(*payload);
    cmd.payload = std::move(payload);
    cmd.pngFallback = std::move(pngFallback);

    d->worker.submitSelection(std::move(cmd));
    return true;
#endif
}

QString ClipboardBridge::materializeText(qint64 id) const
{
    if (id <= 0)
        return {};

    const auto it = std::find_if(d->entries.begin(), d->entries.end(),
                                 [id](const Entry &e) { return e.id == id; });
    if (it == d->entries.end() || it->kind != QLatin1String("text") || it->text.isEmpty())
        return {};

    const QString baseDir = m_cacheDir.isEmpty() ? defaultCacheDir() : m_cacheDir;
    if (!lerp::core::posix::ensureOwnedDir(baseDir, 0700))
        return {};

    const QString targetPath = QDir::cleanPath(baseDir)
        + QStringLiteral("/open-%1.txt").arg(id);
    if (!writePrivateFileAtomic(targetPath, it->text.toUtf8()))
        return {};
    return targetPath;
}

bool ClipboardBridge::removeEntry(qint64 id)
{
    const auto it = std::find_if(d->entries.begin(), d->entries.end(),
                                 [id](const Entry &e) { return e.id == id; });
    if (it == d->entries.end())
        return false;

    const QString imagePath = it->path;
    d->entries.erase(it);

    if (!imagePath.isEmpty() && !m_cacheDir.isEmpty()) {
        const QString clipPrefix = QDir::cleanPath(m_cacheDir + QStringLiteral("/clip")) + QLatin1Char('/');
        const QString cleanPath = QDir::cleanPath(imagePath);
        if (cleanPath.startsWith(clipPrefix)) {
            const QString fileName = cleanPath.mid(clipPrefix.size());
            if (!fileName.isEmpty()
                && !fileName.contains(QLatin1Char('/'))
                && fileName != QLatin1String(".")
                && fileName != QLatin1String("..")) {
                const int dirFd = openClipDirNoFollow(m_cacheDir);
                if (dirFd >= 0) {
                    const QByteArray fileNameUtf8 = QFile::encodeName(fileName);
                    ::unlinkat(dirFd, fileNameUtf8.constData(), 0);
                    ::close(dirFd);
                }
            }
        }
    }

    saveHistory();
    notifyEntriesChanged();
    return true;
}

void ClipboardBridge::wipe()
{
    const bool hadEntries = !d->entries.empty();
    d->entries.clear();

    if (!m_cacheDir.isEmpty()) {
        const int dirFd = openClipDirNoFollow(m_cacheDir);
        if (dirFd >= 0) {
            DIR *dir = ::fdopendir(dirFd);
            if (!dir) {
                ::close(dirFd);
            } else {
                const int fd = ::dirfd(dir);
                while (struct dirent *ent = ::readdir(dir)) {
                    const char *name = ent->d_name;
                    if (name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0')))
                        continue;
                    struct stat st{};
                    if (::fstatat(fd, name, &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISREG(st.st_mode))
                        ::unlinkat(fd, name, 0);
                }
                ::closedir(dir);
            }
        }

        const int cacheFd = lerp::core::posix::openDirNoFollow(m_cacheDir);
        if (cacheFd >= 0) {
            ::unlinkat(cacheFd, "clip-history.json", 0);
            DIR *cacheDir = ::fdopendir(cacheFd);
            if (!cacheDir) {
                ::close(cacheFd);
            } else {
                const int fd = ::dirfd(cacheDir);
                while (struct dirent *ent = ::readdir(cacheDir)) {
                    const QByteArrayView nameView(ent->d_name);
                    if (!nameView.startsWith("open-") || !nameView.endsWith(".txt"))
                        continue;
                    struct stat st{};
                    if (::fstatat(fd, ent->d_name, &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISREG(st.st_mode))
                        ::unlinkat(fd, ent->d_name, 0);
                }
                ::closedir(cacheDir);
            }
        }
    }

    if (hadEntries)
        notifyEntriesChanged();
}

QVariantMap ClipboardBridge::emojiFontInfo() const
{
    return EmojiData::fontInfo();
}

QVariantList ClipboardBridge::loadEmojiData(const QString &path) const
{
    return EmojiData::load(path);
}

bool ClipboardBridge::shouldIgnoreMimeTypes(const QStringList &mimeTypes)
{
    for (const QString &raw : mimeTypes) {
        const QString base = raw.trimmed().section(QLatin1Char(';'), 0, 0).trimmed().toLower();
        if (base == QLatin1String("x-kde-passwordmanagerhint")
            || base == QLatin1String("application/x-password-manager")
            || base == QLatin1String("x-special/gnome-copied-password")
            || base == QLatin1String("sensitive/plain")
            || base == QLatin1String("x-kde-clipboard-ignored")
            || base == QLatin1String("application/x-copyq-hidden")
            || base == QLatin1String("x-copyq-hidden")
            || base == QLatin1String("application/x-nspasteboard-concealed-type")) {
            return true;
        }
    }
    return false;
}

QString ClipboardBridge::makeTextPreview(const QString &text)
{
    QString out;
    out.reserve(std::min<qsizetype>(text.size(), kPreviewMaxChars + 8));

    bool lastWasSpace = true;
    for (const QChar ch : text) {
        if (ch.isSpace()) {
            if (!lastWasSpace) {
                out.append(QLatin1Char(' '));
                lastWasSpace = true;
            }
            continue;
        }
        if (ch.category() == QChar::Other_Control)
            continue;
        out.append(ch);
        lastWasSpace = false;
        if (out.size() > kPreviewMaxChars)
            break;
    }

    if (out.endsWith(QLatin1Char(' ')))
        out.chop(1);

    if (out.size() > kPreviewMaxChars) {
        qsizetype cut = kPreviewMaxChars - 1;
        if (cut > 0 && out.at(cut - 1).isHighSurrogate())
            --cut;
        out.truncate(cut);
        out.append(QChar(0x2026));
    }
    return out;
}

QVariantList ClipboardBridge::parseEmojiFile(const QString &content)
{
    return EmojiData::parseFile(content);
}

bool ClipboardBridge::loadHistory()
{
    const bool hadEntries = !d->entries.empty();
    d->entries.clear();

    if (m_cacheDir.isEmpty())
        return hadEntries;

    const int cacheDirFd = lerp::core::posix::openDirNoFollow(m_cacheDir);
    if (cacheDirFd < 0)
        return hadEntries;

    QByteArray raw;
    const bool readOk = readBoundedRegularFileAt(cacheDirFd, "clip-history.json", kMaxHistoryJsonBytes, &raw);
    if (!readOk || raw.isEmpty()) {
        ::close(cacheDirFd);
        return hadEntries;
    }

    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        ::close(cacheDirFd);
        return hadEntries;
    }

    const int clipDirFd = lerp::core::posix::openDirNoFollow(cacheDirFd, "clip");
    ::close(cacheDirFd);

    const QJsonObject root = doc.object();
    const qint64 savedNextId = root.value(QStringLiteral("nextId")).toInteger(0);
    const QJsonArray arr = root.value(QStringLiteral("entries")).toArray();

    qint64 maxId = savedNextId;
    const QString clipSubdir = QDir::cleanPath(m_cacheDir + QStringLiteral("/clip"));
    QSet<qint64> seenIds;

    for (const QJsonValue &val : arr) {
        if (!val.isObject())
            continue;
        if (static_cast<int>(d->entries.size()) >= m_maxEntries)
            break;

        const QJsonObject obj = val.toObject();
        const qint64 id = obj.value(QStringLiteral("id")).toInteger(0);
        const QString kind = obj.value(QStringLiteral("kind")).toString();
        if (id <= 0 || seenIds.contains(id)
            || (kind != QLatin1String("text") && kind != QLatin1String("image"))) {
            continue;
        }

        Entry entry;
        entry.id = id;
        entry.ts = obj.value(QStringLiteral("ts")).toInteger(0);
        entry.kind = kind;
        entry.mime = obj.value(QStringLiteral("mime")).toString();
        entry.bytes = obj.value(QStringLiteral("bytes")).toInteger(0);
        entry.hash = obj.value(QStringLiteral("hash")).toString();

        if (kind == QLatin1String("text")) {
            entry.text = obj.value(QStringLiteral("text")).toString();
            if (entry.text.contains(QChar::Null))
                continue;
            const QByteArray utf8 = entry.text.toUtf8();
            if (utf8.isEmpty() || utf8.size() > kMaxTextBytes || utf8.contains('\0'))
                continue;
            entry.preview = makeTextPreview(entry.text);
            if (entry.preview.isEmpty())
                continue;
            entry.bytes = utf8.size();
            if (entry.mime.isEmpty())
                entry.mime = QStringLiteral("text/plain;charset=utf-8");
            if (entry.hash.isEmpty())
                entry.hash = computeSha256Hex(utf8);
        } else {
            if (clipDirFd < 0)
                continue;
            QString ext = obj.value(QStringLiteral("ext")).toString().toLower();
            if (!isSafeImageExt(ext))
                ext = extForImageMime(entry.mime);
            if (!isSafeImageExt(ext))
                continue;

            const QString derivedMime = mimeForSafeImageExt(ext);
            if (derivedMime.isEmpty())
                continue;

            const QString fileName = QString::number(id) + QLatin1Char('.') + ext;
            const QByteArray fileNameUtf8 = QFile::encodeName(fileName);
            struct stat st{};
            if (::fstatat(clipDirFd, fileNameUtf8.constData(), &st, AT_SYMLINK_NOFOLLOW) != 0
                || !S_ISREG(st.st_mode)
                || st.st_size <= 0
                || st.st_size > kMaxImageBytes) {
                continue;
            }

            entry.ext = ext;
            entry.mime = derivedMime;
            entry.path = clipSubdir + QLatin1Char('/') + fileName;
            entry.bytes = static_cast<qint64>(st.st_size);
            entry.dims = obj.value(QStringLiteral("dims")).toString();
        }

        seenIds.insert(id);
        maxId = std::max(maxId, id);
        d->entries.push_back(std::move(entry));
    }

    if (clipDirFd >= 0)
        ::close(clipDirFd);

    m_nextId = std::max(m_nextId, maxId);
    return hadEntries || !d->entries.empty();
}

bool ClipboardBridge::saveHistory() const
{
    if (m_cacheDir.isEmpty())
        return false;
    if (!lerp::core::posix::ensureOwnedDir(m_cacheDir, 0700))
        return false;

    QJsonArray arr;
    for (const Entry &entry : d->entries) {
        QJsonObject obj;
        obj.insert(QStringLiteral("id"), entry.id);
        obj.insert(QStringLiteral("ts"), entry.ts);
        obj.insert(QStringLiteral("kind"), entry.kind);
        obj.insert(QStringLiteral("text"), entry.text);
        obj.insert(QStringLiteral("preview"), entry.preview);
        obj.insert(QStringLiteral("mime"), entry.mime);
        obj.insert(QStringLiteral("bytes"), entry.bytes);
        obj.insert(QStringLiteral("path"), entry.path);
        obj.insert(QStringLiteral("ext"), entry.ext);
        obj.insert(QStringLiteral("dims"), entry.dims);
        obj.insert(QStringLiteral("hash"), entry.hash);
        arr.append(obj);
    }

    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("nextId"), m_nextId);
    root.insert(QStringLiteral("entries"), arr);

    const QByteArray json = QJsonDocument(root).toJson(QJsonDocument::Compact);
    return writePrivateFileAtomic(m_cacheDir + QStringLiteral("/clip-history.json"), json);
}

void ClipboardBridge::pruneEntriesLocked(bool *changed)
{
    if (changed)
        *changed = false;
    if (static_cast<int>(d->entries.size()) <= m_maxEntries)
        return;

    const QString clipPrefix = m_cacheDir.isEmpty()
        ? QString()
        : QDir::cleanPath(m_cacheDir + QStringLiteral("/clip")) + QLatin1Char('/');
    int clipDirFd = -1;
    bool clipDirAttempted = false;

    while (static_cast<int>(d->entries.size()) > m_maxEntries) {
        const Entry &victim = d->entries.back();
        if (!victim.path.isEmpty() && !clipPrefix.isEmpty()) {
            const QString cleanPath = QDir::cleanPath(victim.path);
            if (cleanPath.startsWith(clipPrefix)) {
                const QString fileName = cleanPath.mid(clipPrefix.size());
                if (!fileName.isEmpty()
                    && !fileName.contains(QLatin1Char('/'))
                    && fileName != QLatin1String(".")
                    && fileName != QLatin1String("..")) {
                    if (!clipDirAttempted) {
                        clipDirAttempted = true;
                        clipDirFd = openClipDirNoFollow(m_cacheDir);
                    }
                    if (clipDirFd >= 0) {
                        const QByteArray fileNameUtf8 = QFile::encodeName(fileName);
                        ::unlinkat(clipDirFd, fileNameUtf8.constData(), 0);
                    }
                }
            }
        }
        d->entries.pop_back();
        if (changed)
            *changed = true;
    }

    if (clipDirFd >= 0)
        ::close(clipDirFd);
}

void ClipboardBridge::recordCapturedPayload(const QString &kind, const QString &mime,
                                            const QString &ext, const QByteArray &data,
                                            bool initialSelection)
{
    if (data.isEmpty())
        return;

    QString textValue;
    QString textPreview;
    if (kind == QLatin1String("text")) {
        if (data.size() > kMaxTextBytes || data.contains('\0'))
            return;
        textValue = QString::fromUtf8(data);
        if (textValue.contains(QChar::Null))
            return;
        textPreview = makeTextPreview(textValue);
        if (textPreview.isEmpty())
            return;
    }

    const QString hash = computeSha256Hex(data);
    const qint64 nowTs = QDateTime::currentSecsSinceEpoch();

    auto existing = std::find_if(d->entries.begin(), d->entries.end(),
                                 [&](const Entry &e) {
                                     return e.kind == kind && e.hash == hash;
                                 });
    if (existing != d->entries.end()) {
        if (initialSelection)
            return;

        Entry updated = std::move(*existing);
        d->entries.erase(existing);
        updated.ts = nowTs;

        if (updated.kind == QLatin1String("image") && !updated.path.isEmpty()) {
            const int clipDirFd = openClipDirNoFollow(m_cacheDir);
            bool existsReg = false;
            if (clipDirFd >= 0) {
                const QString fileName = QFileInfo(updated.path).fileName();
                const QByteArray fileNameUtf8 = QFile::encodeName(fileName);
                struct stat st{};
                existsReg = (::fstatat(clipDirFd, fileNameUtf8.constData(), &st, AT_SYMLINK_NOFOLLOW) == 0)
                    && S_ISREG(st.st_mode)
                    && st.st_size > 0
                    && st.st_size <= kMaxImageBytes;
                ::close(clipDirFd);
            }
            if (!existsReg) {
                if (lerp::core::posix::ensureOwnedDir(m_cacheDir, 0700)
                    && lerp::core::posix::ensureOwnedDir(m_cacheDir + QStringLiteral("/clip"), 0700)) {
                    writePrivateFileAtomic(updated.path, data);
                }
            }
        }

        const qint64 id = updated.id;
        d->entries.insert(d->entries.begin(), std::move(updated));
        saveHistory();
        notifyEntriesChanged();
        Q_EMIT entryAdded(id);
        return;
    }

    Entry entry;
    entry.ts = nowTs;
    entry.kind = kind;
    entry.mime = mime;
    entry.bytes = data.size();
    entry.hash = hash;

    if (kind == QLatin1String("text")) {
        entry.id = ++m_nextId;
        entry.text = std::move(textValue);
        entry.preview = std::move(textPreview);
    } else if (kind == QLatin1String("image")) {
        if (data.size() > kMaxImageBytes || !isSafeImageExt(ext))
            return;
        const QSize dims = inspectImageDimensions(data);
        if (!dims.isValid())
            return;

        if (m_cacheDir.isEmpty())
            m_cacheDir = defaultCacheDir();
        const QString clipSubdir = m_cacheDir + QStringLiteral("/clip");
        if (!lerp::core::posix::ensureOwnedDir(m_cacheDir, 0700)
            || !lerp::core::posix::ensureOwnedDir(clipSubdir, 0700)) {
            return;
        }

        const qint64 nextId = m_nextId + 1;
        const QString imgPath = clipSubdir + QLatin1Char('/') + QString::number(nextId) + QLatin1Char('.') + ext;
        if (!writePrivateFileAtomic(imgPath, data))
            return;

        m_nextId = nextId;
        entry.id = nextId;
        entry.ext = ext;
        entry.path = imgPath;
        entry.dims = QStringLiteral("%1x%2").arg(dims.width()).arg(dims.height());
    } else {
        return;
    }

    const qint64 id = entry.id;
    d->entries.insert(d->entries.begin(), std::move(entry));
    pruneEntriesLocked(nullptr);
    saveHistory();
    notifyEntriesChanged();
    Q_EMIT entryAdded(id);
}
