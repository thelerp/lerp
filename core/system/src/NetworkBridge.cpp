#include "NetworkBridge.h"
#include "DBusHelpers.h"

#include <QByteArray>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDBusVariant>
#include <QFile>
#include <QHash>
#include <QHostAddress>
#include <QHostInfo>
#include <QList>
#include <QLoggingCategory>
#include <QMap>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <QUuid>

#include <algorithm>
#include <arpa/inet.h>
#include <cmath>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>


#include "NmDBus_internal.h"
#include "NmQueries_internal.h"

using namespace Nm;

NetworkBridge::NetworkBridge(QObject *parent)
    : QObject(parent)
{
    m_apDebounceTimer = new QTimer(this);
    m_apDebounceTimer->setSingleShot(true);
    m_apDebounceTimer->setInterval(kApDebounceMs);
    connect(m_apDebounceTimer, &QTimer::timeout, this, &NetworkBridge::wifiAccessPointsChanged);
}

bool NetworkBridge::available() const
{
    if (!m_availableChecked) {
        m_availableChecked = true;
        QDBusConnection conn = networkBus();
        if (conn.isConnected()) {
            QDBusMessage msg = QDBusMessage::createMethodCall(
                QString::fromLatin1(kDBusService), QString::fromLatin1(kDBusPath),
                QString::fromLatin1(kDBusInterface), QStringLiteral("NameHasOwner"));
            msg << nmServiceName();
            const QDBusMessage reply = conn.call(msg, QDBus::Block, 1000);
            if (reply.type() == QDBusMessage::ReplyMessage)
                m_available = reply.arguments().value(0).toBool();
        }
    }
    return m_available;
}

bool NetworkBridge::canModifySystemConnections() const
{
    return Nm::canModifySystemConnections(networkBus(), nmServiceName());
}

QString NetworkBridge::currentUserPermission()
{
    return Nm::currentUserPermission();
}

void NetworkBridge::ensureNmSubscribed()
{
    ensureMetaTypesRegistered();
    if (m_nmSubscribed)
        return;

    QDBusConnection conn = networkBus();
    if (!conn.isConnected())
        return;

    const QString service = nmServiceName();
    conn.connect(service, QString::fromLatin1(kNmPath),
                 QString::fromLatin1(kNmInterface), QStringLiteral("StateChanged"),
                 this, SLOT(onNmStateChanged(uint)));
    conn.connect(service, QString::fromLatin1(kNmPath),
                 QString::fromLatin1(kNmInterface), QStringLiteral("DeviceAdded"),
                 this, SLOT(onNmDeviceChanged(QDBusObjectPath)));
    conn.connect(service, QString::fromLatin1(kNmPath),
                 QString::fromLatin1(kNmInterface), QStringLiteral("DeviceRemoved"),
                 this, SLOT(onNmDeviceChanged(QDBusObjectPath)));
    conn.connect(service, QString::fromLatin1(kNmPath),
                 QString::fromLatin1(kPropsInterface), QStringLiteral("PropertiesChanged"),
                 this, SLOT(onNmPropertiesChanged(QString, QVariantMap, QStringList)));
    conn.connect(service, QString::fromLatin1(kNmSettingsPath),
                 QString::fromLatin1(kNmSettingsInterface), QStringLiteral("NewConnection"),
                 this, SLOT(onNmConnectionChanged(QDBusObjectPath)));
    conn.connect(service, QString::fromLatin1(kNmSettingsPath),
                 QString::fromLatin1(kNmSettingsInterface), QStringLiteral("ConnectionRemoved"),
                 this, SLOT(onNmConnectionChanged(QDBusObjectPath)));
    conn.connect(service, QString(),
                 QString::fromLatin1(kNmConnectionInterface), QStringLiteral("Updated"),
                 this, SLOT(onNmConnectionUpdated()));
    conn.connect(service, QString(),
                 QString::fromLatin1(kNmWirelessInterface), QStringLiteral("AccessPointAdded"),
                 this, SLOT(onNmAccessPointChanged(QDBusObjectPath)));
    conn.connect(service, QString(),
                 QString::fromLatin1(kNmWirelessInterface), QStringLiteral("AccessPointRemoved"),
                 this, SLOT(onNmAccessPointChanged(QDBusObjectPath)));
    m_nmSubscribed = true;
}

void NetworkBridge::onNmStateChanged(uint) { emit networkChanged(); }
void NetworkBridge::onNmDeviceChanged(const QDBusObjectPath &) { emit networkChanged(); }
void NetworkBridge::onNmConnectionChanged(const QDBusObjectPath &) { emit networkChanged(); }
void NetworkBridge::onNmConnectionUpdated() { emit networkChanged(); }
void NetworkBridge::onNmAccessPointChanged(const QDBusObjectPath &) { scheduleWifiAccessPointsChanged(); }

void NetworkBridge::scheduleWifiAccessPointsChanged()
{
    if (m_apDebounceTimer && !m_apDebounceTimer->isActive())
        m_apDebounceTimer->start();
}

void NetworkBridge::onNmPropertiesChanged(const QString &interface,
                                          const QVariantMap &changed,
                                          const QStringList &invalidated)
{
    Q_UNUSED(interface);
    if (!changed.isEmpty() || !invalidated.isEmpty())
        emit networkChanged();
}

QString NetworkBridge::prefixToMask(int prefix)
{
    if (prefix < 0 || prefix > 32)
        return {};
    const quint32 mask = prefix == 0 ? 0u : (~0u << (32 - prefix));
    return QHostAddress(mask).toString();
}

int NetworkBridge::maskToPrefix(const QString &mask, bool *ok)
{
    QHostAddress addr;
    if (!addr.setAddress(mask.trimmed()) || addr.protocol() != QAbstractSocket::IPv4Protocol) {
        if (ok)
            *ok = false;
        return 24;
    }
    const quint32 val = addr.toIPv4Address();
    // Verify contiguous leading 1-bits followed by 0-bits.
    const quint32 inv = ~val;
    if ((inv & (inv + 1u)) != 0u) {
        if (ok)
            *ok = false;
        return 24;
    }
    int bits = 0;
    for (int i = 31; i >= 0; --i) {
        if ((val & (1u << i)) != 0u)
            ++bits;
        else
            break;
    }
    if (ok)
        *ok = true;
    return bits;
}

QString NetworkBridge::securityLabel(const QString &keyMgmt)
{
    if (keyMgmt.isEmpty())
        return QStringLiteral("Open");
    if (keyMgmt == QLatin1String("sae"))
        return QStringLiteral("WPA3 Personal");
    if (keyMgmt == QLatin1String("wpa-psk"))
        return QStringLiteral("WPA2 Personal");
    if (keyMgmt == QLatin1String("wpa-eap") || keyMgmt == QLatin1String("wpa-eap-suite-b-192"))
        return QStringLiteral("WPA Enterprise");
    if (keyMgmt == QLatin1String("owe"))
        return QStringLiteral("Enhanced Open (OWE)");
    if (keyMgmt == QLatin1String("none"))
        return QStringLiteral("WEP");
    return keyMgmt;
}

QString NetworkBridge::apSecurityLabel(quint32 flags, quint32 wpaFlags, quint32 rsnFlags)
{
    if ((rsnFlags & kNmApSecKeyMgmtSae) != 0u)
        return QStringLiteral("WPA3 Personal");
    if ((rsnFlags & (kNmApSecKeyMgmt8021x | kNmApSecKeyMgmtEapSuiteB192)) != 0u
        || (wpaFlags & kNmApSecKeyMgmt8021x) != 0u) {
        return QStringLiteral("WPA Enterprise");
    }
    if ((rsnFlags & kNmApSecKeyMgmtPsk) != 0u)
        return QStringLiteral("WPA2 Personal");
    if ((wpaFlags & kNmApSecKeyMgmtPsk) != 0u)
        return QStringLiteral("WPA Personal");
    if ((rsnFlags & (kNmApSecKeyMgmtOwe | kNmApSecKeyMgmtOweTm)) != 0u)
        return QStringLiteral("OWE");
    if (rsnFlags != 0u)
        return QStringLiteral("WPA2 Personal");
    if (wpaFlags != 0u)
        return QStringLiteral("WPA Personal");
    if ((flags & kNmApFlagsPrivacy) != 0u)
        return QStringLiteral("WEP");
    return QStringLiteral("Open");
}

QString NetworkBridge::ipv4FromNetworkOrder(quint32 addr)
{
    if (addr == 0)
        return {};
    return QHostAddress(ntohl(addr)).toString();
}

