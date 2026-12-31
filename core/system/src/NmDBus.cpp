#include "NmDBus_internal.h"
#include "DBusHelpers.h"
#include "NetworkBridge.h"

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
#include <QHostAddress>
#include <QLoggingCategory>
#include <QSet>
#include <QTimer>

#include <algorithm>
#include <arpa/inet.h>
#include <cmath>
#include <cstring>
#include <functional>
#include <mutex>
#include <pwd.h>
#include <unistd.h>

namespace Nm {

Q_LOGGING_CATEGORY(lcNetworkBridge, "lerp.system.networkbridge", QtInfoMsg)

QVariantMap demarshalMap(const QVariantMap &raw, bool *hadUnsupported)
{
    QVariantMap out;
    for (auto it = raw.cbegin(); it != raw.cend(); ++it) {
        bool childOk = true;
        const QVariant v = demarshalValue(it.value(), &childOk, hadUnsupported);
        if (childOk) {
            out.insert(it.key(), v);
        } else if (hadUnsupported) {
            *hadUnsupported = true;
        }
    }
    return out;
}

QVariant demarshalValue(const QVariant &value, bool *ok, bool *hadUnsupported)
{
    if (ok)
        *ok = true;
    const QVariant unwrapped = lerp::core::dbus::unwrapVariant(value);
    if (unwrapped.userType() != qMetaTypeId<QDBusArgument>())
        return unwrapped;

    const QDBusArgument arg = unwrapped.value<QDBusArgument>();
    const QString sig = arg.currentSignature();

    if (sig == QLatin1String("au")) {
        NMUIntList list;
        arg >> list;
        return QVariant::fromValue(list);
    }
    if (sig == QLatin1String("aau")) {
        NMUIntListList list;
        arg >> list;
        return QVariant::fromValue(list);
    }
    if (sig == QLatin1String("a{ss}")) {
        NMStringMap map;
        arg >> map;
        return QVariant::fromValue(map);
    }
    if (sig == QLatin1String("a{sv}")) {
        QVariantMap map;
        arg >> map;
        return demarshalMap(map, hadUnsupported);
    }
    if (sig == QLatin1String("aa{sv}")) {
        NMVariantMapList rawList;
        arg >> rawList;
        NMVariantMapList out;
        out.reserve(rawList.size());
        for (const QVariantMap &m : rawList)
            out.append(demarshalMap(m, hadUnsupported));
        return QVariant::fromValue(out);
    }
    if (sig == QLatin1String("aay")) {
        NMByteArrayList list;
        arg >> list;
        return QVariant::fromValue(list);
    }
    if (sig == QLatin1String("ao")) {
        NMObjectPathList list;
        arg >> list;
        return QVariant::fromValue(list);
    }
    if (sig == QLatin1String("ay")) {
        QByteArray bytes;
        arg >> bytes;
        return bytes;
    }
    if (sig == QLatin1String("as")) {
        QStringList list;
        arg >> list;
        return list;
    }
    if (sig == QLatin1String("a(ayuay)")) {
        NMIPv6AddressList list;
        arg >> list;
        return QVariant::fromValue(list);
    }
    if (sig == QLatin1String("a(ayuayu)")) {
        NMIPv6RouteList list;
        arg >> list;
        return QVariant::fromValue(list);
    }

    qCDebug(lcNetworkBridge) << "skipping unsupported D-Bus signature:" << sig;
    if (ok)
        *ok = false;
    if (hadUnsupported)
        *hadUnsupported = true;
    return {};
}

QString activeStateString(quint32 state)
{
    switch (state) {
    case kNmActiveStateActivating:
        return QStringLiteral("activating");
    case kNmActiveStateActivated:
        return QStringLiteral("activated");
    case kNmActiveStateDeactivating:
        return QStringLiteral("deactivating");
    default:
        return QStringLiteral("disconnected");
    }
}

QVariantMap dbusGetAll(const QDBusConnection &conn, const QString &service,
                       const QString &path, const QString &interface,
                       bool *ok)
{
    if (ok)
        *ok = false;
    if (!lerp::core::dbus::isValidObjectPath(path))
        return {};
    const auto props = lerp::core::dbus::getAllProperties(conn, service, path, interface, kQueryTimeoutMs);
    if (!props)
        return {};
    if (ok)
        *ok = true;
    return demarshalMap(*props);
}

QVariant dbusGetProp(const QDBusConnection &conn, const QString &service,
                     const QString &path, const QString &interface,
                     const QString &prop, bool *ok)
{
    if (ok)
        *ok = false;
    if (!lerp::core::dbus::isValidObjectPath(path))
        return {};
    const auto val = lerp::core::dbus::getProperty(conn, service, path, interface, prop, kQueryTimeoutMs);
    if (!val)
        return {};
    if (ok)
        *ok = true;
    return demarshalValue(*val);
}

QString decodedSsid(const NMSettingsMap &settings)
{
    const QVariantMap wifi = settings.value(QStringLiteral("802-11-wireless"));
    const QByteArray bytes = extractByteArray(wifi.value(QStringLiteral("ssid")));
    if (!bytes.isEmpty())
        return QString::fromUtf8(bytes);
    return settings.value(QStringLiteral("connection")).value(QStringLiteral("id")).toString();
}

NMManagedObjectsMap demarshalManagedObjects(const QVariant &raw)
{
    NMManagedObjectsMap out;
    const QVariant unwrapped = lerp::core::dbus::unwrapVariant(raw);
    if (unwrapped.userType() == qMetaTypeId<NMManagedObjectsMap>()) {
        return unwrapped.value<NMManagedObjectsMap>();
    }
    if (unwrapped.userType() == qMetaTypeId<QDBusArgument>()) {
        unwrapped.value<QDBusArgument>() >> out;
    }
    return out;
}

NMSettingsMap demarshalSettings(const QVariant &raw, bool *hadUnsupported)
{
    if (hadUnsupported)
        *hadUnsupported = false;
    NMSettingsMap out;
    const QVariant unwrapped = lerp::core::dbus::unwrapVariant(raw);
    if (unwrapped.userType() == qMetaTypeId<NMSettingsMap>()) {
        const NMSettingsMap src = unwrapped.value<NMSettingsMap>();
        for (auto it = src.cbegin(); it != src.cend(); ++it)
            out.insert(it.key(), demarshalMap(it.value(), hadUnsupported));
        return out;
    }
    if (unwrapped.userType() == qMetaTypeId<QDBusArgument>()) {
        NMSettingsMap src;
        unwrapped.value<QDBusArgument>() >> src;
        for (auto it = src.cbegin(); it != src.cend(); ++it)
            out.insert(it.key(), demarshalMap(it.value(), hadUnsupported));
        return out;
    }
    if (hadUnsupported)
        *hadUnsupported = true;
    return out;
}

void ensureMetaTypesRegistered()
{
    static std::once_flag once;
    std::call_once(once, []() {
        qDBusRegisterMetaType<NMSettingsMap>();
        qDBusRegisterMetaType<NMManagedObjectsMap>();
        qDBusRegisterMetaType<NMStringMap>();
        qDBusRegisterMetaType<NMVariantMapList>();
        qDBusRegisterMetaType<NMUIntList>();
        qDBusRegisterMetaType<NMUIntListList>();
        qDBusRegisterMetaType<NMByteArrayList>();
        qDBusRegisterMetaType<NMObjectPathList>();
        qDBusRegisterMetaType<NMIPv6Address>();
        qDBusRegisterMetaType<NMIPv6AddressList>();
        qDBusRegisterMetaType<NMIPv6Route>();
        qDBusRegisterMetaType<NMIPv6RouteList>();
    });
}

QByteArray extractByteArray(const QVariant &value)
{
    const QVariant v = demarshalValue(value);
    if (v.typeId() == QMetaType::QByteArray)
        return v.toByteArray();
    if (v.typeId() == QMetaType::QString)
        return v.toString().toUtf8();
    return {};
}

NMObjectPathList extractObjectPaths(const QVariant &value)
{
    const QVariant v = demarshalValue(value);
    if (v.userType() == qMetaTypeId<NMObjectPathList>())
        return v.value<NMObjectPathList>();
    NMObjectPathList out;
    if (v.typeId() == QMetaType::QVariantList) {
        for (const QVariant &item : v.toList()) {
            if (item.userType() == qMetaTypeId<QDBusObjectPath>())
                out.append(item.value<QDBusObjectPath>());
            else if (!item.toString().isEmpty())
                out.append(QDBusObjectPath(item.toString()));
        }
    } else if (v.typeId() == QMetaType::QStringList) {
        for (const QString &s : v.toStringList()) {
            if (!s.isEmpty())
                out.append(QDBusObjectPath(s));
        }
    }
    return out;
}

NMStringMap extractStringMap(const QVariant &value)
{
    const QVariant v = demarshalValue(value);
    if (v.userType() == qMetaTypeId<NMStringMap>())
        return v.value<NMStringMap>();
    NMStringMap out;
    if (v.typeId() == QMetaType::QVariantMap) {
        const QVariantMap map = v.toMap();
        for (auto it = map.cbegin(); it != map.cend(); ++it)
            out.insert(it.key(), it.value().toString());
    }
    return out;
}

NMUIntList extractUIntList(const QVariant &value)
{
    const QVariant v = demarshalValue(value);
    if (v.userType() == qMetaTypeId<NMUIntList>())
        return v.value<NMUIntList>();
    NMUIntList out;
    if (v.typeId() == QMetaType::QVariantList) {
        for (const QVariant &item : v.toList())
            out.append(item.toUInt());
    }
    return out;
}

NMVariantMapList extractVariantMapList(const QVariant &value)
{
    const QVariant v = demarshalValue(value);
    if (v.userType() == qMetaTypeId<NMVariantMapList>())
        return v.value<NMVariantMapList>();
    NMVariantMapList out;
    if (v.typeId() == QMetaType::QVariantList) {
        for (const QVariant &item : v.toList()) {
            if (item.typeId() == QMetaType::QVariantMap)
                out.append(item.toMap());
        }
    }
    return out;
}

MatchedConnection findConnection(const QDBusConnection &conn, const QString &service,
                                 const QString &uuidOrName, const QString &requiredType)
{
    MatchedConnection byId;
    MatchedConnection bySsid;
    const NMObjectPathList paths = listConnectionPaths(conn, service);
    for (const QDBusObjectPath &p : paths) {
        bool ok = false;
        bool hadUnsupported = false;
        const NMSettingsMap settings = getConnectionSettings(conn, service, p.path(), &ok, &hadUnsupported);
        if (!ok)
            continue;
        const QVariantMap con = settings.value(QStringLiteral("connection"));
        const QString type = con.value(QStringLiteral("type")).toString();
        if (!requiredType.isEmpty() && type != requiredType)
            continue;

        const QString uuid = con.value(QStringLiteral("uuid")).toString();
        if (!uuid.isEmpty() && uuid == uuidOrName)
            return MatchedConnection{p.path(), settings, hadUnsupported};

        const QString id = con.value(QStringLiteral("id")).toString();
        if (byId.path.isEmpty() && id == uuidOrName)
            byId = MatchedConnection{p.path(), settings, hadUnsupported};

        if (bySsid.path.isEmpty() && type == QLatin1String("802-11-wireless")
            && decodedSsid(settings) == uuidOrName) {
            bySsid = MatchedConnection{p.path(), settings, hadUnsupported};
        }
    }
    if (!byId.path.isEmpty())
        return byId;
    return bySsid;
}

WifiDeviceInfo findPrimaryWifiDevice(const QDBusConnection &conn, const QString &service)
{
    WifiDeviceInfo out;
    const NMObjectPathList devices = listDevicePaths(conn, service);
    for (const QDBusObjectPath &dp : devices) {
        const QString devPath = dp.path();
        const QVariantMap devProps = dbusGetAll(conn, service, devPath,
                                                QString::fromLatin1(kNmDeviceInterface));
        if (devProps.value(QStringLiteral("DeviceType")).toUInt() != kNmDeviceTypeWifi)
            continue;
        out.path = devPath;
        out.interface = devProps.value(QStringLiteral("Interface")).toString();
        out.hwMac = devProps.value(QStringLiteral("HwAddress")).toString();
        out.autoconnect = devProps.contains(QStringLiteral("Autoconnect"))
            ? devProps.value(QStringLiteral("Autoconnect")).toBool()
            : true;
        out.state = devProps.value(QStringLiteral("State")).toUInt();
        out.activeConPath = devProps.value(QStringLiteral("ActiveConnection")).value<QDBusObjectPath>().path();

        const QVariantMap wirelessProps = dbusGetAll(conn, service, devPath,
                                                     QString::fromLatin1(kNmWirelessInterface));
        out.permMac = wirelessProps.value(QStringLiteral("PermHwAddress")).toString();
        if (out.hwMac.isEmpty())
            out.hwMac = wirelessProps.value(QStringLiteral("HwAddress")).toString();
        out.bitrate = wirelessProps.value(QStringLiteral("Bitrate")).toUInt();
        out.activeApPath = wirelessProps.value(QStringLiteral("ActiveAccessPoint")).value<QDBusObjectPath>().path();
        if (lerp::core::dbus::isValidObjectPath(out.activeApPath)) {
            out.signal = dbusGetProp(conn, service, out.activeApPath,
                                     QString::fromLatin1(kNmAccessPointInterface),
                                     QStringLiteral("Strength")).toInt();
        }
        break;
    }
    return out;
}

QString formatMacBytes(const QByteArray &bytes)
{
    if (bytes.size() != 6)
        return {};
    QStringList parts;
    parts.reserve(6);
    for (int i = 0; i < 6; ++i)
        parts.append(QStringLiteral("%1").arg(static_cast<unsigned char>(bytes.at(i)), 2, 16, QLatin1Char('0')).toUpper());
    return parts.join(QLatin1Char(':'));
}

NMSettingsMap getConnectionSettings(const QDBusConnection &conn, const QString &service,
                                    const QString &conPath, bool *ok,
                                    bool *hadUnsupported)
{
    if (ok)
        *ok = false;
    if (hadUnsupported)
        *hadUnsupported = false;
    if (!conn.isConnected() || !lerp::core::dbus::isValidObjectPath(conPath))
        return {};
    QDBusMessage msg = QDBusMessage::createMethodCall(
        service, conPath, QString::fromLatin1(kNmConnectionInterface),
        QStringLiteral("GetSettings"));
    const QDBusMessage reply = conn.call(msg, QDBus::Block, kQueryTimeoutMs);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return {};
    if (ok)
        *ok = true;
    return demarshalSettings(reply.arguments().at(0), hadUnsupported);
}

QString ipv6FromBytes(const QByteArray &bytes)
{
    if (bytes.size() != 16)
        return {};
    Q_IPV6ADDR addr;
    std::memcpy(addr.c, bytes.constData(), 16);
    return QHostAddress(addr).toString();
}

bool isApEnterprise(quint32 wpaFlags, quint32 rsnFlags)
{
    return (rsnFlags & (kNmApSecKeyMgmt8021x | kNmApSecKeyMgmtEapSuiteB192)) != 0u
        || (wpaFlags & kNmApSecKeyMgmt8021x) != 0u;
}

bool isApEnterpriseOnly(quint32 wpaFlags, quint32 rsnFlags)
{
    return isApEnterprise(wpaFlags, rsnFlags) && !isApPskOrSae(wpaFlags, rsnFlags);
}

bool isApOweOnly(quint32 flags, quint32 wpaFlags, quint32 rsnFlags)
{
    Q_UNUSED(flags);
    return wpaFlags == 0u
        && (rsnFlags & (kNmApSecKeyMgmtOwe | kNmApSecKeyMgmtOweTm)) != 0u
        && !isApPskOrSae(wpaFlags, rsnFlags)
        && !isApEnterprise(wpaFlags, rsnFlags);
}

bool isApPskOrSae(quint32 wpaFlags, quint32 rsnFlags)
{
    return (rsnFlags & (kNmApSecKeyMgmtPsk | kNmApSecKeyMgmtSae)) != 0u
        || (wpaFlags & kNmApSecKeyMgmtPsk) != 0u;
}

bool isApPureOwe(quint32 wpaFlags, quint32 rsnFlags)
{
    return wpaFlags == 0u
        && (rsnFlags & kNmApSecKeyMgmtOwe) != 0u
        && (rsnFlags & kNmApSecKeyMgmtOweTm) == 0u
        && !isApPskOrSae(wpaFlags, rsnFlags)
        && !isApEnterprise(wpaFlags, rsnFlags);
}

bool isApSaeOnly(quint32 wpaFlags, quint32 rsnFlags)
{
    return (rsnFlags & kNmApSecKeyMgmtSae) != 0u
        && (rsnFlags & kNmApSecKeyMgmtPsk) == 0u
        && (wpaFlags & kNmApSecKeyMgmtPsk) == 0u;
}

bool isApWepOnly(quint32 flags, quint32 wpaFlags, quint32 rsnFlags)
{
    return (flags & kNmApFlagsPrivacy) != 0u && wpaFlags == 0u && rsnFlags == 0u;
}

NMObjectPathList listAccessPointPaths(const QDBusConnection &conn, const QString &service,
                                      const QString &wifiDevPath)
{
    if (!conn.isConnected() || !lerp::core::dbus::isValidObjectPath(wifiDevPath))
        return {};
    QDBusMessage msg = QDBusMessage::createMethodCall(
        service, wifiDevPath,
        QString::fromLatin1(kNmWirelessInterface), QStringLiteral("GetAllAccessPoints"));
    QDBusMessage reply = conn.call(msg, QDBus::Block, kQueryTimeoutMs);
    if (reply.type() == QDBusMessage::ErrorMessage
        && reply.errorName() == QLatin1String("org.freedesktop.DBus.Error.UnknownMethod")) {
        QDBusMessage fallback = QDBusMessage::createMethodCall(
            service, wifiDevPath,
            QString::fromLatin1(kNmWirelessInterface), QStringLiteral("GetAccessPoints"));
        reply = conn.call(fallback, QDBus::Block, kQueryTimeoutMs);
    }
    if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty())
        return extractObjectPaths(reply.arguments().at(0));

