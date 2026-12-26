#include "ConfigStore.h"

#include "Defaults.h"
#include "Schema.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSet>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

Q_LOGGING_CATEGORY(lcConfigStore, "settingscore.configstore")

namespace SettingsCore {
namespace {

constexpr qint64 kMaxJsonBytes = 4 * 1024 * 1024;

QString defaultConfigHome()
{
    const QString env = qEnvironmentVariable("XDG_CONFIG_HOME").trimmed();
    return env.isEmpty() ? (QDir::homePath() + QStringLiteral("/.config")) : env;
}

QString defaultStateHome()
{
    const QString env = qEnvironmentVariable("XDG_STATE_HOME").trimmed();
    return env.isEmpty() ? (QDir::homePath() + QStringLiteral("/.local/state")) : env;
}

QString defaultCacheHome()
{
    const QString env = qEnvironmentVariable("XDG_CACHE_HOME").trimmed();
    return env.isEmpty() ? (QDir::homePath() + QStringLiteral("/.cache")) : env;
}

bool variantsEqual(const QVariant &a, const QVariant &b)
{
    return QJsonValue::fromVariant(a) == QJsonValue::fromVariant(b);
}

bool readFileNoFollowBounded(const QString &path, QByteArray *bytesOut,
                             QString *errorOut, bool *existsOut = nullptr)
{
    if (errorOut)
        errorOut->clear();
    if (existsOut)
        *existsOut = false;

    const QByteArray enc = QFile::encodeName(path);
    const int fd = ::open(enc.constData(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        if (errno == ENOENT)
            return false;
        if (existsOut)
            *existsOut = true;
        if (errorOut)
            *errorOut = QStringLiteral("cannot open %1: %2")
                            .arg(path, QString::fromLocal8Bit(std::strerror(errno)));
        return false;
    }

    if (existsOut)
        *existsOut = true;

    struct stat st{};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        ::close(fd);
        if (errorOut)
            *errorOut = QStringLiteral("%1 is not a regular file").arg(path);
        return false;
    }
    if (st.st_size > kMaxJsonBytes) {
        ::close(fd);
        if (errorOut)
            *errorOut = QStringLiteral("%1 exceeds 4 MiB limit").arg(path);
        return false;
    }

    QByteArray buf;
    buf.reserve(static_cast<qsizetype>(std::min<off_t>(st.st_size, kMaxJsonBytes)));
    char chunk[16384];
    while (true) {
        const ssize_t n = ::read(fd, chunk, sizeof(chunk));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            ::close(fd);
            if (errorOut)
                *errorOut = QStringLiteral("read error on %1: %2")
                                .arg(path, QString::fromLocal8Bit(std::strerror(errno)));
            return false;
        }
        if (n == 0)
            break;
        if (buf.size() + n > kMaxJsonBytes) {
            ::close(fd);
            if (errorOut)
                *errorOut = QStringLiteral("%1 exceeds 4 MiB limit").arg(path);
            return false;
        }
        buf.append(chunk, static_cast<qsizetype>(n));
    }
    ::close(fd);
    if (bytesOut)
        *bytesOut = std::move(buf);
    return true;
}

bool readJsonFile(const QString &path, QJsonObject *out, QByteArray *rawOut,
                  QString *errorOut, bool *existsOut = nullptr)
{
    QByteArray bytes;
    if (!readFileNoFollowBounded(path, &bytes, errorOut, existsOut))
        return false;

    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        if (errorOut) {
            *errorOut = pe.error != QJsonParseError::NoError
                            ? QStringLiteral("%1 (offset %2)").arg(pe.errorString()).arg(pe.offset)
                            : QStringLiteral("JSON root must be an object");
        }
        return false;
    }
    if (out)
        *out = doc.object();
    if (rawOut)
        *rawOut = std::move(bytes);
    return true;
}

// Symlink-safe, O_CREAT|O_EXCL atomic writer with symmetric 4 MiB cap and atomic permissions.
bool writeJsonAtomicNoFollow(const QString &path, const QJsonObject &obj, mode_t mode,
                             QByteArray *writtenOut, QString *errorOut)
{
    const QByteArray bytes = QJsonDocument(obj).toJson(QJsonDocument::Indented);
    if (bytes.size() > kMaxJsonBytes) {
        if (errorOut)
            *errorOut = QStringLiteral("%1 exceeds 4 MiB write limit").arg(path);
        return false;
    }

    const QFileInfo fi(path);
    const QString dirPath = fi.absolutePath();
    const QByteArray baseName = QFile::encodeName(fi.fileName());
    if (baseName.isEmpty() || baseName == "." || baseName == "..") {
        if (errorOut)
            *errorOut = QStringLiteral("invalid target filename %1").arg(path);
        return false;
    }

    if (!QDir().mkpath(dirPath)) {
        if (errorOut)
            *errorOut = QStringLiteral("cannot create directory %1").arg(dirPath);
        return false;
    }

    const QByteArray dirEnc = QFile::encodeName(dirPath);
    const int dirFd = ::open(dirEnc.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (dirFd < 0) {
        if (errorOut)
            *errorOut = QStringLiteral("refusing unsafe directory %1: %2")
                            .arg(dirPath, QString::fromLocal8Bit(std::strerror(errno)));
        return false;
    }

    // Refuse overwriting an existing symlink or non-regular file (anti-confused-deputy).
    struct stat targetSt{};
    if (::fstatat(dirFd, baseName.constData(), &targetSt, AT_SYMLINK_NOFOLLOW) == 0) {
        if (!S_ISREG(targetSt.st_mode)) {
            ::close(dirFd);
            if (errorOut)
                *errorOut = QStringLiteral("refusing to replace non-regular/symlink %1").arg(path);
            return false;
        }
    } else if (errno != ENOENT) {
        const int savedErr = errno;
        ::close(dirFd);
        if (errorOut)
            *errorOut = QStringLiteral("fstatat failed on %1: %2")
                            .arg(path, QString::fromLocal8Bit(std::strerror(savedErr)));
        return false;
    }

    // Create exclusive temp file with random suffix inside dirFd.
    int tmpFd = -1;
    QByteArray tmpName;
    for (int attempt = 0; attempt < 16; ++attempt) {
        const quint64 rnd = QRandomGenerator::system()->generate64();
        tmpName = QByteArrayLiteral(".") + baseName + QByteArrayLiteral(".tmp.")
                  + QByteArray::number(static_cast<qulonglong>(rnd), 16);
        tmpFd = ::openat(dirFd, tmpName.constData(),
                         O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, mode);
        if (tmpFd >= 0)
            break;
        if (errno != EEXIST)
            break;
    }
    if (tmpFd < 0) {
        const int savedErr = errno;
        ::close(dirFd);
        if (errorOut)
            *errorOut = QStringLiteral("cannot create temp file for %1: %2")
                            .arg(path, QString::fromLocal8Bit(std::strerror(savedErr)));
        return false;
    }

    bool ok = (::fchmod(tmpFd, mode) == 0);
    qsizetype written = 0;
    while (ok && written < bytes.size()) {
        const ssize_t n = ::write(tmpFd, bytes.constData() + written,
                                  static_cast<size_t>(bytes.size() - written));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            ok = false;
            break;
        }
        written += static_cast<qsizetype>(n);
    }
    if (ok && ::fsync(tmpFd) != 0)
        ok = false;
    if (::close(tmpFd) != 0)
        ok = false;

    if (!ok || ::renameat(dirFd, tmpName.constData(), dirFd, baseName.constData()) != 0) {
        const int savedErr = errno;
        ::unlinkat(dirFd, tmpName.constData(), 0);
        ::close(dirFd);
        if (errorOut)
            *errorOut = QStringLiteral("atomic commit failed for %1: %2")
                            .arg(path, QString::fromLocal8Bit(std::strerror(savedErr)));
        return false;
    }

    (void)::fsync(dirFd);
    ::close(dirFd);
    if (writtenOut)
        *writtenOut = bytes;
    return true;
}