quint32 NetworkBridge::ipv4ToNetworkOrder(const QString &addr, bool *ok)
{
    QHostAddress host;
    if (!host.setAddress(addr.trimmed()) || host.protocol() != QAbstractSocket::IPv4Protocol) {
        if (ok)
            *ok = false;
        return 0;
    }
    if (ok)
        *ok = true;
    return htonl(host.toIPv4Address());
}

bool NetworkBridge::isValidIfname(const QString &ifname)
{
    if (ifname.isEmpty() || ifname.size() > 15)
        return false;
    if (ifname == QLatin1String(".") || ifname == QLatin1String(".."))
        return false;
    for (const QChar c : ifname) {
        const char16_t ch = c.unicode();
        const bool ok = (ch >= 'A' && ch <= 'Z')
            || (ch >= 'a' && ch <= 'z')
            || (ch >= '0' && ch <= '9')
            || ch == '_' || ch == '.' || ch == ':' || ch == '-';
        if (!ok)
            return false;
    }
    return true;
}

bool NetworkBridge::isValidPacUrl(const QString &url)
{
    if (url.isEmpty() || url.size() > 2048 || lerp::core::dbus::hasControlChars(url))
        return false;
    const QUrl parsed(url, QUrl::StrictMode);
    if (!parsed.isValid())
        return false;
    const QString scheme = parsed.scheme().toLower();
    if (scheme != QLatin1String("http") && scheme != QLatin1String("https"))
        return false;
    if (parsed.host().isEmpty())
        return false;
    return true;
}

bool NetworkBridge::isValidWifiSsid(const QString &ssid)
{
    if (ssid.isEmpty() || lerp::core::dbus::hasControlChars(ssid))
        return false;
    const QByteArray utf8 = ssid.toUtf8();
    return utf8.size() >= 1 && utf8.size() <= 32;
}

bool NetworkBridge::isValidWifiPassphrase(const QString &password)
{
    if (password.isEmpty() || lerp::core::dbus::hasControlChars(password))
        return false;
    const qsizetype len = password.size();
    if (len == 64) {
        for (const QChar c : password) {
            const char16_t u = c.unicode();
            const bool isHex = (u >= '0' && u <= '9')
                || (u >= 'a' && u <= 'f')
                || (u >= 'A' && u <= 'F');
            if (!isHex)
                return false;
        }
        return true;
    }
    if (len < 8 || len > 63)
        return false;
    for (const QChar c : password) {
        const char16_t u = c.unicode();
        if (u < 0x20 || u > 0x7e)
            return false;
    }
    return true;
}

bool NetworkBridge::isValidSaePassphrase(const QString &password)
{
    if (password.isEmpty() || lerp::core::dbus::hasControlChars(password))
        return false;
    const QByteArray utf8 = password.toUtf8();
    return !utf8.isEmpty() && utf8.size() <= 256;
}

lerp::core::WifiStateInfo NetworkBridge::wifiStateTyped()
{
    ensureNmSubscribed();
    return queryWifiStateOnBus(networkBus(), nmServiceName());
}

void NetworkBridge::refreshWifiState()
{
    ensureNmSubscribed();
    const QDBusConnection::BusType busType = networkBusType();
    const QString service = nmServiceName();
    m_async.run(
        QStringLiteral("wifiState"),
        [busType, service]() {
            lerp::core::dbus::ScopedConnection scoped(busType, "lerp-nm-wifistate");
            return queryWifiStateOnBus(scoped.connection(), service);
        },
        [this](lerp::core::WifiStateInfo state) {
            emit wifiStateInfoReady(state);
        });
}

QVariantMap NetworkBridge::wifiAdvanced()
{
    ensureNmSubscribed();
    return queryWifiAdvancedOnBus(networkBus(), nmServiceName());
}

void NetworkBridge::refreshWifiAdvanced()
{
    ensureNmSubscribed();
    const QDBusConnection::BusType busType = networkBusType();
    const QString service = nmServiceName();
    m_async.run(
        QStringLiteral("wifiAdvanced"),
        [busType, service]() {
            lerp::core::dbus::ScopedConnection scoped(busType, "lerp-nm-wifiadv");
            return queryWifiAdvancedOnBus(scoped.connection(), service);
        },
        [this](QVariantMap info) {
            emit wifiAdvancedReady(info);
        });
}

QVariantMap NetworkBridge::wifiDetails(const QString &ssidQuery)
{
    ensureNmSubscribed();
    return queryWifiDetailsOnBus(networkBus(), nmServiceName(), ssidQuery);
}

void NetworkBridge::refreshWifiDetails(const QString &ssid)
{
    ensureNmSubscribed();
    const QDBusConnection::BusType busType = networkBusType();
    const QString service = nmServiceName();
    m_async.run(
        QStringLiteral("wifiDetails"),
        [busType, service, ssid]() {
            lerp::core::dbus::ScopedConnection scoped(busType, "lerp-nm-wifidetails");
            return queryWifiDetailsOnBus(scoped.connection(), service, ssid);
        },
        [this, ssid](QVariantMap info) {
            emit wifiDetailsReady(ssid, info);
        });
}

QVector<lerp::core::WifiAccessPointInfo> NetworkBridge::wifiAccessPointsTyped()
{
    ensureNmSubscribed();
    return queryWifiAccessPointsOnBus(networkBus(), nmServiceName());
}

void NetworkBridge::refreshWifiAccessPoints()
{
    ensureNmSubscribed();
    const QDBusConnection::BusType busType = networkBusType();
    const QString service = nmServiceName();
    m_async.run(
        QStringLiteral("wifiAccessPoints"),
        [busType, service]() {
            lerp::core::dbus::ScopedConnection scoped(busType, "lerp-nm-aps");
            return queryWifiAccessPointsOnBus(scoped.connection(), service);
        },
        [this](QVector<lerp::core::WifiAccessPointInfo> aps) {
            emit wifiAccessPointsInfoReady(aps);
        });
}

QVector<lerp::core::NetworkServiceInfo> NetworkBridge::servicesTyped()
{
    ensureNmSubscribed();
    return queryServicesOnBus(networkBus(), nmServiceName());
}

void NetworkBridge::refreshServices()
{
    ensureNmSubscribed();
    const QDBusConnection::BusType busType = networkBusType();
    const QString service = nmServiceName();
    m_async.run(
        QStringLiteral("services"),
        [busType, service]() {
            lerp::core::dbus::ScopedConnection scoped(busType, "lerp-nm-services");
            return queryServicesOnBus(scoped.connection(), service);
        },
        [this](QVector<lerp::core::NetworkServiceInfo> result) {
            emit servicesInfoReady(result);
        });
}

QVariantList NetworkBridge::vpnList()
{
    ensureNmSubscribed();
    return queryVpnListOnBus(networkBus(), nmServiceName());
}

void NetworkBridge::refreshVpnList()
{
    ensureNmSubscribed();
    const QDBusConnection::BusType busType = networkBusType();
    const QString service = nmServiceName();
    m_async.run(
        QStringLiteral("vpnList"),
        [busType, service]() {
            lerp::core::dbus::ScopedConnection scoped(busType, "lerp-nm-vpns");
            return queryVpnListOnBus(scoped.connection(), service);
        },
        [this](QVariantList vpns) {
            emit vpnListReady(vpns);
        });
}

void NetworkBridge::cancelPending()
{
    m_async.cancelAll();
}

QVariantMap NetworkBridge::vpnDetails(const QString &nameOrUuid)
{
    ensureNmSubscribed();
    return queryVpnDetailsOnBus(networkBus(), nmServiceName(), nameOrUuid);
}

void NetworkBridge::refreshVpnDetails(const QString &nameOrUuid)
{
    ensureNmSubscribed();
    const QDBusConnection::BusType busType = networkBusType();
    const QString service = nmServiceName();
    m_async.run(
        QStringLiteral("vpnDetails"),
        [busType, service, nameOrUuid]() {
            lerp::core::dbus::ScopedConnection scoped(busType, "lerp-nm-vpndetails");
            return queryVpnDetailsOnBus(scoped.connection(), service, nameOrUuid);
        },
        [this, nameOrUuid](QVariantMap info) {
            emit vpnDetailsReady(nameOrUuid, info);
        });
}