    return extractObjectPaths(dbusGetProp(conn, service, wifiDevPath,
                                          QString::fromLatin1(kNmWirelessInterface),
                                          QStringLiteral("AccessPoints")));
}

QList<ActiveConInfo> listActiveConnections(const QDBusConnection &conn, const QString &service,
                                           const QVariantMap &nmProps)
{
    QList<ActiveConInfo> out;
    const NMObjectPathList paths = extractObjectPaths(nmProps.value(QStringLiteral("ActiveConnections")));
    for (const QDBusObjectPath &p : paths) {
        const QString pathStr = p.path();
        if (!lerp::core::dbus::isValidObjectPath(pathStr))
            continue;
        const QVariantMap props = dbusGetAll(conn, service, pathStr,
                                             QString::fromLatin1(kNmActiveConInterface));
        if (props.isEmpty())
            continue;
        ActiveConInfo info;
        info.path = pathStr;
        info.conPath = props.value(QStringLiteral("Connection")).value<QDBusObjectPath>().path();
        info.uuid = props.value(QStringLiteral("Uuid")).toString();
        info.id = props.value(QStringLiteral("Id")).toString();
        info.type = props.value(QStringLiteral("Type")).toString();
        info.state = props.value(QStringLiteral("State")).toUInt();
        info.ip4ConfigPath = props.value(QStringLiteral("Ip4Config")).value<QDBusObjectPath>().path();
        info.ip6ConfigPath = props.value(QStringLiteral("Ip6Config")).value<QDBusObjectPath>().path();
        for (const QDBusObjectPath &dp : extractObjectPaths(props.value(QStringLiteral("Devices")))) {
            if (lerp::core::dbus::isValidObjectPath(dp.path()))
                info.devicePaths.append(dp.path());
        }
        out.append(std::move(info));
    }
    return out;
}

