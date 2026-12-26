#include "SettingsDaemon.h"

#include <QCoreApplication>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLoggingCategory>
#include <QRandomGenerator>
#include <QSet>
#include <QStandardPaths>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

Q_LOGGING_CATEGORY(lcSettingsDaemon, "settingscore.daemon")

namespace SettingsCore {
namespace {

constexpr auto kDBusPath = "/org/lerp/Settings";
constexpr auto kAdminPath = "/org/lerp/Settings/Admin";
constexpr int kToolkitSyncDebounceMs = 150;
constexpr int kToolkitSyncTimeoutMs = 3000;
constexpr int kGreeterSyncTimeoutMs = 120000;

QString compactJson(const QJsonObject &obj)
{
    return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

QString compactJson(const QJsonArray &arr)
{
    return QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
}

QString compactJsonValue(const QVariant &v)
{
    const QByteArray wrapped =
        QJsonDocument(QJsonArray{QJsonValue::fromVariant(v)}).toJson(QJsonDocument::Compact);
    if (wrapped.size() >= 2 && wrapped.front() == '[' && wrapped.back() == ']')
        return QString::fromUtf8(wrapped.mid(1, wrapped.size() - 2));
    return QStringLiteral("null");
}

QVariant decodeJsonValue(const QString &json, bool *ok)
{
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(
        QByteArrayLiteral("[") + json.toUtf8() + QByteArrayLiteral("]"), &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isArray() || doc.array().isEmpty()) {
        if (ok)
            *ok = false;
        return {};
    }
    if (ok)
        *ok = true;
    return doc.array().at(0).toVariant();
}

QJsonObject decodeJsonObject(const QString &json, bool *ok)
{
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8(), &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        if (ok)
            *ok = false;
        return {};
    }
    if (ok)
        *ok = true;
    return doc.object();
}

QString okReply(const QJsonObject &extra = {})
{
    QJsonObject r = extra;
    r.insert(QStringLiteral("ok"), true);
    return compactJson(r);
}

QString errReply(const QString &error)
{
    return compactJson({
        {QStringLiteral("ok"), false},
        {QStringLiteral("error"), error.isEmpty() ? QStringLiteral("request failed") : error},
    });
}

bool constantTimeEquals(const QByteArray &a, const QByteArray &b)
{
    if (a.isEmpty() || a.size() != b.size())
        return false;
    volatile unsigned char diff = 0;
    for (qsizetype i = 0; i < a.size(); ++i)
        diff |= static_cast<unsigned char>(a.at(i) ^ b.at(i));
    return diff == 0;
}

QByteArray generateRandomHexToken()
{
    QByteArray raw(32, Qt::Uninitialized);
    auto *rng = QRandomGenerator::system();
    for (int i = 0; i < 8; ++i) {
        const quint32 w = rng->generate();
        std::memcpy(raw.data() + i * 4, &w, 4);
    }
    return raw.toHex();
}

bool writeTokenFile0600(const QString &tokenPath, const QByteArray &token, QString *errorOut)
{
    const QFileInfo fi(tokenPath);
    const QByteArray dirEnc = QFile::encodeName(fi.absolutePath());
    const QByteArray baseName = QFile::encodeName(fi.fileName());
    const int dirFd = ::open(dirEnc.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (dirFd < 0) {
        if (errorOut)
            *errorOut = QStringLiteral("cannot open admin bus dir for token");
        return false;
    }

    const QByteArray tmpName = baseName + QByteArrayLiteral(".tmp.")
        + QByteArray::number(static_cast<qulonglong>(QRandomGenerator::system()->generate64()), 16);
    const int fd = ::openat(dirFd, tmpName.constData(),
                            O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) {
        ::close(dirFd);
        if (errorOut)
            *errorOut = QStringLiteral("cannot create admin token file");
        return false;
    }
    bool ok = (::fchmod(fd, 0600) == 0);
    if (ok && ::write(fd, token.constData(), static_cast<size_t>(token.size())) != token.size())
        ok = false;
    if (::close(fd) != 0)
        ok = false;
    if (!ok || ::renameat(dirFd, tmpName.constData(), dirFd, baseName.constData()) != 0) {
        ::unlinkat(dirFd, tmpName.constData(), 0);
        ::close(dirFd);
        if (errorOut)
            *errorOut = QStringLiteral("cannot commit admin token file");
        return false;
    }
    ::close(dirFd);
    return true;
}

} // namespace

// SettingsReadOnlyAdaptor

SettingsReadOnlyAdaptor::SettingsReadOnlyAdaptor(SettingsDaemon *daemon)
    : QDBusAbstractAdaptor(daemon)
    , m_daemon(daemon)
{
}

QString SettingsReadOnlyAdaptor::Get(const QString &section, const QString &key) const
{
    return compactJsonValue(m_daemon->store()->get(section, key));
}

QString SettingsReadOnlyAdaptor::GetSection(const QString &section) const
{
    if (!m_daemon->store()->knownSection(section))
        return QStringLiteral("{}");
    return compactJson(QJsonObject::fromVariantMap(m_daemon->store()->section(section)));
}

QString SettingsReadOnlyAdaptor::GetAll() const
{
    return compactJson(m_daemon->store()->allSections());
}

QString SettingsReadOnlyAdaptor::GetEffective(const QString &section,
                                              const QString &screenName) const
{
    if (!m_daemon->store()->knownSection(section))
        return QStringLiteral("{}");
    return compactJson(
        QJsonObject::fromVariantMap(m_daemon->store()->effectiveForScreen(section, screenName)));
}

QString SettingsReadOnlyAdaptor::GetTheme() const
{
    return compactJson(QJsonObject::fromVariantMap(m_daemon->store()->themeSnapshot()));
}

QString SettingsReadOnlyAdaptor::GetState() const
{
    return compactJson(m_daemon->store()->state());
}

uint SettingsReadOnlyAdaptor::SchemaVersion() const
{
    return static_cast<uint>(m_daemon->store()->schemaVersion());
}

qulonglong SettingsReadOnlyAdaptor::Revision() const
{
    return static_cast<qulonglong>(m_daemon->store()->revision());
}

// SettingsAdminAdaptor / SettingsAdminPeer

SettingsAdminAdaptor::SettingsAdminAdaptor(SettingsAdminPeer *peer)
    : QDBusAbstractAdaptor(peer)
    , m_peer(peer)
{
}

QString SettingsAdminAdaptor::Authenticate(const QString &token) { return m_peer->authenticate(token); }
QString SettingsAdminAdaptor::Ping() { return m_peer->ping(); }
QString SettingsAdminAdaptor::Set(const QString &section, const QString &key, const QString &valueJson)
{
    return m_peer->set(section, key, valueJson);
}
QString SettingsAdminAdaptor::Patch(const QString &section, const QString &valuesJson)
{
    return m_peer->patch(section, valuesJson);
}
QString SettingsAdminAdaptor::PatchBatch(const QString &patchesJson)
{
    return m_peer->patchBatch(patchesJson);
}
QString SettingsAdminAdaptor::Reset(const QString &section, const QString &key)
{
    return m_peer->reset(section, key);
}
QString SettingsAdminAdaptor::SetForScreen(const QString &section, const QString &screenName,
                                           const QString &key, const QString &valueJson)
{
    return m_peer->setForScreen(section, screenName, key, valueJson);
}
QString SettingsAdminAdaptor::PatchState(const QString &patchJson)
{
    return m_peer->patchState(patchJson);
}
QString SettingsAdminAdaptor::RemoveStateKey(const QString &key)
{
    return m_peer->removeStateKey(key);
}
QString SettingsAdminAdaptor::SyncGreeter(const QDBusMessage &message)
{
    return m_peer->syncGreeterAsync(message);
}

SettingsAdminPeer::SettingsAdminPeer(SettingsDaemon *daemon, QDBusConnection conn, QObject *parent)
    : QObject(parent)
    , m_daemon(daemon)
    , m_conn(std::move(conn))
{
    new SettingsAdminAdaptor(this);
    m_conn.registerObject(QString::fromLatin1(kAdminPath), this,
                          QDBusConnection::ExportAdaptors);
    m_conn.connect(QString(), QStringLiteral("/org/freedesktop/DBus/Local"),
                   QStringLiteral("org.freedesktop.DBus.Local"), QStringLiteral("Disconnected"),
                   this, SLOT(onPeerDisconnected()));
}

SettingsAdminPeer::~SettingsAdminPeer()
{
    detach();
}

void SettingsAdminPeer::detach()
{
    m_daemon = nullptr;
    if (!m_conn.name().isEmpty()) {
        m_conn.unregisterObject(QString::fromLatin1(kAdminPath));
        QDBusConnection::disconnectFromPeer(m_conn.name());
        m_conn = QDBusConnection(QString());
    }
}

void SettingsAdminPeer::onPeerDisconnected()
{
    detach();
    deleteLater();
}

bool SettingsAdminPeer::requireAuth(QString *errReplyOut) const
{
    if (!m_daemon) {
        if (errReplyOut)
            *errReplyOut = errReply(QStringLiteral("daemon shutting down"));
        return false;
    }
    if (!m_authenticated) {
        if (errReplyOut)
            *errReplyOut = errReply(QStringLiteral("unauthorized: admin token required"));
        return false;
    }
    return true;
}

QString SettingsAdminPeer::authenticate(const QString &token)
{
    if (!m_daemon)
        return errReply(QStringLiteral("daemon shutting down"));
    if (!m_daemon->verifyAdminToken(token))
        return errReply(QStringLiteral("invalid admin token"));
    m_authenticated = true;
    return okReply();
}

#define LERP_REQUIRE_ADMIN_AUTH() \
    do { \
        QString authErr_; \
        if (!requireAuth(&authErr_)) \
            return authErr_; \
    } while (false)

QString SettingsAdminPeer::ping()
{
    LERP_REQUIRE_ADMIN_AUTH();
    return okReply({
        {QStringLiteral("schemaVersion"), m_daemon->store()->schemaVersion()},
        {QStringLiteral("writeBlocked"), m_daemon->store()->writeBlocked()},
    });
}

QString SettingsAdminPeer::set(const QString &section, const QString &key, const QString &valueJson)
{
    LERP_REQUIRE_ADMIN_AUTH();
    bool ok = false;
    const QVariant val = decodeJsonValue(valueJson, &ok);
    if (!ok)
        return errReply(QStringLiteral("invalid value JSON"));
    QString err;
    QJsonObject applied;
    if (!m_daemon->store()->set(section, key, val, &err, &applied))
        return errReply(err);
    return okReply({
        {QStringLiteral("applied"), applied},
        {QStringLiteral("revision"), static_cast<qint64>(m_daemon->store()->revision())},
    });
}

QString SettingsAdminPeer::patch(const QString &section, const QString &valuesJson)
{
    LERP_REQUIRE_ADMIN_AUTH();
    bool ok = false;
    const QJsonObject obj = decodeJsonObject(valuesJson, &ok);
    if (!ok)
        return errReply(QStringLiteral("invalid values JSON"));
    QString err;
    QJsonObject applied;
    if (!m_daemon->store()->patch(section, obj.toVariantMap(), &err, &applied))
        return errReply(err);
    return okReply({
        {QStringLiteral("applied"), applied},
        {QStringLiteral("revision"), static_cast<qint64>(m_daemon->store()->revision())},
    });
}

QString SettingsAdminPeer::patchBatch(const QString &patchesJson)
{
    LERP_REQUIRE_ADMIN_AUTH();
    bool ok = false;
    const QJsonObject obj = decodeJsonObject(patchesJson, &ok);
    if (!ok)
        return errReply(QStringLiteral("invalid patches JSON"));
    QString err;
    QJsonObject applied;
    if (!m_daemon->store()->patchBatch(obj.toVariantMap(), &err, &applied))
        return errReply(err);
    return okReply({
        {QStringLiteral("applied"), applied},
        {QStringLiteral("revision"), static_cast<qint64>(m_daemon->store()->revision())},
    });
}

QString SettingsAdminPeer::reset(const QString &section, const QString &key)
{
    LERP_REQUIRE_ADMIN_AUTH();
    QString err;
    if (!m_daemon->store()->reset(section, key, &err))
        return errReply(err);
    return okReply({
        {QStringLiteral("revision"), static_cast<qint64>(m_daemon->store()->revision())},
    });
}

QString SettingsAdminPeer::setForScreen(const QString &section, const QString &screenName,
                                        const QString &key, const QString &valueJson)
{
    LERP_REQUIRE_ADMIN_AUTH();
    bool ok = false;
    const QVariant val = decodeJsonValue(valueJson, &ok);
    if (!ok)
        return errReply(QStringLiteral("invalid value JSON"));
    QString err;
    QVariant coerced;
    if (!m_daemon->store()->setMonitorOverride(section, screenName, key, val, &err, &coerced))
        return errReply(err);
    return okReply({{QStringLiteral("value"), QJsonValue::fromVariant(coerced)}});
}

QString SettingsAdminPeer::patchState(const QString &patchJson)
{
    LERP_REQUIRE_ADMIN_AUTH();
    bool ok = false;
    const QJsonObject obj = decodeJsonObject(patchJson, &ok);
    if (!ok)
        return errReply(QStringLiteral("invalid state JSON"));
    QString err;
    return m_daemon->store()->patchState(obj, &err) ? okReply() : errReply(err);
}

QString SettingsAdminPeer::removeStateKey(const QString &key)
{
    LERP_REQUIRE_ADMIN_AUTH();
    QString err;
    return m_daemon->store()->removeStateKey(key, &err) ? okReply() : errReply(err);
}

QString SettingsAdminPeer::syncGreeterAsync(const QDBusMessage &message)
{
    LERP_REQUIRE_ADMIN_AUTH();

    QDBusConnection sysBus = QDBusConnection::systemBus();
    if (!sysBus.isConnected())
        return errReply(QStringLiteral("system D-Bus unavailable"));

    QDBusMessage sysMsg = QDBusMessage::createMethodCall(
        QStringLiteral("org.lerp.SysHelper"), QStringLiteral("/org/lerp/SysHelper"),
        QStringLiteral("org.lerp.SysHelper"), QStringLiteral("SyncGreeter"));
    sysMsg << m_daemon->buildGreeterProjectionJson();

    // Non-blocking: reply asynchronously when SysHelper/Polkit completes (up to 120s).
    message.setDelayedReply(true);
    const QDBusMessage origMsg = message;
    auto *watcher = new QDBusPendingCallWatcher(sysBus.asyncCall(sysMsg, kGreeterSyncTimeoutMs), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, origMsg](QDBusPendingCallWatcher *w) {
                w->deleteLater();
                if (!m_conn.isConnected())
                    return;
                const QDBusMessage reply = w->reply();
                const QString body = (reply.type() == QDBusMessage::ErrorMessage)
                                         ? errReply(reply.errorMessage().isEmpty()
                                                        ? reply.errorName()
                                                        : reply.errorMessage())
                                         : okReply();
                m_conn.send(origMsg.createReply(body));
            });
    return {};
}

#undef LERP_REQUIRE_ADMIN_AUTH

// SettingsDaemon

SettingsDaemon::SettingsDaemon(QObject *parent)
    : QObject(parent)
    , m_store(this)
    , m_hyprBridge(this)
    , m_adminBusPath(defaultAdminBusSocketPath())
    , m_adminTokenPath(defaultAdminTokenPath(m_adminBusPath))
    , m_dbusServiceName(qEnvironmentVariable("LERP_SETTINGS_DBUS_SERVICE",
                                             QStringLiteral("org.lerp.Settings")))
{
}

SettingsDaemon::SettingsDaemon(QString configHome, QString stateHome, QString cacheHome,
                               QString adminBusPath, QString dbusServiceName, QObject *parent)
    : QObject(parent)
    , m_store(std::move(configHome), std::move(stateHome), std::move(cacheHome), this)
    , m_hyprBridge(this)
    , m_adminBusPath(std::move(adminBusPath))
    , m_adminTokenPath(defaultAdminTokenPath(m_adminBusPath))
    , m_dbusServiceName(std::move(dbusServiceName))
{
}

SettingsDaemon::~SettingsDaemon()
{
    shutdown();
}

bool SettingsDaemon::verifyAdminToken(const QString &candidate) const
{
    return constantTimeEquals(m_adminToken, candidate.toUtf8());
}

bool SettingsDaemon::start(QString *errorOut)
{
    m_shuttingDown = false;

    auto rollbackAdmin = [this]() {
        m_hyprBridge.stop();
        m_store.disconnect(this);
        if (m_adminServer) {
            delete m_adminServer;
            m_adminServer = nullptr;
            ::unlink(QFile::encodeName(m_adminBusPath).constData());
        }
        if (!m_adminTokenPath.isEmpty() && !m_adminToken.isEmpty()) {
            ::unlink(QFile::encodeName(m_adminTokenPath).constData());
            m_adminToken.clear();
        }
        if (m_lockFd >= 0) {
            ::close(m_lockFd);
            m_lockFd = -1;
        }
        if (m_dbusRegistered || m_dbusObjectRegistered) {
            QDBusConnection bus = QDBusConnection::sessionBus();
            if (m_dbusRegistered)
                bus.unregisterService(m_dbusServiceName);
            if (m_dbusObjectRegistered)
                bus.unregisterObject(QString::fromLatin1(kDBusPath));
            m_dbusRegistered = false;
            m_dbusObjectRegistered = false;
        }
        delete m_dbusAdaptor;
        m_dbusAdaptor = nullptr;
    };

    // 1) Prepare 0700 admin bus directory + exclusive flock BEFORE binding QDBusServer
    //    or publishing the session D-Bus service name.
    const QString dirPath = QFileInfo(m_adminBusPath).absolutePath();
    if (!QDir().mkpath(dirPath)) {
        if (errorOut)
            *errorOut = QStringLiteral("cannot create %1").arg(dirPath);
        return false;
    }
    const QByteArray dirEnc = QFile::encodeName(dirPath);
    struct stat dirSt{};
    if (::lstat(dirEnc.constData(), &dirSt) != 0 || !S_ISDIR(dirSt.st_mode)
        || dirSt.st_uid != ::geteuid() || ::chmod(dirEnc.constData(), 0700) != 0) {
        if (errorOut)
            *errorOut = QStringLiteral("untrusted or non-chmoddable admin bus dir %1").arg(dirPath);
        return false;
    }

    const QByteArray lockEnc = QFile::encodeName(m_adminBusPath + QStringLiteral(".lock"));
    m_lockFd = ::open(lockEnc.constData(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (m_lockFd < 0 || ::flock(m_lockFd, LOCK_EX | LOCK_NB) != 0) {
        if (errorOut)
            *errorOut = QStringLiteral("another settings daemon already owns %1").arg(m_adminBusPath);
        if (m_lockFd >= 0) {
            ::close(m_lockFd);
            m_lockFd = -1;
        }
        return false;
    }

    // 2) Generate per-session 256-bit admin capability token (0600 inside 0700 dir).
    m_adminToken = generateRandomHexToken();
    if (!writeTokenFile0600(m_adminTokenPath, m_adminToken, errorOut)) {
        rollbackAdmin();
        return false;
    }

    // 3) Start authenticated peer QDBusServer before advertising on session D-Bus.
    ::unlink(QFile::encodeName(m_adminBusPath).constData());
    m_adminServer = new QDBusServer(QStringLiteral("unix:path=") + m_adminBusPath, this);
    if (!m_adminServer->isConnected()) {
        if (errorOut)
            *errorOut = QStringLiteral("QDBusServer failed on %1: %2")
                            .arg(m_adminBusPath, m_adminServer->lastError().message());
        rollbackAdmin();
        return false;
    }
    (void)::chmod(QFile::encodeName(m_adminBusPath).constData(), 0600);
    connect(m_adminServer, &QDBusServer::newConnection,
            this, &SettingsDaemon::onNewAdminConnection);

    // 4) Load config.json / state.json and write cache/theme.json before clients can connect.
    m_store.initialize();

    connect(&m_store, &ConfigStore::valuesChanged, this, &SettingsDaemon::onValuesChanged);
    connect(&m_store, &ConfigStore::appearanceChanged, this, &SettingsDaemon::onAppearanceChanged);
    connect(&m_store, &ConfigStore::compositorDeltaReady, this, &SettingsDaemon::onCompositorDelta);
    connect(&m_store, &ConfigStore::monitorOverrideChanged, this,
            [this](const QString &sec, const QString &screen, const QString &key,
                   const QVariant &val) {
                if (m_dbusAdaptor)
                    emit m_dbusAdaptor->MonitorOverrideChanged(sec, screen, key,
                                                               compactJsonValue(val));
            });
    connect(&m_store, &ConfigStore::domainReset, this, [this](const QString &sec) {
        if (m_dbusAdaptor)
            emit m_dbusAdaptor->DomainReset(sec);
    });
    connect(&m_store, &ConfigStore::stateChanged, this, [this](const QJsonObject &st) {
        if (m_dbusAdaptor)
            emit m_dbusAdaptor->StateChanged(compactJson(st));
    });

    m_toolkitSyncDebounce.setSingleShot(true);
    m_toolkitSyncDebounce.setInterval(kToolkitSyncDebounceMs);
    connect(&m_toolkitSyncDebounce, &QTimer::timeout, this, &SettingsDaemon::runToolkitSync);

    m_toolkitSyncTimeout.setSingleShot(true);
    m_toolkitSyncTimeout.setInterval(kToolkitSyncTimeoutMs);
    connect(&m_toolkitSyncTimeout, &QTimer::timeout, this, [this]() {
        if (m_toolkitSyncProc && m_toolkitSyncProc->state() != QProcess::NotRunning) {
            qCWarning(lcSettingsDaemon) << "lerp-sync-toolkits timed out; killing helper";
            m_toolkitSyncProc->kill();
        }
    });

    // 5) Only claim the public RO session D-Bus service name once state and admin bus are ready.
    const bool useDBus = !m_dbusServiceName.isEmpty()
        && m_dbusServiceName != QLatin1String("none")
        && m_dbusServiceName != QLatin1String("0");
    if (useDBus) {
        QDBusConnection bus = QDBusConnection::sessionBus();
        if (!bus.isConnected()) {
            if (errorOut)
                *errorOut = QStringLiteral("cannot connect to session D-Bus");
            rollbackAdmin();
            return false;
        }
        m_dbusAdaptor = new SettingsReadOnlyAdaptor(this);
        if (!bus.registerObject(QString::fromLatin1(kDBusPath), this,
                                QDBusConnection::ExportAdaptors)) {
            if (errorOut)
                *errorOut = QStringLiteral("cannot register D-Bus object %1")
                                .arg(QString::fromLatin1(kDBusPath));
            rollbackAdmin();
            return false;
        }
        m_dbusObjectRegistered = true;
        if (!bus.registerService(m_dbusServiceName)) {
            if (errorOut)
                *errorOut = QStringLiteral("cannot claim D-Bus name %1 (another daemon is active)")
                                .arg(m_dbusServiceName);
            rollbackAdmin();
            return false;
        }
        m_dbusRegistered = true;
    }

    m_hyprBridge.start();
    return true;
}

void SettingsDaemon::shutdown()
{
    if (m_shuttingDown)
        return;
    m_shuttingDown = true;

    m_toolkitSyncDebounce.stop();
    m_toolkitSyncTimeout.stop();
    if (m_toolkitSyncProc) {
        m_toolkitSyncProc->disconnect(this);
        if (m_toolkitSyncProc->state() != QProcess::NotRunning) {
            m_toolkitSyncProc->terminate();
            m_toolkitSyncProc->waitForFinished(300);
        }
        delete m_toolkitSyncProc;
        m_toolkitSyncProc = nullptr;
    }

    m_hyprBridge.stop();

    // Synchronously detach and destroy all connected peers BEFORE releasing server/lock/store.
    const auto peers = std::move(m_peers);
    m_peers.clear();
    for (const QPointer<SettingsAdminPeer> &peer : peers) {
        if (peer) {
            peer->detach();
            delete peer.data();
        }
    }

    if (m_adminServer) {
        delete m_adminServer;
        m_adminServer = nullptr;
        ::unlink(QFile::encodeName(m_adminBusPath).constData());
    }
    if (!m_adminTokenPath.isEmpty() && !m_adminToken.isEmpty()) {
        ::unlink(QFile::encodeName(m_adminTokenPath).constData());
        m_adminToken.clear();
    }
    if (m_lockFd >= 0) {
        ::close(m_lockFd);
        m_lockFd = -1;
    }
    if (m_dbusRegistered || m_dbusObjectRegistered) {
        QDBusConnection bus = QDBusConnection::sessionBus();
        if (m_dbusRegistered)
            bus.unregisterService(m_dbusServiceName);
        if (m_dbusObjectRegistered)
            bus.unregisterObject(QString::fromLatin1(kDBusPath));
        m_dbusRegistered = false;
        m_dbusObjectRegistered = false;
        delete m_dbusAdaptor;
        m_dbusAdaptor = nullptr;
    }
}

void SettingsDaemon::onNewAdminConnection(const QDBusConnection &conn)
{
    if (m_shuttingDown)
        return;
    auto *peer = new SettingsAdminPeer(this, conn, this);
    m_peers.append(peer);
    connect(peer, &QObject::destroyed, this, [this](QObject *obj) {
        m_peers.removeIf([obj](const QPointer<SettingsAdminPeer> &p) {
            return !p || p.data() == obj;
        });
    });
}

void SettingsDaemon::onValuesChanged(const QList<ConfigStore::ChangeEntry> &changes)
{
    if (!m_dbusAdaptor || changes.isEmpty())
        return;

    QJsonArray arr;
    QSet<QString> touched;
    for (const auto &c : changes) {
        arr.append(QJsonObject{
            {QStringLiteral("section"), c.section},
            {QStringLiteral("key"), c.key},
            {QStringLiteral("value"), QJsonValue::fromVariant(c.value)},
        });
        touched.insert(c.section);
    }

    // Emit SectionChangedRev BEFORE SectionChanged and Changed so revision-aware
    // consumers establish revision tracking before legacy SectionChanged arrives
    // and always have full, fresh section snapshots before Changed runs.
    const qulonglong rev = static_cast<qulonglong>(m_store.revision());
    for (const QString &sec : touched) {
        const QString secJson = compactJson(QJsonObject::fromVariantMap(m_store.section(sec)));
        emit m_dbusAdaptor->SectionChangedRev(sec, secJson, rev);
        emit m_dbusAdaptor->SectionChanged(sec, secJson);
    }
    emit m_dbusAdaptor->Changed(compactJson(arr));
}

void SettingsDaemon::onAppearanceChanged(const QVariantMap &delta)
{
    if (m_dbusAdaptor)
        emit m_dbusAdaptor->AppearanceChanged(delta);

    if (delta.contains(QStringLiteral("cursorTheme")) || delta.contains(QStringLiteral("cursorSize"))) {
        const QVariantMap snap = m_store.themeSnapshot();
        const QString theme = snap.value(QStringLiteral("cursorTheme")).toString().trimmed();
        const int sz = snap.value(QStringLiteral("cursorSize"), 24).toInt();
        if (!theme.isEmpty() && sz >= 16 && sz <= 96) {
            const QByteArray cmd = QStringLiteral("setcursor %1 %2").arg(theme).arg(sz).toUtf8();
            m_hyprBridge.sendSocket1Async(cmd, 500);
        }
    }

    scheduleToolkitSync();
}

void SettingsDaemon::onCompositorDelta(const QJsonObject &delta)
{
    m_hyprBridge.sendDomainDelta(QStringLiteral("config"), delta, 0);
}

QString SettingsDaemon::buildGreeterProjectionJson() const
{
    QJsonObject projection;
    projection.insert(QStringLiteral("schemaVersion"), 1);

    // Read compositor-owned $XDG_STATE_HOME/lerp/displays.json for greeter monitor projection.
    // Export per-topology layouts (NOT a blind flat active list) so the greeter matches live
    // hardware and can never black out an undocked laptop panel.
    QFile df(m_store.displaysPath());
    if (df.open(QIODevice::ReadOnly)) {
        const QJsonDocument ddoc = QJsonDocument::fromJson(df.read(1024 * 1024));
        if (ddoc.isObject()) {
            const QJsonObject topologies = ddoc.object().value(QStringLiteral("topologies")).toObject();
            if (!topologies.isEmpty())
                projection.insert(QStringLiteral("topologies"), topologies);
        }
    }

    const QVariantMap input = m_store.section(QStringLiteral("input"));
    QJsonObject safeInput{
        {QStringLiteral("kb_layout"), input.value(QStringLiteral("kbLayout")).toString()},
        {QStringLiteral("kb_options"), input.value(QStringLiteral("kbOptions")).toString()},
        {QStringLiteral("repeat_rate"), input.value(QStringLiteral("kbRepeatRate"), 35).toInt()},
        {QStringLiteral("repeat_delay"), input.value(QStringLiteral("kbRepeatDelay"), 250).toInt()},
        {QStringLiteral("sensitivity"), input.value(QStringLiteral("mouseSens"), 0.0).toDouble()},
        {QStringLiteral("natural_scroll"), input.value(QStringLiteral("mouseNatural"), false).toBool()},
        {QStringLiteral("touchpad"),
         QJsonObject{
             {QStringLiteral("natural_scroll"), input.value(QStringLiteral("tpNatural"), true).toBool()},
             {QStringLiteral("tap_to_click"), input.value(QStringLiteral("tpTap"), true).toBool()},
             {QStringLiteral("disable_while_typing"), input.value(QStringLiteral("tpDwt"), true).toBool()},
             {QStringLiteral("scroll_factor"), input.value(QStringLiteral("tpScroll"), 0.7).toDouble()},
         }},
    };
    projection.insert(QStringLiteral("input"), safeInput);
    return compactJson(projection);
}

QString SettingsDaemon::findToolkitSyncBinary() const
{
    const QString envBin = qEnvironmentVariable("LERP_SYNC_TOOLKITS_BIN").trimmed();
    if (!envBin.isEmpty() && QFileInfo::exists(envBin))
        return envBin;
    const QString beside =
        QCoreApplication::applicationDirPath() + QStringLiteral("/lerp-sync-toolkits");
    if (QFileInfo::exists(beside))
        return beside;
    return QStandardPaths::findExecutable(QStringLiteral("lerp-sync-toolkits"));
}

void SettingsDaemon::scheduleToolkitSync()
{
    m_toolkitSyncDirty = true;
    m_toolkitSyncDebounce.start();
}

void SettingsDaemon::runToolkitSync()
{
    if (!m_toolkitSyncDirty)
        return;
    if (m_toolkitSyncProc && m_toolkitSyncProc->state() != QProcess::NotRunning)
        return;

    const QString bin = findToolkitSyncBinary();
    if (bin.isEmpty()) {
        m_toolkitSyncDirty = false;
        return;
    }

    m_toolkitSyncDirty = false;
    if (!m_toolkitSyncProc) {
        m_toolkitSyncProc = new QProcess(this);
        connect(m_toolkitSyncProc, &QProcess::started, this, [this]() {
            if (!m_toolkitSyncProc)
                return;
            if (!m_pendingToolkitPayload.isEmpty()) {
                m_toolkitSyncProc->write(m_pendingToolkitPayload);
                m_pendingToolkitPayload.clear();
            }
            m_toolkitSyncProc->closeWriteChannel();
            m_toolkitSyncTimeout.start();
        });
        connect(m_toolkitSyncProc, &QProcess::errorOccurred, this,
                [this](QProcess::ProcessError err) {
                    m_toolkitSyncTimeout.stop();
                    m_pendingToolkitPayload.clear();
                    qCWarning(lcSettingsDaemon) << "lerp-sync-toolkits process error:" << err;
                    if (m_toolkitSyncDirty)
                        m_toolkitSyncDebounce.start();
                });
        connect(m_toolkitSyncProc,
                qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
                this, [this](int, QProcess::ExitStatus) {
                    m_toolkitSyncTimeout.stop();
                    m_pendingToolkitPayload.clear();
                    if (m_toolkitSyncDirty)
                        m_toolkitSyncDebounce.start();
                });
    }

    m_pendingToolkitPayload =
        QJsonDocument(QJsonObject::fromVariantMap(m_store.themeSnapshot()))
            .toJson(QJsonDocument::Compact);

    m_toolkitSyncProc->start(bin, {QStringLiteral("--stdin")});
}

} // namespace SettingsCore