void NetworkBridge::callNmAsync(const QDBusConnection &conn,
                                const QDBusMessage &msg,
                                const QString &op,
                                const QString &fallbackError,
                                bool scheduleApRefresh,
                                std::function<bool(const QDBusError &err)> onError)
{
    auto *watcher = new QDBusPendingCallWatcher(
        const_cast<QDBusConnection &>(conn).asyncCall(msg, kInteractiveTimeoutMs), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, op, fallbackError, scheduleApRefresh, onError = std::move(onError)](
                QDBusPendingCallWatcher *w) {
                w->deleteLater();
                const QDBusMessage reply = w->reply();
                if (reply.type() == QDBusMessage::ReplyMessage) {
                    emit operationFinished(op, true, QString());
                    emit networkChanged();
                    if (scheduleApRefresh)
                        scheduleWifiAccessPointsChanged();
                    return;
                }
                const QDBusError err(reply);
                if (onError && onError(err))
                    return;
                emit operationFinished(op, false, lerp::core::dbus::formatError(err, fallbackError));
            });
}

void NetworkBridge::setWifiEnabled(bool enabled)
{
    ensureNmSubscribed();
    const QString op = QStringLiteral("setWifiEnabled");
    QDBusConnection conn = networkBus();
    if (!conn.isConnected()) {
        emit operationFinished(op, false, QStringLiteral("D-Bus is not connected."));
        return;
    }

    QDBusMessage msg = QDBusMessage::createMethodCall(
        nmServiceName(), QString::fromLatin1(kNmPath),
        QString::fromLatin1(kPropsInterface), QStringLiteral("Set"));
    msg.setInteractiveAuthorizationAllowed(true);
    msg << QString::fromLatin1(kNmInterface) << QStringLiteral("WirelessEnabled")
        << QVariant::fromValue(QDBusVariant(enabled));

    callNmAsync(conn, msg, op, QStringLiteral("Failed to toggle Wi-Fi."));
}

void NetworkBridge::requestWifiScan()
{
    ensureNmSubscribed();
    const QString op = QStringLiteral("requestWifiScan");
    QDBusConnection conn = networkBus();
    if (!conn.isConnected()) {
        emit operationFinished(op, false, QStringLiteral("D-Bus is not connected."));
        return;
    }

    const QString service = nmServiceName();
    const WifiDeviceInfo wdev = findPrimaryWifiDevice(conn, service);
    if (!lerp::core::dbus::isValidObjectPath(wdev.path)) {
        emit operationFinished(op, false, QStringLiteral("No Wi-Fi device found."));
        return;
    }

    QDBusMessage msg = QDBusMessage::createMethodCall(
        service, wdev.path,
        QString::fromLatin1(kNmWirelessInterface), QStringLiteral("RequestScan"));
    msg.setInteractiveAuthorizationAllowed(true);
    msg << QVariantMap{};

    callNmAsync(conn, msg, op, QStringLiteral("Failed to scan for Wi-Fi networks."), true,
                [this, op](const QDBusError &err) {
                    const QString errMsg = err.message();
                    const bool scanCooldown =
                        err.name() == QLatin1String("org.freedesktop.NetworkManager.Device.NotAllowed")
                        && (errMsg.contains(QLatin1String("immediately following previous scan"), Qt::CaseInsensitive)
                            || errMsg.contains(QLatin1String("already scanning"), Qt::CaseInsensitive));
                    if (!scanCooldown)
                        return false;
                    emit operationFinished(op, true, QString());
                    scheduleWifiAccessPointsChanged();
                    return true;
                });
}

void NetworkBridge::connectWifi(const QString &ssid, const QString &password)
{
    const QString op = QStringLiteral("connectWifi");
    if (!isValidWifiSsid(ssid)) {
        emit operationFinished(op, false, QStringLiteral("Invalid Wi-Fi network name."));
        return;
    }
    if (!password.isEmpty() && lerp::core::dbus::hasControlChars(password)) {
        emit operationFinished(op, false, QStringLiteral("Invalid Wi-Fi passphrase."));
        return;
    }

    ensureNmSubscribed();
    QDBusConnection conn = networkBus();
    if (!conn.isConnected()) {
        emit operationFinished(op, false, QStringLiteral("D-Bus is not connected."));
        return;
    }

    const QString service = nmServiceName();
    const WifiDeviceInfo wdev = findPrimaryWifiDevice(conn, service);
    if (!lerp::core::dbus::isValidObjectPath(wdev.path)) {
        emit operationFinished(op, false, QStringLiteral("No Wi-Fi device found."));
        return;
    }

    MatchedConnection matched = findConnection(conn, service, ssid,
                                               QStringLiteral("802-11-wireless"));
    if (password.isEmpty() && !matched.path.isEmpty()) {
        QDBusMessage msg = QDBusMessage::createMethodCall(
            service, QString::fromLatin1(kNmPath),
            QString::fromLatin1(kNmInterface), QStringLiteral("ActivateConnection"));
        msg.setInteractiveAuthorizationAllowed(true);
        msg << QVariant::fromValue(QDBusObjectPath(matched.path))
            << QVariant::fromValue(QDBusObjectPath(wdev.path))
            << QVariant::fromValue(QDBusObjectPath(QStringLiteral("/")));

        callNmAsync(conn, msg, op, QStringLiteral("Failed to connect to Wi-Fi network."), true);
        return;
    }

    QString bestApPath = QStringLiteral("/");
    int bestSignal = -1;
    quint32 bestFlags = 0u;
    quint32 bestWpaFlags = 0u;
    quint32 bestRsnFlags = 0u;
    bool foundAp = false;
    const QByteArray wantedSsidBytes = ssid.toUtf8();
    for (const QDBusObjectPath &apObj : listAccessPointPaths(conn, service, wdev.path)) {
        const QString apPath = apObj.path();
        if (!lerp::core::dbus::isValidObjectPath(apPath))
            continue;
        const QVariantMap props = dbusGetAll(conn, service, apPath,
                                             QString::fromLatin1(kNmAccessPointInterface));
        if (extractByteArray(props.value(QStringLiteral("Ssid"))) != wantedSsidBytes)
            continue;
        const int sig = qBound(0, props.value(QStringLiteral("Strength")).toInt(), 100);
        if (sig > bestSignal) {
            bestSignal = sig;
            bestApPath = apPath;
            bestFlags = props.value(QStringLiteral("Flags")).toUInt();
            bestWpaFlags = props.value(QStringLiteral("WpaFlags")).toUInt();
            bestRsnFlags = props.value(QStringLiteral("RsnFlags")).toUInt();
            foundAp = true;
        }
    }

    if (foundAp && isApEnterpriseOnly(bestWpaFlags, bestRsnFlags)) {
        emit operationFinished(
            op, false,
            QStringLiteral("Enterprise (802.1X) networks must be configured with an identity/certificate profile."));
        return;
    }
    if (foundAp && isApWepOnly(bestFlags, bestWpaFlags, bestRsnFlags)) {
        emit operationFinished(op, false, QStringLiteral("WEP networks are unsupported."));
        return;
    }

    const bool apOweOnly = foundAp && isApOweOnly(bestFlags, bestWpaFlags, bestRsnFlags);
    const bool apPureOwe = foundAp && isApPureOwe(bestWpaFlags, bestRsnFlags);
    const bool apRequiresPassword = foundAp && !apOweOnly
        && (isApPskOrSae(bestWpaFlags, bestRsnFlags)
            || (bestFlags & kNmApFlagsPrivacy) != 0u
            || bestWpaFlags != 0u
            || bestRsnFlags != 0u);

    if (password.isEmpty() && apRequiresPassword) {
        emit operationFinished(op, false, QStringLiteral("A password is required for this network."));
        return;
    }

    const QString existingKeyMgmt = !matched.path.isEmpty()
        ? matched.settings.value(QStringLiteral("802-11-wireless-security"))
              .value(QStringLiteral("key-mgmt")).toString()
        : QString();
    const bool saeOnly = foundAp
        ? isApSaeOnly(bestWpaFlags, bestRsnFlags)
        : (existingKeyMgmt == QLatin1String("sae"));

    if (!password.isEmpty()) {
        if (saeOnly) {
            if (!isValidSaePassphrase(password)) {
                emit operationFinished(
                    op, false,
                    QStringLiteral("WPA3 passphrase must be 1-256 bytes without control characters."));
                return;
            }
        } else if (!isValidWifiPassphrase(password)) {
            emit operationFinished(
                op, false,
                QStringLiteral("Wi-Fi passphrase must be 8-63 ASCII characters or 64 hex digits."));
            return;
        }
    }

    if (!password.isEmpty() && !matched.path.isEmpty()) {
        if (matched.hadUnsupported) {
            emit operationFinished(op, false, QString::fromLatin1(kUnsupportedSettingsError));
            return;
        }
        QVariantMap sec = matched.settings.value(QStringLiteral("802-11-wireless-security"));
        sec.insert(QStringLiteral("key-mgmt"), saeOnly ? QStringLiteral("sae") : QStringLiteral("wpa-psk"));
        sec.insert(QStringLiteral("psk"), password);
        sec.remove(QStringLiteral("psk-flags"));
        matched.settings.insert(QStringLiteral("802-11-wireless-security"), sec);

        const QString conPath = matched.path;
        const QString devPath = wdev.path;
        updateConnectionAsync(
            this, conn, service, conPath, matched.settings,
            QStringLiteral("Failed to update Wi-Fi credentials."),
            [this, op, service, conPath, devPath, bestApPath](bool ok, const QString &error) {
                if (!ok) {
                    emit operationFinished(op, false, error);
                    return;
                }
                QDBusConnection bus = networkBus();
                QDBusMessage act = QDBusMessage::createMethodCall(
                    service, QString::fromLatin1(kNmPath),
                    QString::fromLatin1(kNmInterface), QStringLiteral("ActivateConnection"));
                act.setInteractiveAuthorizationAllowed(true);
                act << QVariant::fromValue(QDBusObjectPath(conPath))
                    << QVariant::fromValue(QDBusObjectPath(devPath))
                    << QVariant::fromValue(QDBusObjectPath(bestApPath));
                callNmAsync(bus, act, op, QStringLiteral("Failed to connect to Wi-Fi network."), true);
            });
        return;
    }

    NMSettingsMap settings;
    QVariantMap con{
        {QStringLiteral("id"), ssid},
        {QStringLiteral("type"), QStringLiteral("802-11-wireless")},
        {QStringLiteral("uuid"), QUuid::createUuid().toString(QUuid::WithoutBraces)},
        {QStringLiteral("autoconnect"), true},
    };
    applyDefaultUserScope(&con, conn, service);
    settings.insert(QStringLiteral("connection"), con);
    settings.insert(QStringLiteral("802-11-wireless"), QVariantMap{
        {QStringLiteral("ssid"), wantedSsidBytes},
        {QStringLiteral("mode"), QStringLiteral("infrastructure")},
    });
    if (!password.isEmpty()) {
        settings.insert(QStringLiteral("802-11-wireless-security"), QVariantMap{
            {QStringLiteral("key-mgmt"), saeOnly ? QStringLiteral("sae") : QStringLiteral("wpa-psk")},
            {QStringLiteral("psk"), password},
        });
    } else if (apPureOwe) {
        settings.insert(QStringLiteral("802-11-wireless-security"), QVariantMap{
            {QStringLiteral("key-mgmt"), QStringLiteral("owe")},
        });
    }

    QDBusMessage msg = QDBusMessage::createMethodCall(
        service, QString::fromLatin1(kNmPath),
        QString::fromLatin1(kNmInterface), QStringLiteral("AddAndActivateConnection"));
    msg.setInteractiveAuthorizationAllowed(true);
    msg << QVariant::fromValue(settings)
        << QVariant::fromValue(QDBusObjectPath(wdev.path))
        << QVariant::fromValue(QDBusObjectPath(bestApPath));

    callNmAsync(conn, msg, op, QStringLiteral("Failed to connect to Wi-Fi network."), true);
}