NMObjectPathList listConnectionPaths(const QDBusConnection &conn, const QString &service,
                                     bool *ok)
{
    if (ok)
        *ok = false;
    if (!conn.isConnected())
        return {};
    QDBusMessage msg = QDBusMessage::createMethodCall(
        service, QString::fromLatin1(kNmSettingsPath),
        QString::fromLatin1(kNmSettingsInterface), QStringLiteral("ListConnections"));
    const QDBusMessage reply = conn.call(msg, QDBus::Block, kQueryTimeoutMs);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return {};
    if (ok)
        *ok = true;
    return extractObjectPaths(reply.arguments().at(0));
}

NMObjectPathList listDevicePaths(const QDBusConnection &conn, const QString &service)
{
    if (!conn.isConnected())
        return {};
    QDBusMessage msg = QDBusMessage::createMethodCall(
        service, QString::fromLatin1(kNmPath),
        QString::fromLatin1(kNmInterface), QStringLiteral("GetDevices"));
    const QDBusMessage reply = conn.call(msg, QDBus::Block, kQueryTimeoutMs);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return {};
    return extractObjectPaths(reply.arguments().at(0));
}

QVariant lookupChange(const QVariantMap &changes, const char *camel, const char *snake,
                      bool *found)
{
    const QString k1 = QString::fromLatin1(camel);
    if (changes.contains(k1)) {
        if (found)
            *found = true;
        return changes.value(k1);
    }
    if (snake) {
        const QString k2 = QString::fromLatin1(snake);
        if (changes.contains(k2)) {
            if (found)
                *found = true;
            return changes.value(k2);
        }
    }
    if (found)
        *found = false;
    return {};
}

