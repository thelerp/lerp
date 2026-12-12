#include "NmQueries_internal.h"
#include "DBusHelpers.h"
#include "NetworkBridge.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusVariant>
#include <QHostAddress>
#include <QHostInfo>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <cmath>

namespace Nm {

QStringList configuredIpv4Addresses(const QVariantMap &ipv4)
{
    QStringList out;
    const NMVariantMapList addrData = extractVariantMapList(ipv4.value(QStringLiteral("address-data")));
    for (const QVariantMap &entry : addrData) {
        const QString addr = entry.value(QStringLiteral("address")).toString();
        const int prefix = entry.value(QStringLiteral("prefix")).toInt();
        if (!addr.isEmpty())
            out.append(QStringLiteral("%1/%2").arg(addr).arg(prefix));
    }
    if (!out.isEmpty())
        return out;

    const QVariant rawLegacy = demarshalValue(ipv4.value(QStringLiteral("addresses")));
    if (rawLegacy.userType() == qMetaTypeId<NMUIntListList>()) {
        for (const QList<quint32> &tuple : rawLegacy.value<NMUIntListList>()) {
            if (tuple.size() >= 2) {
                const QString addr = NetworkBridge::ipv4FromNetworkOrder(tuple.at(0));
                if (!addr.isEmpty())
                    out.append(QStringLiteral("%1/%2").arg(addr).arg(tuple.at(1)));
            }
        }
    }
    return out;
}

QStringList configuredIpv4Dns(const QVariantMap &ipv4)
{
    QStringList out;
    const QVariant dnsData = demarshalValue(ipv4.value(QStringLiteral("dns-data")));
    if (dnsData.typeId() == QMetaType::QStringList) {
        for (const QString &entry : dnsData.toStringList()) {
            const QString ip = entry.trimmed();
            if (!ip.isEmpty() && !out.contains(ip))
                out.append(ip);
        }
    } else if (dnsData.typeId() == QMetaType::QVariantList) {
        for (const QVariant &item : dnsData.toList()) {
            const QString ip = item.toString().trimmed();
            if (!ip.isEmpty() && !out.contains(ip))
                out.append(ip);
        }
    }
    if (!out.isEmpty())
        return out;

    const NMUIntList dns = extractUIntList(ipv4.value(QStringLiteral("dns")));
    for (quint32 raw : dns) {
        const QString ip = NetworkBridge::ipv4FromNetworkOrder(raw);
        if (!ip.isEmpty() && !out.contains(ip))
            out.append(ip);
    }
    return out;
}

QStringList configuredIpv6Addresses(const QVariantMap &ipv6)
{
    QStringList out;
    const NMVariantMapList addrData = extractVariantMapList(ipv6.value(QStringLiteral("address-data")));
    for (const QVariantMap &entry : addrData) {
        const QString addr = entry.value(QStringLiteral("address")).toString().trimmed();
        const int prefix = entry.value(QStringLiteral("prefix")).toInt();
        if (!addr.isEmpty())
            out.append(QStringLiteral("%1/%2").arg(addr).arg(prefix));
    }
    if (!out.isEmpty())
        return out;

    const QVariant rawLegacy = demarshalValue(ipv6.value(QStringLiteral("addresses")));
    if (rawLegacy.userType() == qMetaTypeId<NMIPv6AddressList>()) {
        for (const NMIPv6Address &entry : rawLegacy.value<NMIPv6AddressList>()) {
            const QString addr = ipv6FromBytes(entry.address);
            if (!addr.isEmpty())
                out.append(QStringLiteral("%1/%2").arg(addr).arg(entry.prefix));
        }
    }
    return out;
}

QStringList configuredIpv6Dns(const QVariantMap &ipv6)
{
    QStringList out;
    const QVariant dnsData = demarshalValue(ipv6.value(QStringLiteral("dns-data")));
    if (dnsData.typeId() == QMetaType::QStringList) {
        for (const QString &entry : dnsData.toStringList()) {
            const QString ip = entry.trimmed();
            if (!ip.isEmpty() && !out.contains(ip))
                out.append(ip);
        }
    } else if (dnsData.typeId() == QMetaType::QVariantList) {
        for (const QVariant &item : dnsData.toList()) {
            const QString ip = item.toString().trimmed();
            if (!ip.isEmpty() && !out.contains(ip))
                out.append(ip);
        }
    }
    if (!out.isEmpty())
        return out;

    const QVariant rawDns = demarshalValue(ipv6.value(QStringLiteral("dns")));
    if (rawDns.userType() == qMetaTypeId<NMByteArrayList>()) {
        for (const QByteArray &bytes : rawDns.value<NMByteArrayList>()) {
            const QString ip = ipv6FromBytes(bytes);
            if (!ip.isEmpty() && !out.contains(ip))
                out.append(ip);
        }
    }
    return out;
}

QVariantMap queryWifiStateOnBus(const QDBusConnection &conn, const QString &service)
{
    ensureMetaTypesRegistered();

    bool nmOk = false;
    const QVariantMap nmProps = dbusGetAll(conn, service, QString::fromLatin1(kNmPath),
                                           QString::fromLatin1(kNmInterface), &nmOk);
    if (!nmOk) {
        return {
            {QStringLiteral("available"), false},
            {QStringLiteral("enabled"), false},
            {QStringLiteral("hardwareEnabled"), false},
            {QStringLiteral("device"), QString()},
            {QStringLiteral("devicePath"), QString()},
            {QStringLiteral("mac"), QString()},
            {QStringLiteral("permMac"), QString()},
            {QStringLiteral("autoconnect"), true},
            {QStringLiteral("active"), false},
            {QStringLiteral("ssid"), QString()},
            {QStringLiteral("activeConnection"), QString()},
            {QStringLiteral("activeUuid"), QString()},
            {QStringLiteral("state"), 0},
            {QStringLiteral("bitrate"), 0},
            {QStringLiteral("signal"), 0},
        };
    }

    const WifiDeviceInfo wdev = findPrimaryWifiDevice(conn, service);
    bool active = false;
    QString ssid;
    QString activeConName;
    QString activeUuid;

    if (LerpDBus::isValidObjectPath(wdev.activeConPath)) {
        const QVariantMap acProps = dbusGetAll(conn, service, wdev.activeConPath,
                                               QString::fromLatin1(kNmActiveConInterface));
        const quint32 acState = acProps.value(QStringLiteral("State")).toUInt();
        if (acState == kNmActiveStateActivated) {
            active = true;
            activeConName = acProps.value(QStringLiteral("Id")).toString();
            activeUuid = acProps.value(QStringLiteral("Uuid")).toString();
            const QString conPath = acProps.value(QStringLiteral("Connection")).value<QDBusObjectPath>().path();
            if (LerpDBus::isValidObjectPath(conPath)) {
                const NMSettingsMap settings = getConnectionSettings(conn, service, conPath);
                ssid = decodedSsid(settings);
            }
            if (ssid.isEmpty())
                ssid = activeConName;
        }
    }

    if (ssid.isEmpty() && LerpDBus::isValidObjectPath(wdev.activeApPath)) {
        const QByteArray rawSsid = extractByteArray(
            dbusGetProp(conn, service, wdev.activeApPath,
                        QString::fromLatin1(kNmAccessPointInterface), QStringLiteral("Ssid")));
        if (!rawSsid.isEmpty())
            ssid = QString::fromUtf8(rawSsid);
    }

    return {
        {QStringLiteral("available"), true},
        {QStringLiteral("enabled"), nmProps.value(QStringLiteral("WirelessEnabled")).toBool()},
        {QStringLiteral("hardwareEnabled"), nmProps.value(QStringLiteral("WirelessHardwareEnabled")).toBool()},
        {QStringLiteral("device"), wdev.interface},
        {QStringLiteral("devicePath"), wdev.path},
        {QStringLiteral("mac"), wdev.hwMac},
        {QStringLiteral("permMac"), wdev.permMac},
        {QStringLiteral("autoconnect"), wdev.autoconnect},
        {QStringLiteral("active"), active},
        {QStringLiteral("ssid"), ssid},
        {QStringLiteral("activeConnection"), activeConName},
        {QStringLiteral("activeUuid"), activeUuid},
        {QStringLiteral("state"), static_cast<int>(wdev.state)},
        {QStringLiteral("bitrate"), static_cast<int>(wdev.bitrate)},
        {QStringLiteral("signal"), wdev.signal},
    };
}

QVariantList queryWifiAccessPointsOnBus(const QDBusConnection &conn, const QString &service)
{
    ensureMetaTypesRegistered();
    if (!conn.isConnected())
        return {};

    const WifiDeviceInfo wdev = findPrimaryWifiDevice(conn, service);
    if (!LerpDBus::isValidObjectPath(wdev.path))
        return {};

    QSet<QString> knownSsids;
    for (const QDBusObjectPath &cp : listConnectionPaths(conn, service)) {
        bool ok = false;
        const NMSettingsMap settings = getConnectionSettings(conn, service, cp.path(), &ok);
        if (!ok)
            continue;
        if (settings.value(QStringLiteral("connection")).value(QStringLiteral("type")).toString()
            != QLatin1String("802-11-wireless")) {
            continue;
        }
        const QString savedSsid = decodedSsid(settings);
        if (!savedSsid.isEmpty())
            knownSsids.insert(savedSsid);
    }

    struct ApEntry
    {
        QString ssid;
        int signal = 0;
        QString security;
        bool secure = false;
        bool owe = false;
        bool active = false;
        bool known = false;
        QString bssid;
        int frequency = 0;
        QString apPath;
    };

    QHash<QString, ApEntry> bySsid;
    const NMObjectPathList apPaths = listAccessPointPaths(conn, service, wdev.path);
    for (const QDBusObjectPath &apObj : apPaths) {
        const QString apPath = apObj.path();
        if (!LerpDBus::isValidObjectPath(apPath))
            continue;

        const QVariantMap props = dbusGetAll(conn, service, apPath,
                                             QString::fromLatin1(kNmAccessPointInterface));
        if (props.isEmpty())
            continue;

        const QByteArray rawSsid = extractByteArray(props.value(QStringLiteral("Ssid")));
        if (rawSsid.isEmpty() || rawSsid.contains('\0'))
            continue;
        const QString ssid = QString::fromUtf8(rawSsid);
        if (ssid.isEmpty())
            continue;

        const int signal = qBound(0, props.value(QStringLiteral("Strength")).toInt(), 100);
        const quint32 flags = props.value(QStringLiteral("Flags")).toUInt();
        const quint32 wpaFlags = props.value(QStringLiteral("WpaFlags")).toUInt();
        const quint32 rsnFlags = props.value(QStringLiteral("RsnFlags")).toUInt();
        const QString security = NetworkBridge::apSecurityLabel(flags, wpaFlags, rsnFlags);
        const bool owe = isApOweOnly(flags, wpaFlags, rsnFlags);
        const bool secure = !owe
            && (((flags & kNmApFlagsPrivacy) != 0u) || (wpaFlags != 0u) || (rsnFlags != 0u));
        const bool active = LerpDBus::isValidObjectPath(wdev.activeApPath) && (apPath == wdev.activeApPath);
        const bool known = knownSsids.contains(ssid);
        const QString bssid = props.value(QStringLiteral("HwAddress")).toString();
        const int frequency = props.value(QStringLiteral("Frequency")).toInt();

        auto it = bySsid.find(ssid);
        if (it == bySsid.end()) {
            bySsid.insert(ssid, ApEntry{ssid, signal, security, secure, owe, active, known, bssid, frequency, apPath});
        } else {
            ApEntry &existing = it.value();
            const bool promote = (active && !existing.active)
                || (active == existing.active && signal > existing.signal);
            if (promote) {
                existing.bssid = bssid;
                existing.frequency = frequency;
                existing.apPath = apPath;
                existing.security = security;
            }
            existing.signal = qMax(existing.signal, signal);
            existing.secure = existing.secure || secure;
            existing.owe = !existing.secure && (existing.owe || owe);
            existing.active = existing.active || active;
            existing.known = existing.known || known;
        }
    }

    QList<ApEntry> entries = bySsid.values();
    std::sort(entries.begin(), entries.end(), [](const ApEntry &a, const ApEntry &b) {
        if (a.active != b.active)
            return a.active;
        if (a.signal != b.signal)
            return a.signal > b.signal;
        return a.ssid.compare(b.ssid, Qt::CaseInsensitive) < 0;
    });

    QVariantList out;
    out.reserve(entries.size());
    for (const ApEntry &e : entries) {
        out.append(QVariantMap{
            {QStringLiteral("ssid"), e.ssid},
            {QStringLiteral("signal"), e.signal},
            {QStringLiteral("security"), e.security},
            {QStringLiteral("secure"), e.secure},
            {QStringLiteral("owe"), e.owe},
            {QStringLiteral("active"), e.active},
            {QStringLiteral("known"), e.known},
            {QStringLiteral("bssid"), e.bssid},
            {QStringLiteral("frequency"), e.frequency},
            {QStringLiteral("apPath"), e.apPath},
        });
    }
    return out;
}

QVariantList queryServicesOnBus(const QDBusConnection &conn, const QString &service)
{
    ensureMetaTypesRegistered();

    bool nmOk = false;
    const QVariantMap nmProps = dbusGetAll(conn, service, QString::fromLatin1(kNmPath),
                                           QString::fromLatin1(kNmInterface), &nmOk);
    if (!nmOk)
        return {};

    static const QSet<QString> kServiceTypes = {
        QStringLiteral("802-3-ethernet"),
        QStringLiteral("802-11-wireless"),
        QStringLiteral("bridge"),
        QStringLiteral("bond"),
        QStringLiteral("vlan"),
        QStringLiteral("tun"),
        QStringLiteral("dummy"),
        QStringLiteral("bluetooth"),
    };
    static const QSet<QString> kVirtualTypes = {
        QStringLiteral("bridge"),
        QStringLiteral("bond"),
        QStringLiteral("vlan"),
        QStringLiteral("dummy"),
    };

    QHash<QString, ActiveConInfo> activeByConPath;
    QHash<QString, ActiveConInfo> activeByUuid;
    for (const ActiveConInfo &ac : listActiveConnections(conn, service, nmProps)) {
        if (!ac.conPath.isEmpty())
            activeByConPath.insert(ac.conPath, ac);
        if (!ac.uuid.isEmpty())
            activeByUuid.insert(ac.uuid, ac);
    }

    QHash<QString, QVariantMap> devPropsCache;
    auto deviceProps = [&](const QString &devPath) -> QVariantMap {
        if (!LerpDBus::isValidObjectPath(devPath))
            return {};
        if (!devPropsCache.contains(devPath)) {
            devPropsCache.insert(devPath, dbusGetAll(conn, service, devPath,
                                                     QString::fromLatin1(kNmDeviceInterface)));
        }
        return devPropsCache.value(devPath);
    };

    QVariantList out;
    QSet<QString> seenKeys;
    for (const QDBusObjectPath &cp : listConnectionPaths(conn, service)) {
        bool ok = false;
        const NMSettingsMap settings = getConnectionSettings(conn, service, cp.path(), &ok);
        if (!ok)
            continue;
        const QVariantMap con = settings.value(QStringLiteral("connection"));
        const QString type = con.value(QStringLiteral("type")).toString();
        if (!kServiceTypes.contains(type))
            continue;

        const QString name = con.value(QStringLiteral("id")).toString();
        const QString rawUuid = con.value(QStringLiteral("uuid")).toString();
        QString uuid = rawUuid;
        if (uuid.isEmpty() || seenKeys.contains(uuid))
            uuid = (!name.isEmpty() && !seenKeys.contains(name)) ? name : cp.path();
        seenKeys.insert(uuid);
        const QVariantMap ipv4 = settings.value(QStringLiteral("ipv4"));
        const qint64 metric = ipv4.contains(QStringLiteral("route-metric"))
            ? ipv4.value(QStringLiteral("route-metric")).toLongLong()
            : -1;
        const int priority = con.value(QStringLiteral("autoconnect-priority")).toInt();

        QString device = con.value(QStringLiteral("interface-name")).toString();
        QString state = QStringLiteral("disconnected");
        bool active = false;
        QString ip;
        QString mac;

        ActiveConInfo ac;
        bool hasActive = false;
        if (activeByConPath.contains(cp.path())) {
            ac = activeByConPath.value(cp.path());
            hasActive = true;
        } else if (!rawUuid.isEmpty() && activeByUuid.contains(rawUuid)) {
            ac = activeByUuid.value(rawUuid);
            hasActive = true;
        }

        if (hasActive) {
            state = activeStateString(ac.state);
            active = (ac.state == kNmActiveStateActivated);
            if (!ac.devicePaths.isEmpty()) {
                const QVariantMap dProps = deviceProps(ac.devicePaths.first());
                const QString iface = dProps.value(QStringLiteral("Interface")).toString();
                if (!iface.isEmpty())
                    device = iface;
                mac = dProps.value(QStringLiteral("HwAddress")).toString();
                if (active) {
                    Ip4Details ip4 = readIp4Config(conn, service, ac.ip4ConfigPath);
                    if (ip4.firstIp.isEmpty()) {
                        const QString devIp4 = dProps.value(QStringLiteral("Ip4Config")).value<QDBusObjectPath>().path();
                        ip4 = readIp4Config(conn, service, devIp4);
                    }
                    ip = ip4.firstIp;
                }
            } else if (active) {
                ip = readIp4Config(conn, service, ac.ip4ConfigPath).firstIp;
            }
        }

        out.append(QVariantMap{
            {QStringLiteral("name"), name},
            {QStringLiteral("con"), name},
            {QStringLiteral("uuid"), uuid},
            {QStringLiteral("type"), type},
            {QStringLiteral("device"), device},
            {QStringLiteral("state"), state},
            {QStringLiteral("active"), active},
            {QStringLiteral("ip"), ip},
            {QStringLiteral("mac"), mac},
            {QStringLiteral("metric"), metric},
            {QStringLiteral("priority"), priority},
            {QStringLiteral("autoconnect"), settingAutoconnect(settings)},
            {QStringLiteral("virtual"), kVirtualTypes.contains(type)},
        });
    }

    return out;
}

QVariantList queryVpnListOnBus(const QDBusConnection &conn, const QString &service)
{
    ensureMetaTypesRegistered();

    bool nmOk = false;
    const QVariantMap nmProps = dbusGetAll(conn, service, QString::fromLatin1(kNmPath),
                                           QString::fromLatin1(kNmInterface), &nmOk);
    if (!nmOk)
        return {};

    static const QSet<QString> kVpnTypes = {
        QStringLiteral("vpn"),
        QStringLiteral("wireguard"),
        QStringLiteral("tun"),
    };

    QHash<QString, ActiveConInfo> activeByConPath;
    QHash<QString, ActiveConInfo> activeByUuid;
    for (const ActiveConInfo &ac : listActiveConnections(conn, service, nmProps)) {
        if (!ac.conPath.isEmpty())
            activeByConPath.insert(ac.conPath, ac);
        if (!ac.uuid.isEmpty())
            activeByUuid.insert(ac.uuid, ac);
    }

    QVariantList out;
    QSet<QString> seenKeys;
    for (const QDBusObjectPath &cp : listConnectionPaths(conn, service)) {
        bool ok = false;
        const NMSettingsMap settings = getConnectionSettings(conn, service, cp.path(), &ok);
        if (!ok)
            continue;
        const QVariantMap con = settings.value(QStringLiteral("connection"));
        const QString type = con.value(QStringLiteral("type")).toString();
        if (!kVpnTypes.contains(type))
            continue;

        const QString name = con.value(QStringLiteral("id")).toString();
        const QString rawUuid = con.value(QStringLiteral("uuid")).toString();
        QString uuid = rawUuid;
        if (uuid.isEmpty() || seenKeys.contains(uuid))
            uuid = (!name.isEmpty() && !seenKeys.contains(name)) ? name : cp.path();
        seenKeys.insert(uuid);
        const QString serviceType = settings.value(QStringLiteral("vpn"))
                                        .value(QStringLiteral("service-type")).toString();

        bool active = false;
        QString device = con.value(QStringLiteral("interface-name")).toString();
        QString ip;

        ActiveConInfo ac;
        bool hasActive = false;
        if (activeByConPath.contains(cp.path())) {
            ac = activeByConPath.value(cp.path());
            hasActive = true;
        } else if (!rawUuid.isEmpty() && activeByUuid.contains(rawUuid)) {
            ac = activeByUuid.value(rawUuid);
            hasActive = true;
        }

        if (hasActive && ac.state == kNmActiveStateActivated) {
            active = true;
            Ip4Details ip4 = readIp4Config(conn, service, ac.ip4ConfigPath);
            if (!ac.devicePaths.isEmpty()) {
                const QVariantMap dProps = dbusGetAll(conn, service, ac.devicePaths.first(),
                                                      QString::fromLatin1(kNmDeviceInterface));
                const QString iface = dProps.value(QStringLiteral("Interface")).toString();
                if (!iface.isEmpty())
                    device = iface;
                if (ip4.firstIp.isEmpty()) {
                    const QString devIp4 = dProps.value(QStringLiteral("Ip4Config")).value<QDBusObjectPath>().path();
                    ip4 = readIp4Config(conn, service, devIp4);
                }
            }
            ip = ip4.firstIp;
        }

        out.append(QVariantMap{
            {QStringLiteral("name"), name},
            {QStringLiteral("uuid"), uuid},
            {QStringLiteral("type"), type},
            {QStringLiteral("serviceType"), serviceType},
            {QStringLiteral("active"), active},
            {QStringLiteral("autoconnect"), settingAutoconnect(settings)},
            {QStringLiteral("device"), device},
            {QStringLiteral("ip"), ip},
        });
    }

    return out;
}

QVariantMap queryWifiAdvancedOnBus(const QDBusConnection &conn, const QString &service)
{
    ensureMetaTypesRegistered();

    bool nmOk = false;
    const QVariantMap nmProps = dbusGetAll(conn, service, QString::fromLatin1(kNmPath),
                                           QString::fromLatin1(kNmInterface), &nmOk);
    if (!nmOk) {
        return {
            {QStringLiteral("available"), false},
            {QStringLiteral("hostname"), QHostInfo::localHostName()},
            {QStringLiteral("device"), QString()},
            {QStringLiteral("mac"), QString()},
            {QStringLiteral("permMac"), QString()},
            {QStringLiteral("autoconnect"), true},
            {QStringLiteral("known"), QVariantList{}},
        };
    }

    const WifiDeviceInfo wdev = findPrimaryWifiDevice(conn, service);
    QString hostname = dbusGetProp(conn, service, QString::fromLatin1(kNmSettingsPath),
                                   QString::fromLatin1(kNmSettingsInterface),
                                   QStringLiteral("Hostname")).toString();
    if (hostname.isEmpty())
        hostname = QHostInfo::localHostName();

    QSet<QString> activeUuids;
    QSet<QString> activePaths;
    for (const ActiveConInfo &ac : listActiveConnections(conn, service, nmProps)) {
        if (ac.state == kNmActiveStateActivated) {
            if (!ac.uuid.isEmpty())
                activeUuids.insert(ac.uuid);
            if (!ac.conPath.isEmpty())
                activePaths.insert(ac.conPath);
        }
    }

    QVariantList known;
    for (const QDBusObjectPath &cp : listConnectionPaths(conn, service)) {
        bool ok = false;
        const NMSettingsMap settings = getConnectionSettings(conn, service, cp.path(), &ok);
        if (!ok)
            continue;
        const QVariantMap con = settings.value(QStringLiteral("connection"));
        if (con.value(QStringLiteral("type")).toString() != QLatin1String("802-11-wireless"))
            continue;

        const QString name = con.value(QStringLiteral("id")).toString();
        const QString uuid = con.value(QStringLiteral("uuid")).toString();
        const QString ssid = decodedSsid(settings);
        const QVariantMap sec = settings.value(QStringLiteral("802-11-wireless-security"));
        const QString keyMgmt = sec.value(QStringLiteral("key-mgmt")).toString();
        const bool active = activeUuids.contains(uuid) || activePaths.contains(cp.path());

        known.append(QVariantMap{
            {QStringLiteral("name"), name},
            {QStringLiteral("ssid"), ssid},
            {QStringLiteral("uuid"), uuid},
            {QStringLiteral("security"), NetworkBridge::securityLabel(keyMgmt)},
            {QStringLiteral("keyMgmt"), keyMgmt},
            {QStringLiteral("autoconnect"), settingAutoconnect(settings)},
            {QStringLiteral("active"), active},
            {QStringLiteral("secure"), !keyMgmt.isEmpty()},
            {QStringLiteral("metered"), con.value(QStringLiteral("metered")).toInt()},
            {QStringLiteral("lastused"), con.value(QStringLiteral("timestamp")).toLongLong()},
        });
    }

    std::sort(known.begin(), known.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value(QStringLiteral("name")).toString().compare(
                   b.toMap().value(QStringLiteral("name")).toString(), Qt::CaseInsensitive) < 0;
    });