void NetworkBridge::setWifiDeviceAutoconnect(bool autoconnect)
{
    ensureNmSubscribed();
    const QString op = QStringLiteral("setWifiDeviceAutoconnect");
    QDBusConnection conn = networkBus();
    if (!conn.isConnected()) {
        emit operationFinished(op, false, QStringLiteral("D-Bus is not connected."));
        return;
    }

    const QString service = nmServiceName();
    const WifiDeviceInfo wdev = findPrimaryWifiDevice(conn, service);
    if (!lerp::core::dbus::isValidObjectPath(wdev.path)) {
        emit operationFinished(op, false, QStringLiteral("No Wi-Fi device found."));
        return;
    }

    QDBusMessage msg = QDBusMessage::createMethodCall(
        service, wdev.path, QString::fromLatin1(kPropsInterface), QStringLiteral("Set"));
    msg.setInteractiveAuthorizationAllowed(true);
    msg << QString::fromLatin1(kNmDeviceInterface) << QStringLiteral("Autoconnect")
        << QVariant::fromValue(QDBusVariant(autoconnect));

    callNmAsync(conn, msg, op, QStringLiteral("Failed to update Wi-Fi autoconnect."));
}

void NetworkBridge::setHotspotAutoconnect(bool autoconnect)
{
    ensureNmSubscribed();
    const QString op = QStringLiteral("setHotspotAutoconnect");
    QDBusConnection conn = networkBus();
    if (!conn.isConnected()) {
        emit operationFinished(op, false, QStringLiteral("D-Bus is not connected."));
        return;
    }

    const QString service = nmServiceName();
    struct PendingUpdate
    {
        QString path;
        NMSettingsMap settings;
    };
    QList<PendingUpdate> updates;
    QString unsupportedError;

    for (const QDBusObjectPath &cp : listConnectionPaths(conn, service)) {
        bool ok = false;
        bool hadUnsupported = false;
        NMSettingsMap settings = getConnectionSettings(conn, service, cp.path(), &ok, &hadUnsupported);
        if (!ok)
            continue;
        QVariantMap con = settings.value(QStringLiteral("connection"));
        if (con.value(QStringLiteral("type")).toString() != QLatin1String("802-11-wireless"))
            continue;
        if (con.value(QStringLiteral("metered")).toInt() != 1)
            continue;
        if (hadUnsupported) {
            if (unsupportedError.isEmpty())
                unsupportedError = QString::fromLatin1(kUnsupportedSettingsError);
            continue;
        }
        con.insert(QStringLiteral("autoconnect"), autoconnect);
        settings.insert(QStringLiteral("connection"), con);
        updates.append(PendingUpdate{cp.path(), std::move(settings)});
    }

    if (updates.isEmpty()) {
        if (!unsupportedError.isEmpty())
            emit operationFinished(op, false, unsupportedError);
        else
            emit operationFinished(op, true, QString());
        return;
    }

    struct BatchState
    {
        int remaining = 0;
        bool ok = true;
        bool anySucceeded = false;
        QString error;
    };
    auto state = std::make_shared<BatchState>();
    state->remaining = updates.size();
    if (!unsupportedError.isEmpty()) {
        state->ok = false;
        state->error = unsupportedError;
    }

    for (const PendingUpdate &u : updates) {
        updateConnectionAsync(
            this, conn, service, u.path, u.settings,
            QStringLiteral("Failed to update hotspot autoconnect."),
            [this, op, state](bool ok, const QString &error) {
                if (ok) {
                    state->anySucceeded = true;
                } else {
                    state->ok = false;
                    if (state->error.isEmpty())
                        state->error = error;
                }
                if (--state->remaining == 0) {
                    emit operationFinished(op, state->ok, state->error);
                    if (state->anySucceeded)
                        emit networkChanged();
                }
            });
    }
}

void NetworkBridge::activateConnection(const QString &uuidOrName, bool up)
{
    const QString op = QStringLiteral("activateConnection");
    if (uuidOrName.trimmed().isEmpty()) {
        emit operationFinished(op, false, QStringLiteral("Connection identifier is required."));
        return;
    }
    ensureNmSubscribed();
    QDBusConnection conn = networkBus();
    if (!conn.isConnected()) {
        emit operationFinished(op, false, QStringLiteral("D-Bus is not connected."));
        return;
    }
    const QString service = nmServiceName();

    if (up) {
        const MatchedConnection matched = findConnection(conn, service, uuidOrName);
        if (matched.path.isEmpty()) {
            emit operationFinished(op, false,
                                   QStringLiteral("Connection not found: %1").arg(uuidOrName));
            return;
        }
        QDBusMessage msg = QDBusMessage::createMethodCall(
            service, QString::fromLatin1(kNmPath),
            QString::fromLatin1(kNmInterface), QStringLiteral("ActivateConnection"));
        msg.setInteractiveAuthorizationAllowed(true);
        msg << QVariant::fromValue(QDBusObjectPath(matched.path))
            << QVariant::fromValue(QDBusObjectPath(QStringLiteral("/")))
            << QVariant::fromValue(QDBusObjectPath(QStringLiteral("/")));

        callNmAsync(conn, msg, op, QStringLiteral("Failed to activate connection."));
        return;
    }

    const QVariantMap nmProps = dbusGetAll(conn, service, QString::fromLatin1(kNmPath),
                                           QString::fromLatin1(kNmInterface));
    const MatchedConnection matched = findConnection(conn, service, uuidOrName);
    QString activePath;
    for (const ActiveConInfo &ac : listActiveConnections(conn, service, nmProps)) {
        if ((!matched.path.isEmpty() && ac.conPath == matched.path)
            || ac.uuid == uuidOrName || ac.id == uuidOrName) {
            activePath = ac.path;
            break;
        }
    }
    if (!lerp::core::dbus::isValidObjectPath(activePath)) {
        emit operationFinished(op, true, QString());
        return;
    }

    QDBusMessage msg = QDBusMessage::createMethodCall(
        service, QString::fromLatin1(kNmPath),
        QString::fromLatin1(kNmInterface), QStringLiteral("DeactivateConnection"));
    msg.setInteractiveAuthorizationAllowed(true);
    msg << QVariant::fromValue(QDBusObjectPath(activePath));

    callNmAsync(conn, msg, op, QStringLiteral("Failed to deactivate connection."));
}