QString ephemeralSectionForStateKey(const QString &key)
{
    if (key == QLatin1String("emojiRecent"))
        return QStringLiteral("spotlight");
    if (key == QLatin1String("wallpaperFavs") || key == QLatin1String("wpRestorePath"))
        return QStringLiteral("bar");
    return {};
}

bool isEphemeralKey(const QString &section, const QString &key)
{
    return !section.isEmpty() && ephemeralSectionForStateKey(key) == section;
}

QVariantMap mergeNestedMap(const QString &section, const QString &prefix,
                           const QVariantMap &defaults, const QVariantMap &current,
                           const QVariantMap &incoming, bool *okOut, QString *errOut = nullptr)
{
    QVariantMap out = current.isEmpty() ? defaults : current;
    bool allOk = true;
    for (auto it = incoming.cbegin(); it != incoming.cend(); ++it) {
        const QString path = prefix.isEmpty() ? it.key()
                                              : (prefix + QLatin1Char('.') + it.key());
        if (defaults.value(it.key()).typeId() == QMetaType::QVariantMap
            && it.value().typeId() == QMetaType::QVariantMap) {
            bool subOk = true;
            out.insert(it.key(),
                       mergeNestedMap(section, path, defaults.value(it.key()).toMap(),
                                      out.value(it.key()).toMap(), it.value().toMap(),
                                      &subOk, errOut));
            if (!subOk)
                allOk = false;
            continue;
        }
        const QVariant fb = out.contains(it.key()) ? out.value(it.key()) : defaults.value(it.key());
        const Schema::Result res = Schema::instance().coerce(section, path, it.value(), fb);
        if (res.ok) {
            out.insert(it.key(), res.value);
        } else {
            allOk = false;
            if (errOut && errOut->isEmpty())
                *errOut = res.message;
        }
    }
    if (okOut)
        *okOut = allOk;
    return out;
}

QVariantMap buildThemeSnapshot(const QVariantMap &app, const QVariantMap &glass,
                               const QVariantMap &bar)
{
    QVariantMap snap;
    snap.insert(QStringLiteral("dark"), app.value(QStringLiteral("darkMode"), true).toBool());
    snap.insert(QStringLiteral("appearanceMode"), app.value(QStringLiteral("appearanceMode"), QStringLiteral("dark")));
    snap.insert(QStringLiteral("accent"), app.value(QStringLiteral("accent"), QString()));
    snap.insert(QStringLiteral("accentMode"), app.value(QStringLiteral("accentMode"), QStringLiteral("multicolor")));
    snap.insert(QStringLiteral("highlightColor"), app.value(QStringLiteral("highlightColor"), QStringLiteral("auto")));
    snap.insert(QStringLiteral("variant"), app.value(QStringLiteral("variant"), QStringLiteral("mac")));
    snap.insert(QStringLiteral("trafficLights"), app.value(QStringLiteral("trafficLights"), QStringLiteral("liquid")));
    snap.insert(QStringLiteral("iconStyle"), app.value(QStringLiteral("iconStyle"), QStringLiteral("default")));
    snap.insert(QStringLiteral("highContrast"), app.value(QStringLiteral("highContrast"), false).toBool());
    snap.insert(QStringLiteral("autoContrast"), app.value(QStringLiteral("autoContrast"), true).toBool());
    snap.insert(QStringLiteral("reduceMotion"), app.value(QStringLiteral("reduceMotion"), false).toBool());
    snap.insert(QStringLiteral("fontSans"), app.value(QStringLiteral("fontFamily"), QStringLiteral("Inter")));
    snap.insert(QStringLiteral("fontSerif"), app.value(QStringLiteral("serifFontFamily"), QStringLiteral("Noto Serif")));
    snap.insert(QStringLiteral("fontMono"), app.value(QStringLiteral("monoFontFamily"), QStringLiteral("JetBrains Mono")));
    snap.insert(QStringLiteral("iconTheme"), app.value(QStringLiteral("iconTheme"), QString()));
    snap.insert(QStringLiteral("cursorTheme"), app.value(QStringLiteral("cursorTheme"), QString()));
    snap.insert(QStringLiteral("cursorSize"), app.value(QStringLiteral("cursorSize"), 24).toInt());
    snap.insert(QStringLiteral("uiScaleAuto"), app.value(QStringLiteral("uiScaleAuto"), true).toBool());
    snap.insert(QStringLiteral("uiScale"), app.value(QStringLiteral("uiScaleManual"), 1.0).toDouble());
    snap.insert(QStringLiteral("glassEnabled"), glass.value(QStringLiteral("enabled"), true).toBool());
    snap.insert(QStringLiteral("glassStyle"), glass.value(QStringLiteral("style"), QStringLiteral("liquid")));
    snap.insert(QStringLiteral("glassBlurEnabled"), glass.value(QStringLiteral("blurEnabled"), true).toBool());
    snap.insert(QStringLiteral("reduceTransparency"), glass.value(QStringLiteral("reduceTransparency"), false).toBool());
    snap.insert(QStringLiteral("glassOpacity"), glass.value(QStringLiteral("opacity"), 0.42).toDouble());
    snap.insert(QStringLiteral("glassTint"), glass.value(QStringLiteral("tintColor"), QStringLiteral("auto")));
    snap.insert(QStringLiteral("glassBlurPx"), glass.value(QStringLiteral("blur"), 5).toDouble());
    snap.insert(QStringLiteral("wallpaperPath"), bar.value(QStringLiteral("wallpaperPath"), QString()));
    return snap;
}