QDBusConnection networkBus()
{
    return networkBusType() == QDBusConnection::SessionBus
        ? QDBusConnection::sessionBus()
        : QDBusConnection::systemBus();
}

QDBusConnection::BusType networkBusType()
{
    if (qEnvironmentVariable("LERP_NETWORK_BUS") == QLatin1String("session")
        || qEnvironmentVariable("LERP_NM_BUS") == QLatin1String("session")) {
        return QDBusConnection::SessionBus;
    }
    return QDBusConnection::SystemBus;
}

QString nmServiceName()
{
    const QString override = qEnvironmentVariable("LERP_NM_SERVICE").trimmed();
    return override.isEmpty() ? QStringLiteral("org.freedesktop.NetworkManager") : override;
}

bool parseMetered(const QVariant &v, qint32 *outCode)
{
    if (v.typeId() == QMetaType::Bool) {
        *outCode = v.toBool() ? 1 : 2;
        return true;
    }
    if (v.typeId() == QMetaType::QString) {
        const QString raw = v.toString();
        if (lerp::core::dbus::hasControlChars(raw))
            return false;
        const QString s = raw.trimmed().toLower();
        if (s == QLatin1String("unknown") || s == QLatin1String("0") || s == QLatin1String("default")) {
            *outCode = 0;
            return true;
        }
        if (s == QLatin1String("yes") || s == QLatin1String("1") || s == QLatin1String("true")) {
            *outCode = 1;
            return true;
        }
        if (s == QLatin1String("no") || s == QLatin1String("2") || s == QLatin1String("false")) {
            *outCode = 2;
            return true;
        }
        return false;
    }
    if (v.typeId() == QMetaType::Double || v.typeId() == QMetaType::Float) {
        const double d = v.toDouble();
        if (!std::isfinite(d) || std::floor(d) != d)
            return false;
        const qlonglong n = static_cast<qlonglong>(d);
        if (n < 0 || n > 2)
            return false;
        *outCode = static_cast<qint32>(n);
        return true;
    }
    bool ok = false;
    const qlonglong n = v.toLongLong(&ok);
    if (!ok || n < 0 || n > 2)
        return false;
    *outCode = static_cast<qint32>(n);
    return true;
}