void NetworkBridge::deleteConnection(const QString &uuidOrName)
{
    const QString op = QStringLiteral("deleteConnection");
    if (uuidOrName.trimmed().isEmpty()) {
        emit operationFinished(op, false, QStringLiteral("Connection identifier is required."));
        return;
    }
    ensureNmSubscribed();
    QDBusConnection conn = networkBus();
    if (!conn.isConnected()) {
        emit operationFinished(op, false, QStringLiteral("D-Bus is not connected."));
        return;
    }

    const QString service = nmServiceName();
    const MatchedConnection matched = findConnection(conn, service, uuidOrName);
    if (matched.path.isEmpty()) {
        emit operationFinished(op, false,
                               QStringLiteral("Connection not found: %1").arg(uuidOrName));
        return;
    }

    QDBusMessage msg = QDBusMessage::createMethodCall(
        service, matched.path, QString::fromLatin1(kNmConnectionInterface), QStringLiteral("Delete"));
    msg.setInteractiveAuthorizationAllowed(true);

    callNmAsync(conn, msg, op, QStringLiteral("Failed to delete connection."));
}

void NetworkBridge::setConnectionAutoconnect(const QString &uuidOrName, bool autoconnect)
{
    const QString op = QStringLiteral("setConnectionAutoconnect");
    if (uuidOrName.trimmed().isEmpty()) {
        emit operationFinished(op, false, QStringLiteral("Connection identifier is required."));
        return;
    }
    ensureNmSubscribed();
    QDBusConnection conn = networkBus();
    if (!conn.isConnected()) {
        emit operationFinished(op, false, QStringLiteral("D-Bus is not connected."));
        return;
    }

    const QString service = nmServiceName();
    MatchedConnection matched = findConnection(conn, service, uuidOrName);
    if (matched.path.isEmpty()) {
        emit operationFinished(op, false,
                               QStringLiteral("Connection not found: %1").arg(uuidOrName));
        return;
    }
    if (matched.hadUnsupported) {
        emit operationFinished(op, false, QString::fromLatin1(kUnsupportedSettingsError));
        return;
    }

    QVariantMap con = matched.settings.value(QStringLiteral("connection"));
    con.insert(QStringLiteral("autoconnect"), autoconnect);
    matched.settings.insert(QStringLiteral("connection"), con);

    updateConnectionAsync(
        this, conn, service, matched.path, matched.settings,
        QStringLiteral("Failed to update autoconnect."),
        [this, op](bool ok, const QString &error) {
            emit operationFinished(op, ok, error);
            if (ok)
                emit networkChanged();
        });
}

void NetworkBridge::setConnectionPriority(const QString &uuidOrName, int priority)
{
    const QString op = QStringLiteral("setConnectionPriority");
    if (uuidOrName.trimmed().isEmpty()) {
        emit operationFinished(op, false, QStringLiteral("Connection identifier is required."));
        return;
    }
    if (priority < -999 || priority > 999) {
        emit operationFinished(op, false,
                               QStringLiteral("Connection priority must be between -999 and 999."));
        return;
    }
    ensureNmSubscribed();
    QDBusConnection conn = networkBus();
    if (!conn.isConnected()) {
        emit operationFinished(op, false, QStringLiteral("D-Bus is not connected."));
        return;
    }

    const QString service = nmServiceName();
    MatchedConnection matched = findConnection(conn, service, uuidOrName);
    if (matched.path.isEmpty()) {
        emit operationFinished(op, false,
                               QStringLiteral("Connection not found: %1").arg(uuidOrName));
        return;
    }
    if (matched.hadUnsupported) {
        emit operationFinished(op, false, QString::fromLatin1(kUnsupportedSettingsError));
        return;
    }

    QVariantMap con = matched.settings.value(QStringLiteral("connection"));
    con.insert(QStringLiteral("autoconnect-priority"), static_cast<qint32>(priority));
    matched.settings.insert(QStringLiteral("connection"), con);

    updateConnectionAsync(
        this, conn, service, matched.path, matched.settings,
        QStringLiteral("Failed to update connection priority."),
        [this, op](bool ok, const QString &error) {
            emit operationFinished(op, ok, error);
            if (ok)
                emit networkChanged();
        });
}

void NetworkBridge::setServiceOrder(const QStringList &conNames)
{
    const QString op = QStringLiteral("setServiceOrder");
    if (conNames.isEmpty()) {
        emit operationFinished(op, true, QString());
        return;
    }
    ensureNmSubscribed();

    QDBusConnection conn = networkBus();
    if (!conn.isConnected()) {
        emit operationFinished(op, false, QStringLiteral("D-Bus is not connected."));
        return;
    }

    const QString service = nmServiceName();
    struct PendingUpdate
    {
        QString path;
        NMSettingsMap settings;
    };
    QList<PendingUpdate> updates;
    QString firstError;

    qint64 metric = 100;
    for (const QString &name : conNames) {
        if (name.trimmed().isEmpty()) {
            if (firstError.isEmpty())
                firstError = QStringLiteral("Connection identifier is required.");
            metric += 100;
            continue;
        }
        MatchedConnection matched = findConnection(conn, service, name);
        if (matched.path.isEmpty()) {
            if (firstError.isEmpty())
                firstError = QStringLiteral("Connection not found: %1").arg(name);
            metric += 100;
            continue;
        }
        if (matched.hadUnsupported) {
            if (firstError.isEmpty())
                firstError = QString::fromLatin1(kUnsupportedSettingsError);
            metric += 100;
            continue;
        }
        QVariantMap ipv4 = matched.settings.value(QStringLiteral("ipv4"));
        ipv4.insert(QStringLiteral("route-metric"), metric);
        matched.settings.insert(QStringLiteral("ipv4"), ipv4);
        updates.append(PendingUpdate{matched.path, std::move(matched.settings)});
        metric += 100;
    }

    if (updates.isEmpty()) {
        emit operationFinished(op, false,
                               firstError.isEmpty() ? QStringLiteral("No matching connections found.") : firstError);
        return;
    }

    struct BatchState
    {
        int remaining = 0;
        bool ok = true;
        bool anySucceeded = false;
        QString error;
    };
    auto state = std::make_shared<BatchState>();
    state->remaining = updates.size();
    if (!firstError.isEmpty()) {
        state->ok = false;
        state->error = firstError;
    }

    for (const PendingUpdate &u : updates) {
        updateConnectionAsync(
            this, conn, service, u.path, u.settings,
            QStringLiteral("Failed to update route metric."),
            [this, op, state](bool ok, const QString &error) {
                if (ok) {
                    state->anySucceeded = true;
                } else {
                    state->ok = false;
                    if (state->error.isEmpty())
                        state->error = error;
                }
                if (--state->remaining == 0) {
                    emit operationFinished(op, state->ok, state->error);
                    if (state->anySucceeded)
                        emit networkChanged();
                }
            });
    }
}