QString nearestExistingDir(const QString &filePath)
{
    QDir d(QFileInfo(filePath).absolutePath());
    while (!d.exists()) {
        const QString prev = d.absolutePath();
        if (!d.cdUp() || d.absolutePath() == prev)
            return {};
    }
    return d.absolutePath();
}

} // namespace

QString defaultAdminBusSocketPath()
{
    const QString override = qEnvironmentVariable("LERP_SETTINGS_ADMIN_BUS").trimmed();
    if (!override.isEmpty())
        return override;
    QString rt = qEnvironmentVariable("XDG_RUNTIME_DIR").trimmed();
    if (rt.isEmpty())
        rt = QStringLiteral("/run/user/%1").arg(::geteuid());
    return rt + QStringLiteral("/lerp-admin/bus");
}

QString defaultAdminTokenPath(const QString &busPath)
{
    const QString bp = busPath.isEmpty() ? defaultAdminBusSocketPath() : busPath;
    return bp + QStringLiteral(".token");
}

QString defaultThemeCachePath()
{
    return defaultCacheHome() + QStringLiteral("/lerp/theme.json");
}

bool ConfigStore::isVisualMirroredKey(const QString &key)
{
    static const QSet<QString> kKeys = {
        QStringLiteral("darkMode"),        QStringLiteral("appearanceMode"),
        QStringLiteral("accent"),          QStringLiteral("fontFamily"),
        QStringLiteral("serifFontFamily"), QStringLiteral("monoFontFamily"),
        QStringLiteral("iconTheme"),       QStringLiteral("cursorTheme"),
        QStringLiteral("cursorSize"),      QStringLiteral("uiScaleAuto"),
        QStringLiteral("uiScaleManual"),   QStringLiteral("reduceMotion"),
        QStringLiteral("autoContrast"),    QStringLiteral("highContrast"),
    };
    return kKeys.contains(key);
}

bool ConfigStore::isValidSafeId(const QString &id)
{
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$"));
    return re.match(id).hasMatch() && !id.contains(QStringLiteral(".."));
}

ConfigStore::ConfigStore(QObject *parent)
    : ConfigStore(defaultConfigHome(), defaultStateHome(), defaultCacheHome(), parent)
{
}

ConfigStore::ConfigStore(QString configHome, QString stateHome, QString cacheHome, QObject *parent)
    : QObject(parent)
    , m_configHome(std::move(configHome))
    , m_stateHome(std::move(stateHome))
    , m_cacheHome(std::move(cacheHome))
{
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, &ConfigStore::onWatchedPathChanged);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &ConfigStore::onWatchedPathChanged);
}

void ConfigStore::initialize()
{
    for (const QString &sec : Defaults::instance().sections())
        m_values.insert(sec, Defaults::instance().section(sec));

    loadConfigFromDisk(true);
    loadStateFromDisk(true);
    writeThemeCacheAtomic();
    updateWatches();
}

QString ConfigStore::configPath() const { return m_configHome + QStringLiteral("/lerp/config.json"); }
QString ConfigStore::statePath() const { return m_stateHome + QStringLiteral("/lerp/state.json"); }
QString ConfigStore::displaysPath() const { return m_stateHome + QStringLiteral("/lerp/displays.json"); }
QString ConfigStore::themeCachePath() const { return m_cacheHome + QStringLiteral("/lerp/theme.json"); }

QString ConfigStore::monitorOverridePath(const QString &screenName) const
{
    if (!isValidSafeId(screenName))
        return {};
    return m_configHome + QStringLiteral("/lerp/monitors/") + screenName
           + QStringLiteral("/overrides.json");
}

int ConfigStore::schemaVersion() const { return Defaults::instance().schemaVersion(); }
bool ConfigStore::writeBlocked() const { return m_configFileState == FileState::Invalid; }
QString ConfigStore::lastError() const { return m_lastError; }
bool ConfigStore::knownSection(const QString &section) const { return Defaults::instance().contains(section); }

void ConfigStore::loadConfigFromDisk(bool initial)
{
    QJsonObject raw;
    QByteArray bytes;
    QString err;
    bool exists = false;
    const bool parsed = readJsonFile(configPath(), &raw, &bytes, &err, &exists);
    if (!parsed) {
        if (exists) {
            m_configFileState = FileState::Invalid;
            m_lastError = err;
            qCWarning(lcConfigStore) << "config.json parse error (writes blocked):" << err;
            return;
        }
        const bool hadPrior = (m_configFileState != FileState::Missing);
        m_configFileState = FileState::Missing;
        m_lastError.clear();
        m_lastConfigBytes.clear();
        if (initial || !hadPrior)
            return;
    } else {
        const int ver = raw.value(QStringLiteral("_version")).toInt(schemaVersion());
        if (ver > schemaVersion()) {
            m_configFileState = FileState::Invalid;
            m_lastError = QStringLiteral("config.json _version %1 > supported %2")
                              .arg(ver)
                              .arg(schemaVersion());
            qCWarning(lcConfigStore) << m_lastError;
        } else {
            m_configFileState = FileState::Valid;
            m_lastError.clear();
        }
        m_lastConfigBytes = bytes;
    }

    const QVariantMap prevTheme = themeSnapshot();
    QHash<QString, QVariantMap> prevSections;
    if (!initial) {
        for (const QString &sec : Defaults::instance().sections())
            prevSections.insert(sec, section(sec));
    }

    m_quarantine.clear();
    m_unknownTopLevel = QJsonObject();
    for (const QString &sec : Defaults::instance().sections())
        m_values.insert(sec, Defaults::instance().section(sec));

    if (parsed) {
        // Preserve unknown top-level sections/keys verbatim across saves.
        for (auto it = raw.constBegin(); it != raw.constEnd(); ++it) {
            if (it.key() != QLatin1String("_version") && !knownSection(it.key()))
                m_unknownTopLevel.insert(it.key(), it.value());
        }

        // Apply appearance LAST so canonical appearance.* wins over any legacy bar.* mirror.
        QStringList order = Defaults::instance().sections();
        if (order.removeOne(QStringLiteral("appearance")))
            order.append(QStringLiteral("appearance"));

        for (const QString &sec : order) {
            if (!raw.value(sec).isObject())
                continue;
            applyValidatedSection(sec, raw.value(sec).toObject().toVariantMap(),
                                  nullptr, nullptr, nullptr, nullptr, true);
        }
    }

    if (initial)
        return;

    QList<ChangeEntry> diff;
    for (const QString &sec : Defaults::instance().sections()) {
        const QVariantMap oldSec = prevSections.value(sec);
        const QVariantMap newSec = section(sec);
        for (auto it = newSec.cbegin(); it != newSec.cend(); ++it) {
            if (isEphemeralKey(sec, it.key()))
                continue;
            if (!variantsEqual(oldSec.value(it.key()), it.value()))
                diff.append({sec, it.key(), it.value()});
        }
    }
    if (!diff.isEmpty()) {
        ++m_revision;
        writeThemeCacheAtomic();
        emitDeltas(diff, prevTheme);
    }
}