bool parseMtu(const QVariant &v, quint32 *outMtu)
{
    if (v.typeId() == QMetaType::Bool)
        return false;
    if (v.typeId() == QMetaType::QString) {
        const QString raw = v.toString();
        if (lerp::core::dbus::hasControlChars(raw))
            return false;
        const QString s = raw.trimmed();
        if (s.compare(QLatin1String("auto"), Qt::CaseInsensitive) == 0) {
            *outMtu = 0u;
            return true;
        }
        bool ok = false;
        const qlonglong n = s.toLongLong(&ok, 10);
        if (!ok || n < 0 || n > 9000 || (n != 0 && n < 68))
            return false;
        *outMtu = static_cast<quint32>(n);
        return true;
    }
    if (v.typeId() == QMetaType::Double || v.typeId() == QMetaType::Float) {
        const double d = v.toDouble();
        if (!std::isfinite(d) || std::floor(d) != d || d < 0.0 || d > 9000.0)
            return false;
        const qlonglong n = static_cast<qlonglong>(d);
        if (n != 0 && n < 68)
            return false;
        *outMtu = static_cast<quint32>(n);
        return true;
    }
    bool ok = false;
    const qlonglong n = v.toLongLong(&ok);
    if (!ok || n < 0 || n > 9000 || (n != 0 && n < 68))
        return false;
    *outMtu = static_cast<quint32>(n);
    return true;
}