void NetworkBridge::addService(const QString &type, const QString &name, const QString &ifname)
{
    const QString op = QStringLiteral("addService");
    const QString trimmedName = name.trimmed();
    const QString trimmedType = type.trimmed().toLower();
    const QString trimmedIfname = ifname.trimmed();

    if (trimmedName.isEmpty()) {
        emit operationFinished(op, false, QStringLiteral("Service name is required."));
        return;
    }
    if (trimmedName.size() > 128 || lerp::core::dbus::hasControlChars(name)) {
        emit operationFinished(op, false, QStringLiteral("Invalid service name."));
        return;
    }
    if (lerp::core::dbus::hasControlChars(ifname)) {
        emit operationFinished(op, false, QStringLiteral("Invalid network interface name."));
        return;
    }

    NMSettingsMap settings;
    QVariantMap con = {
        {QStringLiteral("id"), trimmedName},
        {QStringLiteral("uuid"), QUuid::createUuid().toString(QUuid::WithoutBraces)},
    };

    if (trimmedType == QLatin1String("ethernet") || trimmedType == QLatin1String("802-3-ethernet")) {
        con.insert(QStringLiteral("type"), QStringLiteral("802-3-ethernet"));
        if (!trimmedIfname.isEmpty() && trimmedIfname != QLatin1String("*")) {
            if (!isValidIfname(trimmedIfname)) {
                emit operationFinished(op, false, QStringLiteral("Invalid network interface name."));
                return;
            }
            con.insert(QStringLiteral("interface-name"), trimmedIfname);
        }
        settings.insert(QStringLiteral("802-3-ethernet"), QVariantMap{});
    } else if (trimmedType == QLatin1String("bridge")) {
        if (!trimmedIfname.isEmpty() && !isValidIfname(trimmedIfname)) {
            emit operationFinished(op, false, QStringLiteral("Invalid network interface name."));
            return;
        }
        con.insert(QStringLiteral("type"), QStringLiteral("bridge"));
        con.insert(QStringLiteral("interface-name"),
                   trimmedIfname.isEmpty() ? QStringLiteral("br0") : trimmedIfname);
        settings.insert(QStringLiteral("bridge"), QVariantMap{});
    } else if (trimmedType == QLatin1String("bond")) {
        if (!trimmedIfname.isEmpty() && !isValidIfname(trimmedIfname)) {
            emit operationFinished(op, false, QStringLiteral("Invalid network interface name."));
            return;
        }
        con.insert(QStringLiteral("type"), QStringLiteral("bond"));
        con.insert(QStringLiteral("interface-name"),
                   trimmedIfname.isEmpty() ? QStringLiteral("bond0") : trimmedIfname);
        settings.insert(QStringLiteral("bond"), QVariantMap{});
    } else if (trimmedType == QLatin1String("vlan")) {
        if (trimmedIfname.isEmpty()) {
            emit operationFinished(op, false, QStringLiteral("Parent interface is required for VLAN."));
            return;
        }
        if (!isValidIfname(trimmedIfname)) {
            emit operationFinished(op, false, QStringLiteral("Invalid parent interface name for VLAN."));
            return;
        }
        con.insert(QStringLiteral("type"), QStringLiteral("vlan"));
        settings.insert(QStringLiteral("vlan"), QVariantMap{
            {QStringLiteral("parent"), trimmedIfname},
            {QStringLiteral("id"), static_cast<quint32>(10)},
        });
    } else {
        emit operationFinished(op, false, QStringLiteral("Unsupported service type: %1").arg(type));
        return;
    }

    ensureNmSubscribed();
    QDBusConnection conn = networkBus();
    if (!conn.isConnected()) {
        emit operationFinished(op, false, QStringLiteral("D-Bus is not connected."));
        return;
    }

    applyDefaultUserScope(&con, conn, nmServiceName());
    settings.insert(QStringLiteral("connection"), con);
    settings.insert(QStringLiteral("ipv4"), QVariantMap{{QStringLiteral("method"), QStringLiteral("auto")}});
    settings.insert(QStringLiteral("ipv6"), QVariantMap{{QStringLiteral("method"), QStringLiteral("auto")}});

    QDBusMessage msg = QDBusMessage::createMethodCall(
        nmServiceName(), QString::fromLatin1(kNmSettingsPath),
        QString::fromLatin1(kNmSettingsInterface), QStringLiteral("AddConnection"));
    msg.setInteractiveAuthorizationAllowed(true);
    msg << QVariant::fromValue(settings);

    callNmAsync(conn, msg, op, QStringLiteral("Failed to create network service."));
}

void NetworkBridge::renewWifiLease(const QString &ssid)
{
    const QString op = QStringLiteral("renewWifiLease");
    if (ssid.trimmed().isEmpty()) {
        emit operationFinished(op, false, QStringLiteral("Connection identifier is required."));
        return;
    }
    ensureNmSubscribed();
    QDBusConnection conn = networkBus();
    if (!conn.isConnected()) {
        emit operationFinished(op, false, QStringLiteral("D-Bus is not connected."));
        return;
    }

    const QString service = nmServiceName();
    const MatchedConnection matched = findConnection(conn, service, ssid,
                                                     QStringLiteral("802-11-wireless"));
    if (matched.path.isEmpty()) {
        emit operationFinished(op, false, QStringLiteral("Wi-Fi connection not found: %1").arg(ssid));
        return;
    }

    const QString uuid = matched.settings.value(QStringLiteral("connection"))
                             .value(QStringLiteral("uuid")).toString();
    const QVariantMap nmProps = dbusGetAll(conn, service, QString::fromLatin1(kNmPath),
                                           QString::fromLatin1(kNmInterface));
    QString activeDevPath;
    for (const ActiveConInfo &ac : listActiveConnections(conn, service, nmProps)) {
        if (ac.conPath == matched.path || (!uuid.isEmpty() && ac.uuid == uuid)) {
            if (!ac.devicePaths.isEmpty())
                activeDevPath = ac.devicePaths.first();
            break;
        }
    }

    auto activateFallback = [this, op, service, conPath = matched.path, devPath = activeDevPath]() {
        QDBusConnection bus = networkBus();
        QDBusMessage msg = QDBusMessage::createMethodCall(
            service, QString::fromLatin1(kNmPath),
            QString::fromLatin1(kNmInterface), QStringLiteral("ActivateConnection"));
        msg.setInteractiveAuthorizationAllowed(true);
        msg << QVariant::fromValue(QDBusObjectPath(conPath))
            << QVariant::fromValue(QDBusObjectPath(devPath.isEmpty() ? QStringLiteral("/") : devPath))
            << QVariant::fromValue(QDBusObjectPath(QStringLiteral("/")));
        callNmAsync(bus, msg, op, QStringLiteral("Failed to renew DHCP lease."));
    };

    if (!lerp::core::dbus::isValidObjectPath(activeDevPath)) {
        activateFallback();
        return;
    }

    QDBusMessage msg = QDBusMessage::createMethodCall(
        service, activeDevPath, QString::fromLatin1(kNmDeviceInterface), QStringLiteral("Reapply"));
    msg.setInteractiveAuthorizationAllowed(true);
    msg << QVariant::fromValue(NMSettingsMap{})
        << static_cast<quint64>(0)
        << static_cast<quint32>(0);

    callNmAsync(conn, msg, op, QStringLiteral("Failed to renew DHCP lease."), false,
                [activateFallback](const QDBusError &err) {
                    if (lerp::core::dbus::isAuthCancelled(err))
                        return false;
                    activateFallback();
                    return true;
                });
}

namespace {

struct WifiDetailsPatch
{
    bool hasAutoconnect = false;
    bool autoconnect = false;

    bool hasMetered = false;
    qint32 meteredCode = 0;

    bool hasMac = false;
    QString normalizedMac;

    bool hasMtu = false;
    quint32 parsedMtu = 0;

    bool hasM4 = false;
    QString ipv4Method;
    QString manualIp;
    int manualPrefix = 24;
    QString manualGw;

    bool hasDhcpId = false;
    QString dhcpClientId;

    bool hasM6 = false;
    QString ipv6Method;

    bool hasDns = false;
    bool dnsCustom = false;
    NMUIntList dnsEncoded;

    bool hasSearch = false;
    QStringList searchDomains;