    return {
        {QStringLiteral("available"), true},
        {QStringLiteral("hostname"), hostname},
        {QStringLiteral("device"), wdev.interface},
        {QStringLiteral("mac"), wdev.hwMac},
        {QStringLiteral("permMac"), wdev.permMac},
        {QStringLiteral("autoconnect"), wdev.autoconnect},
        {QStringLiteral("known"), known},
    };
}

QVariantMap queryWifiDetailsOnBus(const QDBusConnection &conn, const QString &service,
                                  const QString &ssidQuery)
{
    ensureMetaTypesRegistered();

    bool nmOk = false;
    const QVariantMap nmProps = dbusGetAll(conn, service, QString::fromLatin1(kNmPath),
                                           QString::fromLatin1(kNmInterface), &nmOk);
    if (!nmOk) {
        return {
            {QStringLiteral("available"), false},
            {QStringLiteral("found"), false},
        };
    }

    if (ssidQuery.trimmed().isEmpty()) {
        return {
            {QStringLiteral("available"), true},
            {QStringLiteral("found"), false},
        };
    }

    const MatchedConnection matched = findConnection(conn, service, ssidQuery,
                                                     QStringLiteral("802-11-wireless"));
    if (matched.path.isEmpty()) {
        return {
            {QStringLiteral("available"), true},
            {QStringLiteral("found"), false},
        };
    }

    const QVariantMap con = matched.settings.value(QStringLiteral("connection"));
    const QVariantMap wireless = matched.settings.value(QStringLiteral("802-11-wireless"));
    const QVariantMap sec = matched.settings.value(QStringLiteral("802-11-wireless-security"));
    const QVariantMap ipv4 = matched.settings.value(QStringLiteral("ipv4"));
    const QVariantMap ipv6 = matched.settings.value(QStringLiteral("ipv6"));
    const QVariantMap proxy = matched.settings.value(QStringLiteral("proxy"));

    const QString name = con.value(QStringLiteral("id")).toString();
    const QString uuid = con.value(QStringLiteral("uuid")).toString();
    const QString ssid = decodedSsid(matched.settings);
    const QString keyMgmt = sec.value(QStringLiteral("key-mgmt")).toString();
    const int metered = con.value(QStringLiteral("metered")).toInt();

    QString clonedMac = wireless.value(QStringLiteral("assigned-mac-address")).toString();
    if (clonedMac.isEmpty() && wireless.contains(QStringLiteral("cloned-mac-address"))) {
        const QVariant rawMac = wireless.value(QStringLiteral("cloned-mac-address"));
        if (rawMac.typeId() == QMetaType::QString)
            clonedMac = rawMac.toString();
        else
            clonedMac = formatMacBytes(extractByteArray(rawMac));
    }

    const int proxyMethodCode = proxy.value(QStringLiteral("method")).toInt();
    const QString proxyMethod = proxyMethodCode == 1 ? QStringLiteral("auto") : QStringLiteral("none");

    const WifiDeviceInfo wdev = findPrimaryWifiDevice(conn, service);
    QString hwMac = !wdev.permMac.isEmpty() ? wdev.permMac : wdev.hwMac;
    QString activeMac = wdev.hwMac;
    if (NetworkBridge::isValidIfname(wdev.interface)) {
        const QString sysMac = readTrimmedFile(
            QStringLiteral("/sys/class/net/%1/address").arg(wdev.interface));
        if (activeMac.isEmpty())
            activeMac = sysMac;
        if (hwMac.isEmpty())
            hwMac = sysMac;
    }

    bool active = false;
    QString activeDevice;
    Ip4Details ip4;
    Ip6Details ip6;
    quint32 speed = 0;
    int signal = 0;

    for (const ActiveConInfo &ac : listActiveConnections(conn, service, nmProps)) {
        if (ac.state != kNmActiveStateActivated)
            continue;
        if (ac.conPath != matched.path && (uuid.isEmpty() || ac.uuid != uuid))
            continue;
        active = true;
        ip4 = readIp4Config(conn, service, ac.ip4ConfigPath);
        ip6 = readIp6Config(conn, service, ac.ip6ConfigPath);
        if (!ac.devicePaths.isEmpty()) {
            const QString devPath = ac.devicePaths.first();
            const QVariantMap devProps = dbusGetAll(conn, service, devPath,
                                                    QString::fromLatin1(kNmDeviceInterface));
            activeDevice = devProps.value(QStringLiteral("Interface")).toString();
            const QString devHw = devProps.value(QStringLiteral("HwAddress")).toString();
            if (!devHw.isEmpty())
                activeMac = devHw;
            const QVariantMap wlProps = dbusGetAll(conn, service, devPath,
                                                   QString::fromLatin1(kNmWirelessInterface));
            const QString devPerm = wlProps.value(QStringLiteral("PermHwAddress")).toString();
            if (!devPerm.isEmpty())
                hwMac = devPerm;
            speed = wlProps.value(QStringLiteral("Bitrate")).toUInt();
            const QString apPath = wlProps.value(QStringLiteral("ActiveAccessPoint")).value<QDBusObjectPath>().path();
            if (LerpDBus::isValidObjectPath(apPath)) {
                signal = dbusGetProp(conn, service, apPath,
                                     QString::fromLatin1(kNmAccessPointInterface),
                                     QStringLiteral("Strength")).toInt();
            }
            if (ip4.addresses.isEmpty()) {
                const QString devIp4Path = devProps.value(QStringLiteral("Ip4Config")).value<QDBusObjectPath>().path();
                ip4 = readIp4Config(conn, service, devIp4Path);
            }
            if (ip6.addresses.isEmpty()) {
                const QString devIp6Path = devProps.value(QStringLiteral("Ip6Config")).value<QDBusObjectPath>().path();
                ip6 = readIp6Config(conn, service, devIp6Path);
            }
        }
        break;
    }

    const QStringList cfgIpv4Addrs = configuredIpv4Addresses(ipv4);
    QString ipv4MaskCfg;
    if (!cfgIpv4Addrs.isEmpty()) {
        const QString first = cfgIpv4Addrs.first();
        const int slash = first.indexOf(QLatin1Char('/'));
        if (slash > 0) {
            bool pOk = false;
            const int prefix = first.mid(slash + 1).toInt(&pOk);
            if (pOk && prefix >= 0 && prefix <= 32)
                ipv4MaskCfg = NetworkBridge::prefixToMask(prefix);
        }
    }

    return {
        {QStringLiteral("available"), true},
        {QStringLiteral("found"), true},
        {QStringLiteral("name"), name},
        {QStringLiteral("uuid"), uuid},
        {QStringLiteral("ssid"), ssid},
        {QStringLiteral("active"), active},
        {QStringLiteral("device"), activeDevice},
        {QStringLiteral("autoconnect"), settingAutoconnect(matched.settings)},
        {QStringLiteral("lastused"), con.value(QStringLiteral("timestamp")).toLongLong()},
        {QStringLiteral("security"), keyMgmt},
        {QStringLiteral("securityLabel"), NetworkBridge::securityLabel(keyMgmt)},
        {QStringLiteral("metered"), metered},
        {QStringLiteral("lowDataMode"), metered == 1},
        {QStringLiteral("clonedMac"), clonedMac},
        {QStringLiteral("mtu"), wireless.value(QStringLiteral("mtu")).toInt()},
        {QStringLiteral("ipv4Method"), ipv4.contains(QStringLiteral("method"))
                                           ? ipv4.value(QStringLiteral("method")).toString()
                                           : QStringLiteral("auto")},
        {QStringLiteral("ipv4Addresses"), cfgIpv4Addrs},
        {QStringLiteral("ipv4MaskCfg"), ipv4MaskCfg},
        {QStringLiteral("ipv4GatewayCfg"), ipv4.value(QStringLiteral("gateway")).toString()},
        {QStringLiteral("ipv4DhcpClientId"), ipv4.value(QStringLiteral("dhcp-client-id")).toString()},
        {QStringLiteral("ipv4DnsCfg"), configuredIpv4Dns(ipv4)},
        {QStringLiteral("ipv4DnsSearchCfg"), ipv4.value(QStringLiteral("dns-search")).toStringList()},
        {QStringLiteral("ipv4IgnoreAutoDns"), ipv4.value(QStringLiteral("ignore-auto-dns")).toBool()},
        {QStringLiteral("ipv6Method"), ipv6.contains(QStringLiteral("method"))
                                           ? ipv6.value(QStringLiteral("method")).toString()
                                           : QStringLiteral("auto")},
        {QStringLiteral("proxyMethod"), proxyMethod},
        {QStringLiteral("proxyPacUrl"), proxy.value(QStringLiteral("pac-url")).toString()},
        {QStringLiteral("hwMac"), hwMac},
        {QStringLiteral("activeMac"), activeMac},
        {QStringLiteral("liveIpv4"), ip4.firstIp},
        {QStringLiteral("livePrefix"), ip4.firstPrefix},
        {QStringLiteral("liveMask"), ip4.firstIp.isEmpty() ? QString() : NetworkBridge::prefixToMask(ip4.firstPrefix)},
        {QStringLiteral("ip4Addresses"), ip4.addresses},
        {QStringLiteral("ip4Gateway"), ip4.gateway},
        {QStringLiteral("ip4Dns"), ip4.dns},
        {QStringLiteral("ip4Domains"), ip4.domains},
        {QStringLiteral("ip6Addresses"), ip6.addresses},
        {QStringLiteral("ip6Gateway"), ip6.gateway},
        {QStringLiteral("speed"), static_cast<int>(speed)},
        {QStringLiteral("signal"), signal},
    };
}

