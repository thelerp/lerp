#include "SettingsClient.h"

#include "ConfigStore.h"

#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDBusServiceWatcher>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTimer>

#include <atomic>
#include <memory>

namespace SettingsCore {
namespace {

std::atomic<uint64_t> g_peerConnSeq{1};

QString encodeJsonValue(const QVariant &v)
{
    const QByteArray wrapped =
        QJsonDocument(QJsonArray{QJsonValue::fromVariant(v)}).toJson(QJsonDocument::Compact);
    if (wrapped.size() >= 2 && wrapped.front() == '[' && wrapped.back() == ']')
        return QString::fromUtf8(wrapped.mid(1, wrapped.size() - 2));
    return QStringLiteral("null");
}

QString encodeJsonObject(const QJsonObject &obj)
{
    return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

QVariant decodeJsonValue(const QString &json)
{
    const QJsonDocument doc = QJsonDocument::fromJson(
        QByteArrayLiteral("[") + json.toUtf8() + QByteArrayLiteral("]"));
    return (doc.isArray() && !doc.array().isEmpty()) ? doc.array().at(0).toVariant() : QVariant();
}

QString readAdminToken(const QString &busPath, QString *errorOut)
{
    const QString tokenPath = defaultAdminTokenPath(busPath);
    QFile f(tokenPath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (errorOut)
            *errorOut = QStringLiteral("cannot read admin token %1: %2")
                            .arg(tokenPath, f.errorString());
        return {};
    }
    const QString tok = QString::fromUtf8(f.read(256)).trimmed();
    if (tok.isEmpty()) {
        if (errorOut)
            *errorOut = QStringLiteral("empty admin token at %1").arg(tokenPath);
    }
    return tok;
}

} // namespace

// SettingsReader

SettingsReader::SettingsReader(QObject *parent)
    : QObject(parent)
{
}

QString SettingsReader::resolvedServiceName() const
{
    const QString env = qEnvironmentVariable("LERP_SETTINGS_DBUS_SERVICE").trimmed();
    if (env == QLatin1String("none") || env == QLatin1String("0"))
        return {};
    return env.isEmpty() ? QString::fromLatin1(kServiceName) : env;
}

void SettingsReader::start()
{
    if (m_started)
        return;
    m_started = true;

    loadThemeCacheFromDisk();

    const QString svc = resolvedServiceName();
    if (svc.isEmpty())
        return;

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return;

    const QString path = QString::fromLatin1(kObjectPath);
    const QString iface = QString::fromLatin1(kInterfaceName);

    bus.connect(svc, path, iface, QStringLiteral("AppearanceChanged"),
                this, SLOT(onDBusAppearanceChanged(QVariantMap)));
    bus.connect(svc, path, iface, QStringLiteral("Changed"),
                this, SLOT(onDBusChanged(QString)));
    bus.connect(svc, path, iface, QStringLiteral("SectionChangedRev"),
                this, SLOT(onDBusSectionChangedRev(QString,QString,qulonglong)));
    bus.connect(svc, path, iface, QStringLiteral("SectionChanged"),
                this, SLOT(onDBusSectionChanged(QString,QString)));
    bus.connect(svc, path, iface, QStringLiteral("MonitorOverrideChanged"),
                this, SLOT(onDBusMonitorOverrideChanged(QString,QString,QString,QString)));
    bus.connect(svc, path, iface, QStringLiteral("DomainReset"),
                this, SLOT(onDBusDomainReset(QString)));
    bus.connect(svc, path, iface, QStringLiteral("StateChanged"),
                this, SLOT(onDBusStateChanged(QString)));

    // WatchForOwnerChange alone handles registration, unregistration, and restart cleanly
    // without duplicate signal emissions.
    m_watcher = new QDBusServiceWatcher(
        svc, bus, QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(m_watcher, &QDBusServiceWatcher::serviceOwnerChanged, this,
            [this](const QString &, const QString &oldOwner, const QString &newOwner) {
                if (newOwner.isEmpty()) {
                    if (m_daemonAvailable) {
                        m_daemonAvailable = false;
                        m_hasRevisions = false;
                        m_sectionCache.clear();
                        emit daemonAvailabilityChanged(false);
                    }
                    return;
                }
                if (newOwner != oldOwner) {
                    m_daemonAvailable = true;
                    m_hasRevisions = false;
                    m_sectionCache.clear();
                    emit daemonAvailabilityChanged(true);
                    hydrateThemeAsync();
                }
            });

    if (bus.interface() && bus.interface()->isServiceRegistered(svc))
        m_daemonAvailable = true;
    hydrateThemeAsync();
}

void SettingsReader::loadThemeCacheFromDisk()
{
    QFile f(defaultThemeCachePath());
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(f.read(256 * 1024));
    if (doc.isObject())
        m_appearance = doc.object().toVariantMap();
}

void SettingsReader::hydrateThemeAsync()
{
    const QString svc = resolvedServiceName();
    if (svc.isEmpty())
        return;
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return;

    QDBusMessage msg = QDBusMessage::createMethodCall(
        svc, QString::fromLatin1(kObjectPath),
        QString::fromLatin1(kInterfaceName), QStringLiteral("GetTheme"));
    auto *w = new QDBusPendingCallWatcher(bus.asyncCall(msg, 1500), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *call) {
        call->deleteLater();
        const QDBusMessage reply = call->reply();
        if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
            return;
        if (!m_daemonAvailable) {
            m_daemonAvailable = true;
            emit daemonAvailabilityChanged(true);
        }
        const QJsonDocument doc = QJsonDocument::fromJson(reply.arguments().at(0).toString().toUtf8());
        if (!doc.isObject())
            return;
        const QVariantMap snap = doc.object().toVariantMap();
        QVariantMap delta;
        for (auto it = snap.cbegin(); it != snap.cend(); ++it) {
            if (QJsonValue::fromVariant(m_appearance.value(it.key()))
                != QJsonValue::fromVariant(it.value())) {
                m_appearance.insert(it.key(), it.value());
                delta.insert(it.key(), it.value());
            }
        }
        if (!delta.isEmpty())
            emit appearanceChanged(delta);
    });
}

bool SettingsReader::daemonAvailable() const { return m_daemonAvailable; }
QVariantMap SettingsReader::appearance() const { return m_appearance; }

bool SettingsReader::callReadMethod(const QString &method, const QVariantList &args,
                                    QString *replyOut) const
{
    const QString svc = resolvedServiceName();
    if (svc.isEmpty())
        return false;
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return false;
    QDBusMessage msg = QDBusMessage::createMethodCall(
        svc, QString::fromLatin1(kObjectPath), QString::fromLatin1(kInterfaceName), method);
    msg.setArguments(args);
    const QDBusMessage reply = bus.call(msg, QDBus::Block, 1500);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return false;
    if (replyOut)
        *replyOut = reply.arguments().at(0).toString();
    return true;
}

QVariant SettingsReader::get(const QString &section, const QString &key, bool *okOut) const
{
    if (okOut)
        *okOut = false;
    if (const auto sit = m_sectionCache.constFind(section); sit != m_sectionCache.cend()) {
        if (sit.value().contains(key)) {
            if (okOut)
                *okOut = true;
            return sit.value().value(key);
        }
    }
    bool domOk = false;
    const QVariantMap sec = getDomain(section, &domOk);
    if (domOk && !sec.isEmpty() && sec.contains(key)) {
        if (okOut)
            *okOut = true;
        return sec.value(key);
    }
    QString raw;
    if (!callReadMethod(QStringLiteral("Get"), {section, key}, &raw))
        return {};
    if (okOut)
        *okOut = true;
    return decodeJsonValue(raw);
}

QVariantMap SettingsReader::getDomain(const QString &section, bool *okOut) const
{
    if (okOut)
        *okOut = false;
    QString raw;
    if (!callReadMethod(QStringLiteral("GetSection"), {section}, &raw))
        return {};
    const QJsonDocument doc = QJsonDocument::fromJson(raw.toUtf8());
    if (!doc.isObject())
        return {};
    const QVariantMap map = doc.object().toVariantMap();
    if (!map.isEmpty())
        m_sectionCache.insert(section, map);
    if (okOut)
        *okOut = true;
    return map;
}

QJsonObject SettingsReader::getAll(bool *okOut) const
{
    if (okOut)
        *okOut = false;
    QString raw;
    if (!callReadMethod(QStringLiteral("GetAll"), {}, &raw))
        return {};
    const QJsonDocument doc = QJsonDocument::fromJson(raw.toUtf8());
    if (!doc.isObject())
        return {};
    const QJsonObject root = doc.object();
    for (auto it = root.constBegin(); it != root.constEnd(); ++it) {
        if (it.value().isObject())
            m_sectionCache.insert(it.key(), it.value().toObject().toVariantMap());
    }
    if (okOut)
        *okOut = true;
    return root;
}

QVariantMap SettingsReader::getEffective(const QString &section, const QString &screen) const
{
    QString raw;
    if (!callReadMethod(QStringLiteral("GetEffective"), {section, screen}, &raw))
        return {};
    const QJsonDocument doc = QJsonDocument::fromJson(raw.toUtf8());
    return doc.isObject() ? doc.object().toVariantMap() : QVariantMap();
}

QJsonObject SettingsReader::getState(bool *okOut) const
{
    if (okOut)
        *okOut = false;
    QString raw;
    if (!callReadMethod(QStringLiteral("GetState"), {}, &raw))
        return {};
    const QJsonDocument doc = QJsonDocument::fromJson(raw.toUtf8());
    if (!doc.isObject())
        return {};
    if (okOut)
        *okOut = true;
    return doc.object();
}

quint64 SettingsReader::revision(bool *okOut) const
{
    if (okOut)
        *okOut = false;
    const QString svc = resolvedServiceName();
    if (svc.isEmpty())
        return 0;
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return 0;
    QDBusMessage msg = QDBusMessage::createMethodCall(
        svc, QString::fromLatin1(kObjectPath),
        QString::fromLatin1(kInterfaceName), QStringLiteral("Revision"));
    const QDBusMessage reply = bus.call(msg, QDBus::Block, 1500);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return 0;
    if (okOut)
        *okOut = true;
    return reply.arguments().at(0).toULongLong();
}

void SettingsReader::onDBusAppearanceChanged(const QVariantMap &delta)
{
    for (auto it = delta.cbegin(); it != delta.cend(); ++it)
        m_appearance.insert(it.key(), it.value());
    emit appearanceChanged(delta);
}

void SettingsReader::onDBusChanged(const QString &changesJson)
{
    const QJsonDocument doc = QJsonDocument::fromJson(changesJson.toUtf8());
    if (!doc.isArray())
        return;
    for (const QJsonValue &v : doc.array()) {
        const QJsonObject item = v.toObject();
        const QString sec = item.value(QStringLiteral("section")).toString();
        const QString key = item.value(QStringLiteral("key")).toString();
        const QVariant val = item.value(QStringLiteral("value")).toVariant();
        if (!sec.isEmpty() && !key.isEmpty()) {
            m_sectionCache[sec].insert(key, val);
            emit keyChanged(sec, key, val);
        }
    }
}

void SettingsReader::onDBusSectionChangedRev(const QString &section, const QString &json,
                                             qulonglong revision)
{
    m_hasRevisions = true;
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
    if (!doc.isObject())
        return;
    const QVariantMap vals = doc.object().toVariantMap();
    m_sectionCache.insert(section, vals);
    emit sectionChangedRev(section, vals, static_cast<quint64>(revision));
    emit sectionChanged(section, vals);
}

void SettingsReader::onDBusSectionChanged(const QString &section, const QString &json)
{
    if (m_hasRevisions)
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
    if (!doc.isObject())
        return;
    const QVariantMap vals = doc.object().toVariantMap();
    m_sectionCache.insert(section, vals);
    emit sectionChanged(section, vals);
    emit sectionChangedRev(section, vals, 0);
}

void SettingsReader::onDBusMonitorOverrideChanged(const QString &section, const QString &screen,
                                                  const QString &key, const QString &valueJson)
{
    emit monitorOverrideChanged(section, screen, key, decodeJsonValue(valueJson));
}

void SettingsReader::onDBusDomainReset(const QString &section)
{
    m_sectionCache.remove(section);
    emit domainReset(section);
}

void SettingsReader::onDBusStateChanged(const QString &stateJson)
{
    const QJsonDocument doc = QJsonDocument::fromJson(stateJson.toUtf8());
    if (doc.isObject())
        emit stateChanged(doc.object());
}

// SettingsAdminClient

SettingsAdminClient::SettingsAdminClient(QObject *parent)
    : SettingsReader(parent)
{
}

SettingsAdminClient::~SettingsAdminClient()
{
    if (!m_peerConnName.isEmpty())
        QDBusConnection::disconnectFromPeer(m_peerConnName);
}

bool SettingsAdminClient::ensureAdminPeer(QString *errorOut)
{
    if (!m_peerConnName.isEmpty()) {
        QDBusConnection existing(m_peerConnName);
        if (existing.isConnected())
            return true;
        QDBusConnection::disconnectFromPeer(m_peerConnName);
        m_peerConnName.clear();
    }

    const QString busPath = defaultAdminBusSocketPath();
    const QString token = readAdminToken(busPath, errorOut);
    if (token.isEmpty())
        return false;

    const QString connName =
        QStringLiteral("lerp-admin-peer-%1").arg(g_peerConnSeq.fetch_add(1));
    const QString addr = QStringLiteral("unix:path=") + busPath;
    QDBusConnection peer = QDBusConnection::connectToPeer(addr, connName);
    if (!peer.isConnected()) {
        if (errorOut)
            *errorOut = QStringLiteral("cannot connect to admin bus %1: %2")
                            .arg(busPath, peer.lastError().message());
        QDBusConnection::disconnectFromPeer(connName);
        return false;
    }

    // Authenticate peer with the 0600 capability token before exposing write methods.
    QDBusMessage authMsg = QDBusMessage::createMethodCall(
        QString(), QString::fromLatin1(kAdminObjectPath),
        QString::fromLatin1(kAdminInterface), QStringLiteral("Authenticate"));
    authMsg << token;
    const QDBusMessage authReply = peer.call(authMsg, QDBus::Block, 1500);
    bool authed = false;
    if (authReply.type() == QDBusMessage::ReplyMessage && !authReply.arguments().isEmpty()) {
        const QJsonDocument doc =
            QJsonDocument::fromJson(authReply.arguments().at(0).toString().toUtf8());
        authed = doc.isObject() && doc.object().value(QStringLiteral("ok")).toBool(false);
    }
    if (!authed) {
        if (errorOut)
            *errorOut = QStringLiteral("admin bus authentication rejected");
        QDBusConnection::disconnectFromPeer(connName);
        return false;
    }

    m_peerConnName = connName;
    return true;
}

bool SettingsAdminClient::callAdmin(const QString &method, const QVariantList &args,
                                    QJsonObject *resultOut, QString *errorOut, int timeoutMs)
{
    if (resultOut)
        *resultOut = QJsonObject();
    if (errorOut)
        errorOut->clear();

    if (!ensureAdminPeer(errorOut))
        return false;

    QDBusConnection peer(m_peerConnName);
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QString(), QString::fromLatin1(kAdminObjectPath),
        QString::fromLatin1(kAdminInterface), method);
    msg.setArguments(args);