    bool hasProxy = false;
    bool proxyPacOn = false;
    bool proxyAutoOn = false;
    QString proxyPacUrl;
};

bool parseClonedMacPatch(const QVariantMap &changes, WifiDetailsPatch *patch, QString *error)
{
    static const QSet<QString> kValidClonedMacModes = {
        QStringLiteral("permanent"),
        QStringLiteral("preserve"),
        QStringLiteral("random"),
        QStringLiteral("stable"),
        QStringLiteral("stable-ssid"),
    };
    const QVariant macVal = lookupChange(changes, "clonedMac", "cloned_mac", &patch->hasMac);
    if (!patch->hasMac)
        return true;

    const QString rawMac = macVal.toString();
    if (lerp::core::dbus::hasControlChars(rawMac)) {
        *error = QStringLiteral("Invalid cloned MAC address or mode.");
        return false;
    }
    const QString mode = rawMac.trimmed();
    if (mode.isEmpty())
        return true;

    const QString lower = mode.toLower();
    if (kValidClonedMacModes.contains(lower)) {
        patch->normalizedMac = lower;
        return true;
    }
    if (lerp::core::dbus::isValidMac(mode)) {
        patch->normalizedMac = mode.toUpper();
        return true;
    }
    *error = QStringLiteral("Invalid cloned MAC address or mode.");
    return false;
}

bool parseIpv4Patch(const QVariantMap &changes, WifiDetailsPatch *patch, QString *error)
{
    static const QSet<QString> kValidIpv4Methods = {
        QStringLiteral("auto"),
        QStringLiteral("manual"),
        QStringLiteral("link-local"),
        QStringLiteral("disabled"),
        QStringLiteral("shared"),
    };
    const QVariant m4Val = lookupChange(changes, "ipv4Method", "ipv4_method", &patch->hasM4);
    if (!patch->hasM4)
        return true;

    patch->ipv4Method = m4Val.toString().trimmed().toLower();
    if (!kValidIpv4Methods.contains(patch->ipv4Method)) {
        *error = QStringLiteral("Unsupported IPv4 method.");
        return false;
    }
    if (patch->ipv4Method != QLatin1String("manual"))
        return true;

    patch->manualIp = lookupChange(changes, "ipv4Address", "ipv4_ip").toString().trimmed();
    const QString mask = lookupChange(changes, "ipv4Mask", "ipv4_mask").toString().trimmed();
    patch->manualGw = lookupChange(changes, "ipv4Gateway", "ipv4_gw").toString().trimmed();
    if (patch->manualIp.contains(QLatin1Char('/'))) {
        const QStringList parts = patch->manualIp.split(QLatin1Char('/'));
        if (parts.size() != 2) {
            *error = QStringLiteral("Enter a valid IPv4 CIDR prefix (1-32).");
            return false;
        }
        patch->manualIp = parts.at(0).trimmed();
        bool pOk = false;
        const int parsed = parts.at(1).trimmed().toInt(&pOk, 10);
        if (!pOk || parsed < 1 || parsed > 32) {
            *error = QStringLiteral("Enter a valid IPv4 CIDR prefix (1-32).");
            return false;
        }
        patch->manualPrefix = parsed;
    } else if (!mask.isEmpty()) {
        bool maskOk = false;
        const int parsed = NetworkBridge::maskToPrefix(mask, &maskOk);
        if (!maskOk || parsed < 1 || parsed > 32) {
            *error = QStringLiteral("Enter a valid IPv4 subnet mask.");
            return false;
        }
        patch->manualPrefix = parsed;
    }

    bool ipOk = false;
    NetworkBridge::ipv4ToNetworkOrder(patch->manualIp, &ipOk);
    if (!ipOk) {
        *error = QStringLiteral("Enter a valid IPv4 address for manual configuration.");
        return false;
    }
    if (!patch->manualGw.isEmpty()) {
        QHostAddress gwAddr;
        if (!gwAddr.setAddress(patch->manualGw) || gwAddr.protocol() != QAbstractSocket::IPv4Protocol) {
            *error = QStringLiteral("Enter a valid IPv4 gateway address.");
            return false;
        }
    }
    return true;
}

bool parseDnsPatch(const QVariantMap &changes, WifiDetailsPatch *patch, QString *error)
{
    bool hasDnsCustom = false;
    const QVariant dnsCustomVal = lookupChange(changes, "dnsCustom", "dns_custom", &hasDnsCustom);
    bool hasDnsList = false;
    const QVariant dnsListVal = lookupChange(changes, "dnsList", "dns_list", &hasDnsList);
    if (hasDnsCustom || hasDnsList) {
        patch->hasDns = true;
        patch->dnsCustom = hasDnsCustom ? dnsCustomVal.toBool() : true;
        const QStringList servers = splitListInput(dnsListVal);
        if (patch->dnsCustom && !servers.isEmpty()) {
            for (const QString &srv : servers) {
                bool ipOk = false;
                const quint32 n = NetworkBridge::ipv4ToNetworkOrder(srv, &ipOk);
                if (!ipOk) {
                    *error = QStringLiteral("Invalid IPv4 DNS server address: %1").arg(srv);
                    return false;
                }
                patch->dnsEncoded.append(n);
            }
        }
    }

    const QVariant searchVal = lookupChange(changes, "dnsSearch", "dns_search", &patch->hasSearch);
    if (!patch->hasSearch)
        return true;

    if (searchVal.typeId() == QMetaType::QStringList) {
        for (const QString &s : searchVal.toStringList()) {
            if (lerp::core::dbus::hasControlChars(s)) {
                *error = QStringLiteral("Invalid DNS search domain.");
                return false;
            }
        }
    } else if (searchVal.typeId() == QMetaType::QVariantList) {
        for (const QVariant &item : searchVal.toList()) {
            if (lerp::core::dbus::hasControlChars(item.toString())) {
                *error = QStringLiteral("Invalid DNS search domain.");
                return false;
            }
        }
    } else if (lerp::core::dbus::hasControlChars(searchVal.toString())) {
        *error = QStringLiteral("Invalid DNS search domain.");
        return false;
    }

    patch->searchDomains = splitListInput(searchVal);
    if (patch->searchDomains.size() > 32) {
        *error = QStringLiteral("Too many DNS search domains.");
        return false;
    }
    for (const QString &d : patch->searchDomains) {
        if (d.size() > 253) {
            *error = QStringLiteral("DNS search domain is too long.");
            return false;
        }
    }
    return true;
}

bool parseProxyPatch(const QVariantMap &changes, WifiDetailsPatch *patch, QString *error)
{
    bool hasProxyAuto = false;
    const QVariant proxyAutoVal = lookupChange(changes, "proxyAuto", "proxy_auto", &hasProxyAuto);
    bool hasProxyPac = false;
    const QVariant proxyPacVal = lookupChange(changes, "proxyPac", "proxy_pac", &hasProxyPac);
    bool hasProxyUrl = false;
    const QVariant proxyUrlVal = lookupChange(changes, "proxyPacUrl", "proxy_pac_url", &hasProxyUrl);
    if (!hasProxyAuto && !hasProxyPac && !hasProxyUrl)
        return true;

    patch->hasProxy = true;
    patch->proxyPacOn = proxyPacVal.toBool();
    patch->proxyAutoOn = proxyAutoVal.toBool();
    const QString rawPacUrl = proxyUrlVal.toString();
    patch->proxyPacUrl = rawPacUrl.trimmed();
    const bool mustValidate = patch->proxyPacOn
        || (hasProxyUrl && !hasProxyPac && !patch->proxyPacUrl.isEmpty());
    if (mustValidate && (lerp::core::dbus::hasControlChars(rawPacUrl) || !NetworkBridge::isValidPacUrl(patch->proxyPacUrl))) {
        *error = QStringLiteral("Enter a valid http:// or https:// PAC URL.");
        return false;
    }
    return true;
}

bool parseWifiDetailsChanges(const QVariantMap &changes, WifiDetailsPatch *patch, QString *error)
{
    static const QSet<QString> kValidIpv6Methods = {
        QStringLiteral("auto"),
        QStringLiteral("dhcp"),
        QStringLiteral("manual"),
        QStringLiteral("link-local"),
        QStringLiteral("ignore"),
        QStringLiteral("disabled"),
        QStringLiteral("shared"),
    };

    const QVariant acVal = lookupChange(changes, "autoconnect", nullptr, &patch->hasAutoconnect);
    if (patch->hasAutoconnect)
        patch->autoconnect = acVal.toBool();

    const QVariant meteredVal = lookupChange(changes, "lowDataMode", "metered", &patch->hasMetered);
    if (patch->hasMetered && !parseMetered(meteredVal, &patch->meteredCode)) {
        *error = QStringLiteral("Invalid metered setting.");
        return false;
    }

    if (!parseClonedMacPatch(changes, patch, error))
        return false;

    const QVariant mtuVal = lookupChange(changes, "mtu", nullptr, &patch->hasMtu);
    if (patch->hasMtu && !parseMtu(mtuVal, &patch->parsedMtu)) {
        *error = QStringLiteral("MTU must be 0 (automatic) or between 68 and 9000.");
        return false;
    }

    if (!parseIpv4Patch(changes, patch, error))
        return false;

    const QVariant dhcpIdVal = lookupChange(changes, "dhcpClientId", "dhcp_id", &patch->hasDhcpId);
    if (patch->hasDhcpId) {
        const QString rawId = dhcpIdVal.toString();
        patch->dhcpClientId = rawId.trimmed();
        if (lerp::core::dbus::hasControlChars(rawId) || patch->dhcpClientId.size() > 255) {
            *error = QStringLiteral("Invalid DHCP client ID.");
            return false;
        }
    }

    const QVariant m6Val = lookupChange(changes, "ipv6Method", "ipv6_method", &patch->hasM6);
    if (patch->hasM6) {
        patch->ipv6Method = m6Val.toString().trimmed().toLower();
        if (!kValidIpv6Methods.contains(patch->ipv6Method)) {
            *error = QStringLiteral("Unsupported IPv6 method.");
            return false;
        }
    }

    return parseDnsPatch(changes, patch, error) && parseProxyPatch(changes, patch, error);
}

void applyWifiDetailsPatch(NMSettingsMap *settings, const WifiDetailsPatch &patch)
{
    QVariantMap con = settings->value(QStringLiteral("connection"));
    QVariantMap wireless = settings->value(QStringLiteral("802-11-wireless"));
    QVariantMap ipv4 = settings->value(QStringLiteral("ipv4"));
    QVariantMap ipv6 = settings->value(QStringLiteral("ipv6"));
    QVariantMap proxy = settings->value(QStringLiteral("proxy"));

    if (patch.hasAutoconnect)
        con.insert(QStringLiteral("autoconnect"), patch.autoconnect);
    if (patch.hasMetered)
        con.insert(QStringLiteral("metered"), patch.meteredCode);

    if (patch.hasMac) {
        wireless.remove(QStringLiteral("cloned-mac-address"));
        if (patch.normalizedMac.isEmpty())
            wireless.remove(QStringLiteral("assigned-mac-address"));
        else
            wireless.insert(QStringLiteral("assigned-mac-address"), patch.normalizedMac);
    }
    if (patch.hasMtu) {
        if (patch.parsedMtu == 0u)
            wireless.remove(QStringLiteral("mtu"));
        else
            wireless.insert(QStringLiteral("mtu"), patch.parsedMtu);
    }

    if (patch.hasM4) {
        ipv4.insert(QStringLiteral("method"), patch.ipv4Method);
        ipv4.remove(QStringLiteral("addresses"));
        if (patch.ipv4Method == QLatin1String("manual")) {
            NMVariantMapList addrData;
            addrData.append(QVariantMap{
                {QStringLiteral("address"), patch.manualIp},
                {QStringLiteral("prefix"), static_cast<quint32>(patch.manualPrefix)},
            });
            ipv4.insert(QStringLiteral("address-data"), QVariant::fromValue(addrData));
            if (patch.manualGw.isEmpty())
                ipv4.remove(QStringLiteral("gateway"));
            else
                ipv4.insert(QStringLiteral("gateway"), patch.manualGw);
        } else {
            ipv4.remove(QStringLiteral("address-data"));
            ipv4.remove(QStringLiteral("gateway"));
        }
    }
    if (patch.hasDhcpId) {
        if (patch.dhcpClientId.isEmpty())
            ipv4.remove(QStringLiteral("dhcp-client-id"));
        else
            ipv4.insert(QStringLiteral("dhcp-client-id"), patch.dhcpClientId);
    }

    if (patch.hasM6) {
        ipv6.insert(QStringLiteral("method"), patch.ipv6Method);
        if (patch.ipv6Method != QLatin1String("manual")) {
            ipv6.remove(QStringLiteral("address-data"));
            ipv6.remove(QStringLiteral("addresses"));
            ipv6.remove(QStringLiteral("gateway"));
        }
        if (patch.ipv6Method == QLatin1String("disabled")
            || patch.ipv6Method == QLatin1String("ignore")
            || patch.ipv6Method == QLatin1String("link-local")) {
            ipv6.remove(QStringLiteral("dns"));
            ipv6.remove(QStringLiteral("dns-data"));
            ipv6.remove(QStringLiteral("dns-search"));
            ipv6.remove(QStringLiteral("ignore-auto-dns"));
        }
    }

    if (patch.hasDns) {
        ipv4.remove(QStringLiteral("dns-data"));
        if (patch.dnsCustom && !patch.dnsEncoded.isEmpty()) {
            ipv4.insert(QStringLiteral("dns"), QVariant::fromValue(patch.dnsEncoded));
            ipv4.insert(QStringLiteral("ignore-auto-dns"), true);
        } else {
            ipv4.remove(QStringLiteral("dns"));
            ipv4.insert(QStringLiteral("ignore-auto-dns"), false);
        }
    }
    if (patch.hasSearch) {
        if (patch.searchDomains.isEmpty())
            ipv4.remove(QStringLiteral("dns-search"));
        else
            ipv4.insert(QStringLiteral("dns-search"), patch.searchDomains);
    }

    const QString finalIpv4Method = ipv4.contains(QStringLiteral("method"))
        ? ipv4.value(QStringLiteral("method")).toString().trimmed().toLower()
        : QStringLiteral("auto");
    if (finalIpv4Method == QLatin1String("disabled")
        || finalIpv4Method == QLatin1String("link-local")) {
        ipv4.remove(QStringLiteral("address-data"));
        ipv4.remove(QStringLiteral("addresses"));
        ipv4.remove(QStringLiteral("gateway"));
        ipv4.remove(QStringLiteral("dns"));
        ipv4.remove(QStringLiteral("dns-data"));
        ipv4.remove(QStringLiteral("dns-search"));
        ipv4.remove(QStringLiteral("ignore-auto-dns"));
        ipv4.remove(QStringLiteral("dhcp-client-id"));
    }

    if (patch.hasProxy) {
        if (patch.proxyPacOn && !patch.proxyPacUrl.isEmpty()) {
            proxy.insert(QStringLiteral("method"), static_cast<qint32>(1));
            proxy.insert(QStringLiteral("pac-url"), patch.proxyPacUrl);
        } else if (patch.proxyAutoOn) {
            proxy.insert(QStringLiteral("method"), static_cast<qint32>(1));
            proxy.remove(QStringLiteral("pac-url"));
        } else {
            proxy.insert(QStringLiteral("method"), static_cast<qint32>(0));
            proxy.remove(QStringLiteral("pac-url"));
        }
    }

    settings->insert(QStringLiteral("connection"), con);
    settings->insert(QStringLiteral("802-11-wireless"), wireless);
    settings->insert(QStringLiteral("ipv4"), ipv4);
    settings->insert(QStringLiteral("ipv6"), ipv6);
    if (!proxy.isEmpty())
        settings->insert(QStringLiteral("proxy"), proxy);
}

} // namespace