void ConfigStore::emitEphemeralStateDiff(const QJsonObject &prevState)
{
    static const QStringList kEphemeralKeys = {
        QStringLiteral("emojiRecent"),
        QStringLiteral("wallpaperFavs"),
        QStringLiteral("wpRestorePath"),
    };
    QList<ChangeEntry> ephChanges;
    for (const QString &k : kEphemeralKeys) {
        const QString sec = ephemeralSectionForStateKey(k);
        const QVariant defVal = Defaults::instance().section(sec).value(k);
        const QVariant oldV = prevState.contains(k) ? prevState.value(k).toVariant() : defVal;
        const QVariant newV = m_state.contains(k) ? m_state.value(k).toVariant() : defVal;
        if (!variantsEqual(oldV, newV))
            ephChanges.append({sec, k, newV});
    }
    if (!ephChanges.isEmpty())
        emit valuesChanged(ephChanges);
}

void ConfigStore::loadStateFromDisk(bool initial)
{
    QJsonObject raw;
    QByteArray bytes;
    QString err;
    bool exists = false;
    if (!readJsonFile(statePath(), &raw, &bytes, &err, &exists)) {
        if (exists) {
            m_stateFileState = FileState::Invalid;
            qCWarning(lcConfigStore) << "state.json parse error:" << err;
            return;
        }
        const bool hadPrior = (m_stateFileState != FileState::Missing);
        m_stateFileState = FileState::Missing;
        m_lastStateBytes.clear();
        if (!initial && hadPrior && !m_state.isEmpty()) {
            const QJsonObject prevState = m_state;
            m_state = QJsonObject();
            emitEphemeralStateDiff(prevState);
            emit stateChanged(m_state);
        }
        return;
    }

    const int ver = raw.value(QStringLiteral("_version")).toInt(schemaVersion());
    m_stateFileState = (ver > schemaVersion()) ? FileState::Invalid : FileState::Valid;
    m_lastStateBytes = bytes;
    QJsonObject sanitized = raw;
    for (auto it = raw.constBegin(); it != raw.constEnd(); ++it) {
        const QString sec = ephemeralSectionForStateKey(it.key());
        if (sec.isEmpty())
            continue;
        const QVariant fallback = Defaults::instance().section(sec).value(it.key());
        const Schema::Result res =
            Schema::instance().coerce(sec, it.key(), it.value().toVariant(), fallback);
        if (res.ok)
            sanitized.insert(it.key(), QJsonValue::fromVariant(res.value));
        else
            sanitized.remove(it.key());
    }
    if (sanitized != m_state) {
        const QJsonObject prevState = m_state;
        m_state = sanitized;
        if (!initial) {
            ++m_revision;
            emitEphemeralStateDiff(prevState);
            emit stateChanged(m_state);
        }
    }
}

void ConfigStore::refreshConfigIfStaleOnDisk()
{
    QByteArray bytes;
    QString err;
    bool exists = false;
    const bool ok = readFileNoFollowBounded(configPath(), &bytes, &err, &exists);
    if (!ok) {
        if (exists) {
            // File became unreadable / symlink / oversized since last check.
            m_configFileState = FileState::Invalid;
            m_lastError = err;
            return;
        }
        if (m_configFileState != FileState::Missing)
            loadConfigFromDisk(false);
        return;
    }
    if (m_configFileState != FileState::Valid || bytes != m_lastConfigBytes)
        loadConfigFromDisk(false);
}

void ConfigStore::refreshStateIfStaleOnDisk()
{
    QByteArray bytes;
    QString err;
    bool exists = false;
    const bool ok = readFileNoFollowBounded(statePath(), &bytes, &err, &exists);
    if (!ok) {
        if (exists) {
            m_stateFileState = FileState::Invalid;
            return;
        }
        if (m_stateFileState != FileState::Missing)
            loadStateFromDisk(false);
        return;
    }
    if (m_stateFileState != FileState::Valid || bytes != m_lastStateBytes)
        loadStateFromDisk(false);
}

void ConfigStore::updateWatches()
{
    if (!m_watcher.files().isEmpty())
        m_watcher.removePaths(m_watcher.files());
    if (!m_watcher.directories().isEmpty())
        m_watcher.removePaths(m_watcher.directories());

    auto watchPath = [this](const QString &filePath) {
        if (QFileInfo::exists(filePath))
            m_watcher.addPath(filePath);
        const QString dir = nearestExistingDir(filePath);
        if (!dir.isEmpty())
            m_watcher.addPath(dir);
    };
    watchPath(configPath());
    watchPath(statePath());
}

void ConfigStore::onWatchedPathChanged()
{
    updateWatches();
    refreshConfigIfStaleOnDisk();
    refreshStateIfStaleOnDisk();
}

QVariant ConfigStore::get(const QString &section, const QString &key) const
{
    if (isEphemeralKey(section, key)) {
        if (m_state.contains(key))
            return m_state.value(key).toVariant();
        return Defaults::instance().section(section).value(key);
    }
    if (section == QLatin1String("bar") && isVisualMirroredKey(key))
        return m_values.value(QStringLiteral("appearance")).value(key);
    if (section == QLatin1String("bar") && key == QLatin1String("wallpaperCmd"))
        return m_values.value(QStringLiteral("system")).value(key);
    if (m_values.contains(section) && m_values.value(section).contains(key))
        return m_values.value(section).value(key);
    return m_quarantine.value(section).value(key);
}