    QDBusMessage reply = peer.call(msg, QDBus::Block, timeoutMs);
    if (reply.type() == QDBusMessage::ErrorMessage && !peer.isConnected()) {
        QDBusConnection::disconnectFromPeer(m_peerConnName);
        m_peerConnName.clear();
        if (!ensureAdminPeer(errorOut))
            return false;
        reply = QDBusConnection(m_peerConnName).call(msg, QDBus::Block, timeoutMs);
    }

    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        if (errorOut)
            *errorOut = reply.errorMessage().isEmpty() ? reply.errorName() : reply.errorMessage();
        return false;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(reply.arguments().at(0).toString().toUtf8());
    if (!doc.isObject()) {
        if (errorOut)
            *errorOut = QStringLiteral("invalid JSON reply from admin bus");
        return false;
    }
    const QJsonObject obj = doc.object();
    if (resultOut)
        *resultOut = obj;
    if (!obj.value(QStringLiteral("ok")).toBool(false)) {
        if (errorOut)
            *errorOut = obj.value(QStringLiteral("error")).toString(QStringLiteral("admin call rejected"));
        return false;
    }
    return true;
}

bool SettingsAdminClient::ping(QJsonObject *resultOut, QString *errorOut)
{
    return callAdmin(QStringLiteral("Ping"), {}, resultOut, errorOut, 1000);
}

bool SettingsAdminClient::set(const QString &section, const QString &key,
                              const QVariant &value, QString *errorOut,
                              QJsonObject *appliedOut, quint64 *revisionOut)
{
    QJsonObject res;
    if (!callAdmin(QStringLiteral("Set"), {section, key, encodeJsonValue(value)}, &res, errorOut))
        return false;
    if (appliedOut)
        *appliedOut = res.value(QStringLiteral("applied")).toObject();
    if (revisionOut) {
        const qint64 rev = res.value(QStringLiteral("revision")).toInteger(0);
        *revisionOut = rev > 0 ? static_cast<quint64>(rev) : 0;
    }
    return true;
}

bool SettingsAdminClient::patch(const QString &section, const QVariantMap &values,
                                QString *errorOut, QJsonObject *appliedOut,
                                quint64 *revisionOut)
{
    QJsonObject res;
    if (!callAdmin(QStringLiteral("Patch"),
                   {section, encodeJsonObject(QJsonObject::fromVariantMap(values))},
                   &res, errorOut)) {
        return false;
    }
    if (appliedOut)
        *appliedOut = res.value(QStringLiteral("applied")).toObject();
    if (revisionOut) {
        const qint64 rev = res.value(QStringLiteral("revision")).toInteger(0);
        *revisionOut = rev > 0 ? static_cast<quint64>(rev) : 0;
    }
    return true;
}

bool SettingsAdminClient::patchBatch(const QVariantMap &sectionPatches,
                                     QString *errorOut, QJsonObject *appliedOut,
                                     quint64 *revisionOut)
{
    QJsonObject res;
    if (!callAdmin(QStringLiteral("PatchBatch"),
                   {encodeJsonObject(QJsonObject::fromVariantMap(sectionPatches))},
                   &res, errorOut)) {
        return false;
    }
    if (appliedOut)
        *appliedOut = res.value(QStringLiteral("applied")).toObject();
    if (revisionOut) {
        const qint64 rev = res.value(QStringLiteral("revision")).toInteger(0);
        *revisionOut = rev > 0 ? static_cast<quint64>(rev) : 0;
    }
    return true;
}

bool SettingsAdminClient::reset(const QString &section, const QString &key,
                                QString *errorOut, quint64 *revisionOut)
{
    QJsonObject res;
    if (!callAdmin(QStringLiteral("Reset"), {section, key}, &res, errorOut))
        return false;
    if (revisionOut) {
        const qint64 rev = res.value(QStringLiteral("revision")).toInteger(0);
        *revisionOut = rev > 0 ? static_cast<quint64>(rev) : 0;
    }
    return true;
}

bool SettingsAdminClient::setForScreen(const QString &section, const QString &screenName,
                                       const QString &key, const QVariant &value,
                                       QString *errorOut, QVariant *coercedOut)
{
    QJsonObject res;
    if (!callAdmin(QStringLiteral("SetForScreen"),
                   {section, screenName, key, encodeJsonValue(value)},
                   &res, errorOut)) {
        return false;
    }
    if (coercedOut && res.contains(QStringLiteral("value")))
        *coercedOut = res.value(QStringLiteral("value")).toVariant();
    return true;
}

bool SettingsAdminClient::patchState(const QJsonObject &patchObj, QString *errorOut)
{
    return callAdmin(QStringLiteral("PatchState"), {encodeJsonObject(patchObj)},
                     nullptr, errorOut);
}

bool SettingsAdminClient::removeStateKey(const QString &key, QString *errorOut)
{
    return callAdmin(QStringLiteral("RemoveStateKey"), {key}, nullptr, errorOut);
}

bool SettingsAdminClient::syncGreeter(QString *errorOut)
{
    // Match SysHelper's 120s interactive Polkit timeout + 5s margin.
    return callAdmin(QStringLiteral("SyncGreeter"), {}, nullptr, errorOut, 125000);
}

void SettingsAdminClient::syncGreeterAsync(std::function<void(bool ok, const QString &error)> callback)
{
    auto cb = std::make_shared<std::function<void(bool, const QString &)>>(std::move(callback));
    auto finish = [cb](bool ok, const QString &err) {
        if (*cb)
            (*cb)(ok, err);
    };

    auto startCall = [this, finish](auto &&self, bool allowRetry) -> void {
        QString err;
        if (!ensureAdminPeer(&err)) {
            QTimer::singleShot(0, this, [finish, err]() { finish(false, err); });
            return;
        }

        const QString connName = m_peerConnName;
        QDBusConnection peer(connName);
        QDBusMessage msg = QDBusMessage::createMethodCall(
            QString(), QString::fromLatin1(kAdminObjectPath),
            QString::fromLatin1(kAdminInterface), QStringLiteral("SyncGreeter"));
        // Match SysHelper's 120s interactive Polkit timeout + 5s margin without blocking UI.
        auto *watcher = new QDBusPendingCallWatcher(peer.asyncCall(msg, 125000), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this,
                [this, finish, self, connName, allowRetry](QDBusPendingCallWatcher *call) {
                    call->deleteLater();
                    const QDBusMessage reply = call->reply();
                    if (reply.type() == QDBusMessage::ErrorMessage
                        && !QDBusConnection(connName).isConnected()) {
                        if (m_peerConnName == connName) {
                            QDBusConnection::disconnectFromPeer(m_peerConnName);
                            m_peerConnName.clear();
                        }
                        if (allowRetry) {
                            self(self, false);
                            return;
                        }
                    }
                    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
                        const QString e = reply.errorMessage().isEmpty()
                                              ? reply.errorName()
                                              : reply.errorMessage();
                        finish(false, e);
                        return;
                    }
                    const QJsonDocument doc =
                        QJsonDocument::fromJson(reply.arguments().at(0).toString().toUtf8());
                    if (!doc.isObject()) {
                        finish(false, QStringLiteral("invalid JSON reply from admin bus"));
                        return;
                    }
                    const QJsonObject obj = doc.object();
                    const bool ok = obj.value(QStringLiteral("ok")).toBool(false);
                    const QString e = ok ? QString()
                                         : obj.value(QStringLiteral("error"))
                                               .toString(QStringLiteral("greeter sync failed"));
                    finish(ok, e);
                });
    };
    startCall(startCall, true);
}

} // namespace SettingsCore