Ip4Details readIp4Config(const QDBusConnection &conn, const QString &service, const QString &path)
{
    Ip4Details out;
    if (!lerp::core::dbus::isValidObjectPath(path))
        return out;
    const QVariantMap props = dbusGetAll(conn, service, path,
                                         QString::fromLatin1(kNmIp4ConfigInterface));
    if (props.isEmpty())
        return out;

    const NMVariantMapList addrData = extractVariantMapList(props.value(QStringLiteral("AddressData")));
    for (const QVariantMap &entry : addrData) {
        const QString addr = entry.value(QStringLiteral("address")).toString();
        const int prefix = entry.value(QStringLiteral("prefix")).toInt();
        if (addr.isEmpty())
            continue;
        if (out.firstIp.isEmpty()) {
            out.firstIp = addr;
            out.firstPrefix = prefix;
        }
        out.addresses.append(QStringLiteral("%1/%2").arg(addr).arg(prefix));
    }
    out.gateway = props.value(QStringLiteral("Gateway")).toString();

    const NMVariantMapList nsData = extractVariantMapList(props.value(QStringLiteral("NameserverData")));
    for (const QVariantMap &entry : nsData) {
        const QString addr = entry.value(QStringLiteral("address")).toString();
        if (!addr.isEmpty() && !out.dns.contains(addr))
            out.dns.append(addr);
    }
    if (out.dns.isEmpty()) {
        const NMUIntList nsRaw = extractUIntList(props.value(QStringLiteral("Nameservers")));
        for (quint32 raw : nsRaw) {
            const QString addr = NetworkBridge::ipv4FromNetworkOrder(raw);
            if (!addr.isEmpty() && !out.dns.contains(addr))
                out.dns.append(addr);
        }
    }

    const QStringList domains = props.value(QStringLiteral("Domains")).toStringList();
    const QStringList searches = props.value(QStringLiteral("Searches")).toStringList();
    for (const QString &d : domains) {
        if (!d.isEmpty() && !out.domains.contains(d))
            out.domains.append(d);
    }
    for (const QString &s : searches) {
        if (!s.isEmpty() && !out.domains.contains(s))
            out.domains.append(s);
    }
    return out;
}