void NetworkBridge::applyWifiDetails(const QString &uuidOrName, const QVariantMap &changes)
{
    const QString op = QStringLiteral("applyWifiDetails");
    if (uuidOrName.trimmed().isEmpty()) {
        emit operationFinished(op, false, QStringLiteral("Connection identifier is required."));
        return;
    }

    WifiDetailsPatch patch;
    QString parseError;
    if (!parseWifiDetailsChanges(changes, &patch, &parseError)) {
        emit operationFinished(op, false, parseError);
        return;
    }

    ensureNmSubscribed();
    QDBusConnection conn = networkBus();
    if (!conn.isConnected()) {
        emit operationFinished(op, false, QStringLiteral("D-Bus is not connected."));
        return;
    }

    const QString service = nmServiceName();
    MatchedConnection matched = findConnection(conn, service, uuidOrName,
                                               QStringLiteral("802-11-wireless"));
    if (matched.path.isEmpty()) {
        emit operationFinished(op, false,
                               QStringLiteral("Wi-Fi connection not found: %1").arg(uuidOrName));
        return;
    }
    if (matched.hadUnsupported) {
        emit operationFinished(op, false, QString::fromLatin1(kUnsupportedSettingsError));
        return;
    }

    applyWifiDetailsPatch(&matched.settings, patch);

    const bool reapply = changes.value(QStringLiteral("reapply")).toBool();
    const QString conPath = matched.path;

    updateConnectionAsync(
        this, conn, service, conPath, matched.settings,
        QStringLiteral("Could not save network settings."),
        [this, op, service, conPath, reapply](bool ok, const QString &error) {
            if (!ok) {
                emit operationFinished(op, false, error);
                return;
            }
            if (!reapply) {
                emit operationFinished(op, true, QString());
                emit networkChanged();
                return;
            }
            QDBusConnection bus = networkBus();
            QDBusMessage act = QDBusMessage::createMethodCall(
                service, QString::fromLatin1(kNmPath),
                QString::fromLatin1(kNmInterface), QStringLiteral("ActivateConnection"));
            act.setInteractiveAuthorizationAllowed(true);
            act << QVariant::fromValue(QDBusObjectPath(conPath))
                << QVariant::fromValue(QDBusObjectPath(QStringLiteral("/")))
                << QVariant::fromValue(QDBusObjectPath(QStringLiteral("/")));
            callNmAsync(bus, act, op, QString(), false, [this, op](const QDBusError &) {
                // Re-activation is best-effort after a successful update.
                emit operationFinished(op, true, QString());
                emit networkChanged();
                return true;
            });
        });
}