QVariantMap queryVpnDetailsOnBus(const QDBusConnection &conn, const QString &service,
                                 const QString &nameOrUuid)
{
    ensureMetaTypesRegistered();

    bool nmOk = false;
    const QVariantMap nmProps = dbusGetAll(conn, service, QString::fromLatin1(kNmPath),
                                           QString::fromLatin1(kNmInterface), &nmOk);
    if (!nmOk) {
        return {
            {QStringLiteral("available"), false},
            {QStringLiteral("found"), false},
        };
    }

    if (nameOrUuid.trimmed().isEmpty()) {
        return {
            {QStringLiteral("available"), true},
            {QStringLiteral("found"), false},
        };
    }

    const MatchedConnection matched = findConnection(conn, service, nameOrUuid);
    if (matched.path.isEmpty()) {
        return {
            {QStringLiteral("available"), true},
            {QStringLiteral("found"), false},
        };
    }

    const QVariantMap con = matched.settings.value(QStringLiteral("connection"));
    const QVariantMap vpn = matched.settings.value(QStringLiteral("vpn"));
    const QVariantMap wg = matched.settings.value(QStringLiteral("wireguard"));
    const QVariantMap ipv4 = matched.settings.value(QStringLiteral("ipv4"));
    const QVariantMap ipv6 = matched.settings.value(QStringLiteral("ipv6"));

    const QString name = con.value(QStringLiteral("id")).toString();
    const QString uuid = con.value(QStringLiteral("uuid")).toString();
    const QString type = con.value(QStringLiteral("type")).toString();
    const QString serviceType = vpn.value(QStringLiteral("service-type")).toString();

    QVariantMap vpnDataMap;
    QString remote;
    QStringList endpoints;

    if (type == QLatin1String("vpn")) {
        const NMStringMap data = extractStringMap(vpn.value(QStringLiteral("data")));
        for (auto it = data.cbegin(); it != data.cend(); ++it)
            vpnDataMap.insert(it.key(), it.value());
        remote = data.value(QStringLiteral("remote")).trimmed();
        if (remote.isEmpty())
            remote = data.value(QStringLiteral("gateway")).trimmed();
        if (remote.isEmpty())
            remote = data.value(QStringLiteral("address")).trimmed();
        if (!remote.isEmpty())
            endpoints.append(remote);
    } else if (type == QLatin1String("wireguard")) {
        const NMVariantMapList peers = extractVariantMapList(wg.value(QStringLiteral("peers")));
        for (const QVariantMap &peer : peers) {
            const QString ep = peer.value(QStringLiteral("endpoint")).toString();
            if (!ep.isEmpty() && !endpoints.contains(ep))
                endpoints.append(ep);
        }
        if (!endpoints.isEmpty())
            remote = endpoints.first();
    }

    bool active = false;
    QString device = con.value(QStringLiteral("interface-name")).toString();
    QString ip;
    QStringList addresses = configuredIpv4Addresses(ipv4);
    for (const QString &addr6 : configuredIpv6Addresses(ipv6)) {
        if (!addresses.contains(addr6))
            addresses.append(addr6);
    }
    QStringList dns = configuredIpv4Dns(ipv4);
    for (const QString &dns6 : configuredIpv6Dns(ipv6)) {
        if (!dns.contains(dns6))
            dns.append(dns6);
    }

    for (const ActiveConInfo &ac : listActiveConnections(conn, service, nmProps)) {
        if (ac.state != kNmActiveStateActivated)
            continue;
        if (ac.conPath != matched.path && (uuid.isEmpty() || ac.uuid != uuid))
            continue;
        active = true;
        Ip4Details ip4 = readIp4Config(conn, service, ac.ip4ConfigPath);
        Ip6Details ip6 = readIp6Config(conn, service, ac.ip6ConfigPath);
        if (!ac.devicePaths.isEmpty()) {
            const QVariantMap dProps = dbusGetAll(conn, service, ac.devicePaths.first(),
                                                  QString::fromLatin1(kNmDeviceInterface));
            const QString iface = dProps.value(QStringLiteral("Interface")).toString();
            if (!iface.isEmpty())
                device = iface;
            if (ip4.addresses.isEmpty() && ip4.dns.isEmpty()) {
                const QString devIp4 = dProps.value(QStringLiteral("Ip4Config")).value<QDBusObjectPath>().path();
                ip4 = readIp4Config(conn, service, devIp4);
            }
            if (ip6.addresses.isEmpty() && ip6.dns.isEmpty()) {
                const QString devIp6 = dProps.value(QStringLiteral("Ip6Config")).value<QDBusObjectPath>().path();
                ip6 = readIp6Config(conn, service, devIp6);
            }
        }
        ip = ip4.firstIp;
        if (!ip4.addresses.isEmpty() || !ip6.addresses.isEmpty()) {
            addresses = ip4.addresses;
            for (const QString &addr6 : ip6.addresses) {
                if (!addresses.contains(addr6))
                    addresses.append(addr6);
            }
        }
        QStringList liveDns = ip4.dns;
        for (const QString &dns6 : ip6.dns) {
            if (!liveDns.contains(dns6))
                liveDns.append(dns6);
        }
        if (!liveDns.isEmpty())
            dns = liveDns;
        break;
    }

    return {
        {QStringLiteral("available"), true},
        {QStringLiteral("found"), true},
        {QStringLiteral("name"), name},
        {QStringLiteral("uuid"), uuid},
        {QStringLiteral("type"), type},
        {QStringLiteral("serviceType"), serviceType},
        {QStringLiteral("autoconnect"), settingAutoconnect(matched.settings)},
        {QStringLiteral("lastused"), con.value(QStringLiteral("timestamp")).toLongLong()},
        {QStringLiteral("active"), active},
        {QStringLiteral("remote"), remote},
        {QStringLiteral("endpoints"), endpoints},
        {QStringLiteral("device"), device},
        {QStringLiteral("ip"), ip},
        {QStringLiteral("addresses"), addresses},
        {QStringLiteral("dns"), dns},
        {QStringLiteral("vpnData"), vpnDataMap},
    };
}

} // namespace Nm