QVariantMap ConfigStore::section(const QString &section) const
{
    QVariantMap out = m_values.value(section);
    if (section == QLatin1String("bar")) {
        const QVariantMap app = m_values.value(QStringLiteral("appearance"));
        for (auto it = app.cbegin(); it != app.cend(); ++it) {
            if (isVisualMirroredKey(it.key()))
                out.insert(it.key(), it.value());
        }
        const QVariantMap sys = m_values.value(QStringLiteral("system"));
        if (sys.contains(QStringLiteral("wallpaperCmd")))
            out.insert(QStringLiteral("wallpaperCmd"), sys.value(QStringLiteral("wallpaperCmd")));
        if (m_state.contains(QStringLiteral("wallpaperFavs")))
            out.insert(QStringLiteral("wallpaperFavs"), m_state.value(QStringLiteral("wallpaperFavs")).toVariant());
        if (m_state.contains(QStringLiteral("wpRestorePath")))
            out.insert(QStringLiteral("wpRestorePath"), m_state.value(QStringLiteral("wpRestorePath")).toVariant());
    } else if (section == QLatin1String("spotlight")) {
        if (m_state.contains(QStringLiteral("emojiRecent")))
            out.insert(QStringLiteral("emojiRecent"), m_state.value(QStringLiteral("emojiRecent")).toVariant());
    }
    return out;
}

QJsonObject ConfigStore::allSections() const
{
    QJsonObject root;
    for (const QString &sec : Defaults::instance().sections())
        root.insert(sec, QJsonObject::fromVariantMap(section(sec)));
    return root;
}

QVariantMap ConfigStore::effectiveForScreen(const QString &sec, const QString &screenName) const
{
    QVariantMap out = section(sec);
    const QString path = monitorOverridePath(screenName);
    if (path.isEmpty())
        return out;

    QJsonObject raw;
    if (!readJsonFile(path, &raw, nullptr, nullptr))
        return out;

    const QJsonObject secObj = raw.value(sec).toObject();
    for (auto it = secObj.constBegin(); it != secObj.constEnd(); ++it) {
        if (Schema::instance().isGlobalOnly(sec, it.key()))
            continue;
        const Schema::Result res =
            Schema::instance().coerce(sec, it.key(), it.value().toVariant(), out.value(it.key()));
        if (res.ok)
            out.insert(it.key(), res.value);
    }
    return out;
}

QVariantMap ConfigStore::themeSnapshot() const
{
    return buildThemeSnapshot(m_values.value(QStringLiteral("appearance")),
                              m_values.value(QStringLiteral("glass")),
                              m_values.value(QStringLiteral("bar")));
}

bool ConfigStore::validateSectionPatch(const QString &section, const QVariantMap &values,
                                       QString *errorOut) const
{
    if (!knownSection(section) || values.isEmpty()) {
        if (errorOut)
            *errorOut = QStringLiteral("unknown section or empty patch: %1").arg(section);
        return false;
    }

    const QVariantMap defs = Defaults::instance().section(section);
    const QVariantMap cur = this->section(section);

    for (auto it = values.cbegin(); it != values.cend(); ++it) {
        const QString &key = it.key();
        if (isEphemeralKey(section, key)) {
            if (m_stateFileState == FileState::Invalid) {
                if (errorOut)
                    *errorOut = QStringLiteral("state.json is write-blocked due to parse/version error");
                return false;
            }
            const QVariant fb = m_state.contains(key) ? m_state.value(key).toVariant()
                                                      : defs.value(key);
            const Schema::Result res = Schema::instance().coerce(section, key, it.value(), fb);
            if (!res.ok) {
                if (errorOut)
                    *errorOut = res.message;
                return false;
            }
            continue;
        }
        if (m_configFileState == FileState::Invalid) {
            if (errorOut)
                *errorOut = m_lastError.isEmpty()
                                ? QStringLiteral("config.json is write-blocked")
                                : m_lastError;
            return false;
        }
        if (section == QLatin1String("bar") && key == QLatin1String("wallpaperCmd")) {
            const Schema::Result res = Schema::instance().coerce(
                QStringLiteral("system"), key, it.value(),
                m_values.value(QStringLiteral("system")).value(key));
            if (!res.ok) {
                if (errorOut)
                    *errorOut = res.message;
                return false;
            }
            continue;
        }
        if (!Schema::instance().knows(section, key)) {
            if (errorOut)
                *errorOut = QStringLiteral("unknown key %1.%2").arg(section, key);
            return false;
        }
        const QVariant fb = cur.contains(key) ? cur.value(key) : defs.value(key);
        if (defs.value(key).typeId() == QMetaType::QVariantMap
            && it.value().typeId() == QMetaType::QVariantMap) {
            bool ok = true;
            (void)mergeNestedMap(section, key, defs.value(key).toMap(), cur.value(key).toMap(),
                                 it.value().toMap(), &ok, errorOut);
            if (!ok)
                return false;
        } else {
            const Schema::Result res = Schema::instance().coerce(section, key, it.value(), fb);
            if (!res.ok) {
                if (errorOut)
                    *errorOut = res.message;
                return false;
            }
        }
    }
    return true;
}