Ip6Details readIp6Config(const QDBusConnection &conn, const QString &service, const QString &path)
{
    Ip6Details out;
    if (!lerp::core::dbus::isValidObjectPath(path))
        return out;
    const QVariantMap props = dbusGetAll(conn, service, path,
                                         QString::fromLatin1(kNmIp6ConfigInterface));
    if (props.isEmpty())
        return out;

    const NMVariantMapList addrData = extractVariantMapList(props.value(QStringLiteral("AddressData")));
    for (const QVariantMap &entry : addrData) {
        const QString addr = entry.value(QStringLiteral("address")).toString();
        const int prefix = entry.value(QStringLiteral("prefix")).toInt();
        if (!addr.isEmpty())
            out.addresses.append(QStringLiteral("%1/%2").arg(addr).arg(prefix));
    }
    out.gateway = props.value(QStringLiteral("Gateway")).toString();

    const QVariant rawNsData = demarshalValue(props.value(QStringLiteral("NameserverData")));
    if (rawNsData.userType() == qMetaTypeId<NMVariantMapList>()) {
        for (const QVariantMap &entry : rawNsData.value<NMVariantMapList>()) {
            const QString addr = entry.value(QStringLiteral("address")).toString().trimmed();
            if (!addr.isEmpty() && !out.dns.contains(addr))
                out.dns.append(addr);
        }
    } else if (rawNsData.typeId() == QMetaType::QStringList) {
        for (const QString &entry : rawNsData.toStringList()) {
            const QString addr = entry.trimmed();
            if (!addr.isEmpty() && !out.dns.contains(addr))
                out.dns.append(addr);
        }
    } else if (rawNsData.typeId() == QMetaType::QVariantList) {
        for (const QVariant &item : rawNsData.toList()) {
            const QString addr = item.typeId() == QMetaType::QVariantMap
                ? item.toMap().value(QStringLiteral("address")).toString().trimmed()
                : item.toString().trimmed();
            if (!addr.isEmpty() && !out.dns.contains(addr))
                out.dns.append(addr);
        }
    }
    if (out.dns.isEmpty()) {
        const QVariant rawNs = demarshalValue(props.value(QStringLiteral("Nameservers")));
        if (rawNs.userType() == qMetaTypeId<NMByteArrayList>()) {
            for (const QByteArray &bytes : rawNs.value<NMByteArrayList>()) {
                const QString addr = ipv6FromBytes(bytes);
                if (!addr.isEmpty() && !out.dns.contains(addr))
                    out.dns.append(addr);
            }
        } else if (rawNs.typeId() == QMetaType::QStringList) {
            for (const QString &entry : rawNs.toStringList()) {
                const QString addr = entry.trimmed();
                if (!addr.isEmpty() && !out.dns.contains(addr))
                    out.dns.append(addr);
            }
        } else if (rawNs.typeId() == QMetaType::QVariantList) {
            for (const QVariant &item : rawNs.toList()) {
                const QString addr = item.typeId() == QMetaType::QByteArray
                    ? ipv6FromBytes(item.toByteArray())
                    : item.toString().trimmed();
                if (!addr.isEmpty() && !out.dns.contains(addr))
                    out.dns.append(addr);
            }
        }
    }
    return out;
}

QString readTrimmedFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll()).trimmed();
}

bool settingAutoconnect(const NMSettingsMap &settings)
{
    const QVariantMap con = settings.value(QStringLiteral("connection"));
    return con.contains(QStringLiteral("autoconnect"))
        ? con.value(QStringLiteral("autoconnect")).toBool()
        : true;
}

QStringList splitListInput(const QVariant &v)
{
    QStringList out;
    if (v.typeId() == QMetaType::QStringList) {
        for (const QString &s : v.toStringList()) {
            const QString t = s.trimmed();
            if (!t.isEmpty() && !out.contains(t))
                out.append(t);
        }
        return out;
    }
    if (v.typeId() == QMetaType::QVariantList) {
        for (const QVariant &item : v.toList()) {
            const QString t = item.toString().trimmed();
            if (!t.isEmpty() && !out.contains(t))
                out.append(t);
        }
        return out;
    }
    const QString raw = v.toString();
    for (const QString &part : raw.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString t = part.trimmed();
        if (!t.isEmpty() && !out.contains(t))
            out.append(t);
    }
    return out;
}