void ConfigStore::applyValidatedSection(const QString &section, const QVariantMap &values,
                                        QList<ChangeEntry> *changes, QJsonObject *appliedSec,
                                        bool *touchedConfig, bool *touchedState, bool isHydration)
{
    const QVariantMap defs = Defaults::instance().section(section);

    for (auto it = values.cbegin(); it != values.cend(); ++it) {
        const QString &key = it.key();
        if (isEphemeralKey(section, key)) {
            const QVariant fb = m_state.contains(key) ? m_state.value(key).toVariant()
                                                      : defs.value(key);
            const Schema::Result res = Schema::instance().coerce(section, key, it.value(), fb);
            if (!res.ok)
                continue;
            const QVariant val = res.value;
            if (appliedSec)
                appliedSec->insert(key, QJsonValue::fromVariant(val));
            if (isHydration)
                continue;
            if (!variantsEqual(fb, val)) {
                m_state.insert(QStringLiteral("_version"), schemaVersion());
                m_state.insert(key, QJsonValue::fromVariant(val));
                if (touchedState)
                    *touchedState = true;
                if (changes)
                    changes->append({section, key, val});
            }
            continue;
        }
        if (section == QLatin1String("bar") && key == QLatin1String("wallpaperCmd")) {
            const Schema::Result res = Schema::instance().coerce(
                QStringLiteral("system"), key, it.value(),
                m_values.value(QStringLiteral("system")).value(key));
            if (!res.ok)
                continue;
            const QVariant val = res.value;
            if (appliedSec)
                appliedSec->insert(key, QJsonValue::fromVariant(val));
            if (!variantsEqual(m_values[QStringLiteral("system")].value(key), val)) {
                m_values[QStringLiteral("system")].insert(key, val);
                if (touchedConfig)
                    *touchedConfig = true;
                if (changes) {
                    changes->append({QStringLiteral("system"), key, val});
                    changes->append({QStringLiteral("bar"), key, val});
                }
            }
            continue;
        }
        if (!Schema::instance().knows(section, key)) {
            if (isHydration)
                m_quarantine[section].insert(key, it.value());
            continue;
        }

        // Canonical owner for mirrored visual keys is always `appearance`.
        const bool isMirrored =
            (section == QLatin1String("appearance") || section == QLatin1String("bar"))
            && isVisualMirroredKey(key);
        const QString canonicalSec = isMirrored ? QStringLiteral("appearance") : section;
        QVariantMap &targetMap = m_values[canonicalSec];

        QVariant coerced;
        const QVariant fb = targetMap.contains(key) ? targetMap.value(key) : defs.value(key);
        if (defs.value(key).typeId() == QMetaType::QVariantMap
            && it.value().typeId() == QMetaType::QVariantMap) {
            bool ok = true;
            coerced = mergeNestedMap(section, key, defs.value(key).toMap(), targetMap.value(key).toMap(),
                                     it.value().toMap(), &ok);
            if (!ok)
                continue;
        } else {
            const Schema::Result res = Schema::instance().coerce(section, key, it.value(), fb);
            if (!res.ok)
                continue;
            coerced = res.value;
        }

        if (appliedSec)
            appliedSec->insert(key, QJsonValue::fromVariant(coerced));

        const bool changed = !variantsEqual(targetMap.value(key), coerced);
        targetMap.insert(key, coerced);
        if (changed && touchedConfig)
            *touchedConfig = true;

        if (isMirrored) {
            if (changed && changes) {
                changes->append({QStringLiteral("appearance"), key, coerced});
                changes->append({QStringLiteral("bar"), key, coerced});
            }
            continue;
        }
        if (section == QLatin1String("system") && key == QLatin1String("wallpaperCmd")) {
            if (changed && changes) {
                changes->append({QStringLiteral("system"), key, coerced});
                changes->append({QStringLiteral("bar"), key, coerced});
            }
            continue;
        }

        if (changed && changes)
            changes->append({section, key, coerced});
    }
}

bool ConfigStore::saveConfigAtomic(QString *errorOut)
{
    if (m_configFileState == FileState::Invalid) {
        if (errorOut)
            *errorOut = m_lastError;
        return false;
    }

    QJsonObject root = m_unknownTopLevel;
    root.insert(QStringLiteral("_version"), schemaVersion());
    for (const QString &sec : Defaults::instance().sections()) {
        QJsonObject obj = QJsonObject::fromVariantMap(m_values.value(sec));
        const QVariantMap q = m_quarantine.value(sec);
        for (auto it = q.cbegin(); it != q.cend(); ++it)
            obj.insert(it.key(), QJsonValue::fromVariant(it.value()));
        if (sec == QLatin1String("bar")) {
            // Persist each preference once: visual mirrors belong to `appearance`,
            // wallpaperCmd belongs to `system`, ephemeral keys belong to `state.json`.
            for (const QString &k : obj.keys()) {
                if (isVisualMirroredKey(k) || k == QLatin1String("wallpaperCmd")
                    || isEphemeralKey(sec, k)) {
                    obj.remove(k);
                }
            }
        } else if (sec == QLatin1String("spotlight")) {
            obj.remove(QStringLiteral("emojiRecent"));
        }
        root.insert(sec, obj);
    }

    if (!writeJsonAtomicNoFollow(configPath(), root, 0644, &m_lastConfigBytes, errorOut))
        return false;
    m_configFileState = FileState::Valid;
    writeThemeCacheAtomic();
    updateWatches();
    return true;
}

bool ConfigStore::saveStateAtomic(QString *errorOut)
{
    if (m_stateFileState == FileState::Invalid) {
        if (errorOut)
            *errorOut = QStringLiteral("state.json is write-blocked");
        return false;
    }
    m_state.insert(QStringLiteral("_version"), schemaVersion());
    if (!writeJsonAtomicNoFollow(statePath(), m_state, 0600, &m_lastStateBytes, errorOut))
        return false;
    m_stateFileState = FileState::Valid;
    updateWatches();
    return true;
}

void ConfigStore::writeThemeCacheAtomic()
{
    const QJsonObject cache = QJsonObject::fromVariantMap(themeSnapshot());
    QString err;
    if (!writeJsonAtomicNoFollow(themeCachePath(), cache, 0644, nullptr, &err))
        qCWarning(lcConfigStore) << "failed to update theme cache:" << err;
}

void ConfigStore::emitDeltas(const QList<ChangeEntry> &changes, const QVariantMap &prevTheme)
{
    if (changes.isEmpty())
        return;

    emit valuesChanged(changes);

    const QVariantMap nextTheme = themeSnapshot();
    QVariantMap themeDelta;
    for (auto it = nextTheme.cbegin(); it != nextTheme.cend(); ++it) {
        if (!variantsEqual(prevTheme.value(it.key()), it.value()))
            themeDelta.insert(it.key(), it.value());
    }
    if (!themeDelta.isEmpty())
        emit appearanceChanged(themeDelta);

    // Build compositor-facing delta object matching config.json sections.
    QJsonObject compDelta;
    auto addLeaf = [&](const QString &sec, const QString &k, const QVariant &v) {
        QJsonObject sub = compDelta.value(sec).toObject();
        sub.insert(k, QJsonValue::fromVariant(v));
        compDelta.insert(sec, sub);
    };

    for (const ChangeEntry &c : changes) {
        if (c.section == QLatin1String("glass") || c.section == QLatin1String("titlebars")
            || c.section == QLatin1String("input") || c.section == QLatin1String("accessibility")
            || (c.section == QLatin1String("appearance")
                && (c.key == QLatin1String("darkMode") || c.key == QLatin1String("trafficLights")
                    || c.key == QLatin1String("fontFamily")))
            || (c.section == QLatin1String("system") && c.key == QLatin1String("centerNewWindows"))) {
            addLeaf(c.section, c.key, c.value);
        }
    }
    if (!compDelta.isEmpty())
        emit compositorDeltaReady(compDelta);
}