QString currentUserPermission()
{
    QString user;
    if (const struct passwd *pw = ::getpwuid(::geteuid())) {
        if (pw->pw_name && pw->pw_name[0] != '\0')
            user = QString::fromLocal8Bit(pw->pw_name);
    }
    if (user.isEmpty())
        user = qEnvironmentVariable("USER").trimmed();
    if (user.isEmpty() || lerp::core::dbus::hasControlChars(user) || user.contains(QLatin1Char(':')))
        return {};
    return QStringLiteral("user:") + user;
}

bool canModifySystemConnections(const QDBusConnection &conn, const QString &service)
{
    ensureMetaTypesRegistered();
    if (!conn.isConnected())
        return false;

    QDBusMessage msg = QDBusMessage::createMethodCall(
        service, QString::fromLatin1(kNmPath),
        QString::fromLatin1(kNmInterface), QStringLiteral("GetPermissions"));
    const QDBusMessage reply = conn.call(msg, QDBus::Block, kQueryTimeoutMs);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        // Older or mock NetworkManager instances without GetPermissions fall back to legacy behavior.
        return reply.errorName() == QLatin1String("org.freedesktop.DBus.Error.UnknownMethod")
            || reply.errorName() == QLatin1String("org.freedesktop.DBus.Error.UnknownInterface");
    }

    const NMStringMap perms = extractStringMap(reply.arguments().at(0));
    const auto it = perms.constFind(QStringLiteral("org.freedesktop.NetworkManager.settings.modify.system"));
    if (it == perms.cend())
        return false;
    return it.value().compare(QLatin1String("yes"), Qt::CaseInsensitive) == 0;
}

void applyDefaultUserScope(QVariantMap *con, const QDBusConnection &conn, const QString &service,
                           bool forceUserScope)
{
    if (!con)
        return;
    if (!forceUserScope && canModifySystemConnections(conn, service))
        return;
    const QString perm = currentUserPermission();
    if (!perm.isEmpty())
        con->insert(QStringLiteral("permissions"), QStringList{perm});
}

void updateConnectionAsync(NetworkBridge *self,
                           const QDBusConnection &conn,
                           const QString &service,
                           const QString &conPath,
                           const NMSettingsMap &settings,
                           const QString &fallbackError,
                           std::function<void(bool ok, const QString &error)> onDone)
{
    QDBusMessage msg = QDBusMessage::createMethodCall(
        service, conPath, QString::fromLatin1(kNmConnectionInterface), QStringLiteral("Update2"));
    msg.setInteractiveAuthorizationAllowed(true);
    msg << QVariant::fromValue(settings)
        << static_cast<quint32>(0)
        << QVariantMap{};

    auto *watcher = new QDBusPendingCallWatcher(conn.asyncCall(msg, kInteractiveTimeoutMs), self);
    QObject::connect(watcher, &QDBusPendingCallWatcher::finished, self,
                     [self, service, conPath, settings, fallbackError, onDone = std::move(onDone)](
                         QDBusPendingCallWatcher *w) {
                         w->deleteLater();
                         const QDBusMessage reply = w->reply();
                         if (reply.type() == QDBusMessage::ReplyMessage) {
                             onDone(true, QString());
                             return;
                         }
                         if (reply.errorName() == QLatin1String("org.freedesktop.DBus.Error.UnknownMethod")) {
                             QDBusConnection bus = networkBus();
                             QDBusMessage legacy = QDBusMessage::createMethodCall(
                                 service, conPath, QString::fromLatin1(kNmConnectionInterface),
                                 QStringLiteral("Update"));
                             legacy.setInteractiveAuthorizationAllowed(true);
                             legacy << QVariant::fromValue(settings);
                             auto *w2 = new QDBusPendingCallWatcher(
                                 bus.asyncCall(legacy, kInteractiveTimeoutMs), self);
                             QObject::connect(w2, &QDBusPendingCallWatcher::finished, self,
                                              [fallbackError, onDone](QDBusPendingCallWatcher *watcher2) {
                                                  watcher2->deleteLater();
                                                  const QDBusMessage reply2 = watcher2->reply();
                                                  if (reply2.type() == QDBusMessage::ReplyMessage)
                                                      onDone(true, QString());
                                                  else
                                                      onDone(false, lerp::core::dbus::formatError(QDBusError(reply2), fallbackError));
                                              });
                             return;
                         }
                         onDone(false, lerp::core::dbus::formatError(QDBusError(reply), fallbackError));
                     });
}

} // namespace Nm