bool ConfigStore::set(const QString &section, const QString &key, const QVariant &value,
                      QString *errorOut, QJsonObject *appliedOut)
{
    return patch(section, {{key, value}}, errorOut, appliedOut);
}

bool ConfigStore::patch(const QString &section, const QVariantMap &values,
                        QString *errorOut, QJsonObject *appliedOut)
{
    return patchBatch({{section, values}}, errorOut, appliedOut);
}

bool ConfigStore::patchBatch(const QVariantMap &sectionPatches,
                             QString *errorOut, QJsonObject *appliedOut)
{
    if (appliedOut)
        *appliedOut = QJsonObject();
    if (sectionPatches.isEmpty())
        return false;

    // Pre-write freshness check so unnotified concurrent edits or corruption are respected.
    refreshConfigIfStaleOnDisk();
    refreshStateIfStaleOnDisk();

    for (auto it = sectionPatches.cbegin(); it != sectionPatches.cend(); ++it) {
        if (it.value().typeId() != QMetaType::QVariantMap) {
            if (errorOut)
                *errorOut = QStringLiteral("section patch for %1 must be an object").arg(it.key());
            return false;
        }
        if (!validateSectionPatch(it.key(), it.value().toMap(), errorOut))
            return false;
    }

    const QHash<QString, QVariantMap> backupValues = m_values;
    const QJsonObject backupState = m_state;
    const QVariantMap prevTheme = themeSnapshot();

    QList<ChangeEntry> changes;
    QJsonObject appliedAll;
    bool configChanged = false;
    bool stateChangedFlag = false;

    // Canonicalize order and drop shadowed `bar` aliases when canonical `appearance`
    // or `system` keys appear in the same batch so no transient flip-flop is emitted.
    const QVariantMap appPatch = sectionPatches.value(QStringLiteral("appearance")).toMap();
    const QVariantMap sysPatch = sectionPatches.value(QStringLiteral("system")).toMap();

    QStringList applyOrder = sectionPatches.keys();
    if (applyOrder.contains(QStringLiteral("bar"))) {
        applyOrder.removeOne(QStringLiteral("bar"));
        applyOrder.prepend(QStringLiteral("bar"));
    }

    for (const QString &sec : applyOrder) {
        QVariantMap patchMap = sectionPatches.value(sec).toMap();
        if (sec == QLatin1String("bar")) {
            for (auto it = patchMap.begin(); it != patchMap.end(); ) {
                const bool shadowedByApp =
                    isVisualMirroredKey(it.key()) && appPatch.contains(it.key());
                const bool shadowedBySys =
                    it.key() == QLatin1String("wallpaperCmd") && sysPatch.contains(it.key());
                if (shadowedByApp || shadowedBySys)
                    it = patchMap.erase(it);
                else
                    ++it;
            }
            if (patchMap.isEmpty())
                continue;
        }
        QJsonObject appliedSec = appliedAll.value(sec).toObject();
        applyValidatedSection(sec, patchMap, &changes, &appliedSec,
                              &configChanged, &stateChangedFlag, false);
        appliedAll.insert(sec, appliedSec);

        // Mirror canonical visual keys and wallpaperCmd into appliedOut for both sides.
        if (sec == QLatin1String("appearance")) {
            QJsonObject barApplied = appliedAll.value(QStringLiteral("bar")).toObject();
            for (auto kt = appliedSec.constBegin(); kt != appliedSec.constEnd(); ++kt) {
                if (isVisualMirroredKey(kt.key()))
                    barApplied.insert(kt.key(), kt.value());
            }
            if (!barApplied.isEmpty())
                appliedAll.insert(QStringLiteral("bar"), barApplied);
        } else if (sec == QLatin1String("system")
                   && appliedSec.contains(QStringLiteral("wallpaperCmd"))) {
            QJsonObject barApplied = appliedAll.value(QStringLiteral("bar")).toObject();
            barApplied.insert(QStringLiteral("wallpaperCmd"),
                              appliedSec.value(QStringLiteral("wallpaperCmd")));
            appliedAll.insert(QStringLiteral("bar"), barApplied);
        } else if (sec == QLatin1String("bar")) {
            QJsonObject appApplied = appliedAll.value(QStringLiteral("appearance")).toObject();
            for (auto kt = appliedSec.constBegin(); kt != appliedSec.constEnd(); ++kt) {
                if (isVisualMirroredKey(kt.key()))
                    appApplied.insert(kt.key(), kt.value());
            }
            if (!appApplied.isEmpty())
                appliedAll.insert(QStringLiteral("appearance"), appApplied);
            if (appliedSec.contains(QStringLiteral("wallpaperCmd"))) {
                QJsonObject sysApplied = appliedAll.value(QStringLiteral("system")).toObject();
                sysApplied.insert(QStringLiteral("wallpaperCmd"),
                                  appliedSec.value(QStringLiteral("wallpaperCmd")));
                appliedAll.insert(QStringLiteral("system"), sysApplied);
            }
        }
    }

    if (configChanged && !saveConfigAtomic(errorOut)) {
        m_values = backupValues;
        m_state = backupState;
        return false;
    }
    if (stateChangedFlag && !saveStateAtomic(errorOut)) {
        m_state = backupState;
        if (configChanged) {
            // config.json already committed; keep m_values aligned with disk and notify
            // consumers of the committed config keys so memory and disk never diverge.
            ++m_revision;
            QList<ChangeEntry> committedConfigChanges;
            for (const ChangeEntry &c : std::as_const(changes)) {
                if (!isEphemeralKey(c.section, c.key))
                    committedConfigChanges.append(c);
            }
            emitDeltas(committedConfigChanges, prevTheme);
            if (errorOut) {
                *errorOut = QStringLiteral("config.json saved, but state.json write failed: %1")
                                .arg(*errorOut);
            }
        } else {
            m_values = backupValues;
        }
        return false;
    }

    if (configChanged || stateChangedFlag)
        ++m_revision;
    if (appliedOut)
        *appliedOut = appliedAll;
    if (stateChangedFlag)
        emit stateChanged(m_state);
    emitDeltas(changes, prevTheme);
    return true;
}

bool ConfigStore::reset(const QString &section, const QString &key, QString *errorOut)
{
    refreshConfigIfStaleOnDisk();

    if (!knownSection(section)) {
        if (errorOut)
            *errorOut = QStringLiteral("unknown section %1").arg(section);
        return false;
    }
    const QVariantMap defs = Defaults::instance().section(section);
    if (!key.isEmpty()) {
        if (!defs.contains(key)) {
            if (errorOut)
                *errorOut = QStringLiteral("unknown key %1.%2").arg(section, key);
            return false;
        }
        return set(section, key, defs.value(key), errorOut);
    }
    if (m_configFileState == FileState::Invalid) {
        if (errorOut)
            *errorOut = m_lastError;
        return false;
    }

    // Filter out ephemeral keys and keys owned by other sections (appearance.* / system.wallpaperCmd)
    // so resetting `bar` never clobbers the user's darkMode, accent, fonts, or cursor theme.
    QVariantMap configDefs;
    for (auto it = defs.cbegin(); it != defs.cend(); ++it) {
        if (isEphemeralKey(section, it.key()))
            continue;
        if (section == QLatin1String("bar")
            && (isVisualMirroredKey(it.key()) || it.key() == QLatin1String("wallpaperCmd"))) {
            continue;
        }
        configDefs.insert(it.key(), it.value());
    }

    const QHash<QString, QVariantMap> backupValues = m_values;
    const auto qIt = m_quarantine.constFind(section);
    const bool hadQuarantine = (qIt != m_quarantine.cend());
    const QVariantMap backupQuarantine = hadQuarantine ? qIt.value() : QVariantMap();
    const QVariantMap prevTheme = themeSnapshot();
    QList<ChangeEntry> changes;
    bool configChanged = false;
    applyValidatedSection(section, configDefs, &changes, nullptr, &configChanged, nullptr, false);
    if (hadQuarantine)
        m_quarantine.remove(section);
    if ((configChanged || hadQuarantine) && !saveConfigAtomic(errorOut)) {
        m_values = backupValues;
        if (hadQuarantine)
            m_quarantine.insert(section, backupQuarantine);
        return false;
    }
    if (configChanged || hadQuarantine)
        ++m_revision;
    emitDeltas(changes, prevTheme);
    emit domainReset(section);
    return true;
}

bool ConfigStore::setMonitorOverride(const QString &section, const QString &screenName,
                                     const QString &key, const QVariant &value,
                                     QString *errorOut, QVariant *coercedOut)
{
    if (!knownSection(section) || !isValidSafeId(screenName)) {
        if (errorOut)
            *errorOut = QStringLiteral("invalid section or screenName");
        return false;
    }
    if (Schema::instance().isGlobalOnly(section, key) || !Schema::instance().knows(section, key)) {
        if (errorOut)
            *errorOut = QStringLiteral("key %1.%2 cannot be overridden per monitor").arg(section, key);
        return false;
    }

    const QString path = monitorOverridePath(screenName);
    QJsonObject root;
    QString readErr;
    bool exists = false;
    if (!readJsonFile(path, &root, nullptr, &readErr, &exists) && exists) {
        if (errorOut)
            *errorOut = QStringLiteral("malformed monitor override file: %1").arg(readErr);
        return false;
    }
    if (root.value(QStringLiteral("_version")).toInt(schemaVersion()) > schemaVersion()) {
        if (errorOut)
            *errorOut = QStringLiteral("monitor override file has unsupported future _version");
        return false;
    }

    const Schema::Result res = Schema::instance().coerce(
        section, key, value, Defaults::instance().section(section).value(key));
    if (!res.ok) {
        if (errorOut)
            *errorOut = res.message;
        return false;
    }

    QJsonObject secObj = root.value(section).toObject();
    secObj.insert(key, QJsonValue::fromVariant(res.value));
    root.insert(QStringLiteral("_version"), schemaVersion());
    root.insert(section, secObj);
    if (!writeJsonAtomicNoFollow(path, root, 0644, nullptr, errorOut))
        return false;

    if (coercedOut)
        *coercedOut = res.value;
    emit monitorOverrideChanged(section, screenName, key, res.value);
    return true;
}

QJsonObject ConfigStore::state() const { return m_state; }

bool ConfigStore::patchState(const QJsonObject &patchObj, QString *errorOut)
{
    refreshStateIfStaleOnDisk();
    if (m_stateFileState == FileState::Invalid) {
        if (errorOut)
            *errorOut = QStringLiteral("state.json is write-blocked");
        return false;
    }
    QJsonObject validatedPatch;
    for (auto it = patchObj.constBegin(); it != patchObj.constEnd(); ++it) {
        const QString sec = ephemeralSectionForStateKey(it.key());
        if (!sec.isEmpty()) {
            const QVariant fb = m_state.contains(it.key())
                                    ? m_state.value(it.key()).toVariant()
                                    : Defaults::instance().section(sec).value(it.key());
            const Schema::Result res =
                Schema::instance().coerce(sec, it.key(), it.value().toVariant(), fb);
            if (!res.ok) {
                if (errorOut)
                    *errorOut = res.message;
                return false;
            }
            validatedPatch.insert(it.key(), QJsonValue::fromVariant(res.value));
        } else {
            validatedPatch.insert(it.key(), it.value());
        }
    }
    const QJsonObject backup = m_state;
    for (auto it = validatedPatch.constBegin(); it != validatedPatch.constEnd(); ++it)
        m_state.insert(it.key(), it.value());
    if (!saveStateAtomic(errorOut)) {
        m_state = backup;
        return false;
    }
    ++m_revision;
    emitEphemeralStateDiff(backup);
    emit stateChanged(m_state);
    return true;
}

bool ConfigStore::removeStateKey(const QString &key, QString *errorOut)
{
    refreshStateIfStaleOnDisk();
    if (m_stateFileState == FileState::Invalid) {
        if (errorOut)
            *errorOut = QStringLiteral("state.json is write-blocked");
        return false;
    }
    if (!m_state.contains(key))
        return true;
    const QJsonObject backup = m_state;
    m_state.remove(key);
    if (!saveStateAtomic(errorOut)) {
        m_state = backup;
        return false;
    }
    ++m_revision;
    emitEphemeralStateDiff(backup);
    emit stateChanged(m_state);
    return true;
}

} // namespace SettingsCore
