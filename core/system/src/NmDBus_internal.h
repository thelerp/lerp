#pragma once

// Internal NetworkManager D-Bus layer. Not part of the public C++ API.

#include <QByteArray>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusObjectPath>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

class NetworkBridge;

struct NMIPv6Address
{
    QByteArray address;
    quint32 prefix = 0;
    QByteArray gateway;
};

struct NMIPv6Route
{
    QByteArray dest;
    quint32 prefix = 0;
    QByteArray nextHop;
    quint32 metric = 0;
};

Q_DECLARE_METATYPE(NMIPv6Address)
Q_DECLARE_METATYPE(NMIPv6Route)

inline QDBusArgument &operator<<(QDBusArgument &arg, const NMIPv6Address &a)
{
    arg.beginStructure();
    arg << a.address << a.prefix << a.gateway;
    arg.endStructure();
    return arg;
}

inline const QDBusArgument &operator>>(const QDBusArgument &arg, NMIPv6Address &a)
{
    arg.beginStructure();
    arg >> a.address >> a.prefix >> a.gateway;
    arg.endStructure();
    return arg;
}

inline QDBusArgument &operator<<(QDBusArgument &arg, const NMIPv6Route &r)
{
    arg.beginStructure();
    arg << r.dest << r.prefix << r.nextHop << r.metric;
    arg.endStructure();
    return arg;
}

inline const QDBusArgument &operator>>(const QDBusArgument &arg, NMIPv6Route &r)
{
    arg.beginStructure();
    arg >> r.dest >> r.prefix >> r.nextHop >> r.metric;
    arg.endStructure();
    return arg;
}

using NMIPv6AddressList = QList<NMIPv6Address>;
using NMIPv6RouteList = QList<NMIPv6Route>;

namespace Nm {

inline constexpr int kQueryTimeoutMs = 1500;
inline constexpr int kMutateTimeoutMs = 5000;
inline constexpr int kInteractiveTimeoutMs = 120000;

inline constexpr auto kUnsupportedSettingsError =
    "Connection contains unsupported settings that cannot be safely updated.";

inline constexpr auto kDBusService = "org.freedesktop.DBus";
inline constexpr auto kDBusPath = "/org/freedesktop/DBus";
inline constexpr auto kDBusInterface = "org.freedesktop.DBus";
inline constexpr auto kPropsInterface = "org.freedesktop.DBus.Properties";
inline constexpr auto kObjectManagerInterface = "org.freedesktop.DBus.ObjectManager";

inline constexpr auto kNmPath = "/org/freedesktop/NetworkManager";
inline constexpr auto kNmInterface = "org.freedesktop.NetworkManager";
inline constexpr auto kNmSettingsPath = "/org/freedesktop/NetworkManager/Settings";
inline constexpr auto kNmSettingsInterface = "org.freedesktop.NetworkManager.Settings";
inline constexpr auto kNmConnectionInterface = "org.freedesktop.NetworkManager.Settings.Connection";
inline constexpr auto kNmDeviceInterface = "org.freedesktop.NetworkManager.Device";
inline constexpr auto kNmWirelessInterface = "org.freedesktop.NetworkManager.Device.Wireless";
inline constexpr auto kNmAccessPointInterface = "org.freedesktop.NetworkManager.AccessPoint";
inline constexpr auto kNmActiveConInterface = "org.freedesktop.NetworkManager.Connection.Active";
inline constexpr auto kNmIp4ConfigInterface = "org.freedesktop.NetworkManager.IP4Config";
inline constexpr auto kNmIp6ConfigInterface = "org.freedesktop.NetworkManager.IP6Config";

inline constexpr quint32 kNmDeviceTypeWifi = 2;
inline constexpr quint32 kNmActiveStateActivating = 1;
inline constexpr quint32 kNmActiveStateActivated = 2;
inline constexpr quint32 kNmActiveStateDeactivating = 3;

inline constexpr quint32 kNmApFlagsPrivacy = 0x00000001u;
inline constexpr quint32 kNmApSecKeyMgmtPsk = 0x00000100u;
inline constexpr quint32 kNmApSecKeyMgmt8021x = 0x00000200u;
inline constexpr quint32 kNmApSecKeyMgmtSae = 0x00000400u;
inline constexpr quint32 kNmApSecKeyMgmtOwe = 0x00000800u;
inline constexpr quint32 kNmApSecKeyMgmtOweTm = 0x00001000u;
inline constexpr quint32 kNmApSecKeyMgmtEapSuiteB192 = 0x00002000u;
inline constexpr int kApDebounceMs = 250;

using NMSettingsMap = QMap<QString, QVariantMap>;
using NMManagedObjectsMap = QMap<QDBusObjectPath, NMSettingsMap>;
using NMStringMap = QMap<QString, QString>;
using NMVariantMapList = QList<QVariantMap>;
using NMUIntList = QList<quint32>;
using NMUIntListList = QList<QList<quint32>>;
using NMByteArrayList = QList<QByteArray>;
using NMObjectPathList = QList<QDBusObjectPath>;

struct ActiveConInfo
{
    QString path;
    QString conPath;
    QString uuid;
    QString id;
    QString type;
    quint32 state = 0;
    QString ip4ConfigPath;
    QString ip6ConfigPath;
    QStringList devicePaths;
};

struct Ip4Details
{
    QStringList addresses;
    QString firstIp;
    int firstPrefix = 0;
    QString gateway;
    QStringList dns;
    QStringList domains;
};

struct Ip6Details
{
    QStringList addresses;
    QString gateway;
    QStringList dns;
};

struct WifiDeviceInfo
{
    QString path;
    QString interface;
    QString hwMac;
    QString permMac;
    QString activeConPath;
    QString activeApPath;
    bool autoconnect = true;
    quint32 state = 0;
    quint32 bitrate = 0;
    int signal = 0;
};

struct MatchedConnection
{
    QString path;
    NMSettingsMap settings;
    bool hadUnsupported = false;
};

QVariantMap demarshalMap(const QVariantMap &raw, bool *hadUnsupported = nullptr);
QVariant demarshalValue(const QVariant &value, bool *ok = nullptr, bool *hadUnsupported = nullptr);

QString activeStateString(quint32 state);
QVariantMap dbusGetAll(const QDBusConnection &conn, const QString &service,
                       const QString &path, const QString &interface,
                       bool *ok = nullptr);
QVariant dbusGetProp(const QDBusConnection &conn, const QString &service,
                     const QString &path, const QString &interface,
                     const QString &prop, bool *ok = nullptr);
QString decodedSsid(const NMSettingsMap &settings);
NMManagedObjectsMap demarshalManagedObjects(const QVariant &raw);
NMSettingsMap demarshalSettings(const QVariant &raw, bool *hadUnsupported = nullptr);
void ensureMetaTypesRegistered();
QByteArray extractByteArray(const QVariant &value);
NMObjectPathList extractObjectPaths(const QVariant &value);
NMStringMap extractStringMap(const QVariant &value);
NMUIntList extractUIntList(const QVariant &value);
NMVariantMapList extractVariantMapList(const QVariant &value);
MatchedConnection findConnection(const QDBusConnection &conn, const QString &service,
                                 const QString &uuidOrName, const QString &requiredType = QString());
WifiDeviceInfo findPrimaryWifiDevice(const QDBusConnection &conn, const QString &service);
QString formatMacBytes(const QByteArray &bytes);
NMSettingsMap getConnectionSettings(const QDBusConnection &conn, const QString &service,
                                    const QString &conPath, bool *ok = nullptr,
                                    bool *hadUnsupported = nullptr);
QString ipv6FromBytes(const QByteArray &bytes);
bool isApEnterprise(quint32 wpaFlags, quint32 rsnFlags);
bool isApEnterpriseOnly(quint32 wpaFlags, quint32 rsnFlags);
bool isApOweOnly(quint32 flags, quint32 wpaFlags, quint32 rsnFlags);
bool isApPskOrSae(quint32 wpaFlags, quint32 rsnFlags);
bool isApPureOwe(quint32 wpaFlags, quint32 rsnFlags);
bool isApSaeOnly(quint32 wpaFlags, quint32 rsnFlags);
bool isApWepOnly(quint32 flags, quint32 wpaFlags, quint32 rsnFlags);
NMObjectPathList listAccessPointPaths(const QDBusConnection &conn, const QString &service,
                                      const QString &wifiDevPath);
QList<ActiveConInfo> listActiveConnections(const QDBusConnection &conn, const QString &service,
                                           const QVariantMap &nmProps);
NMObjectPathList listConnectionPaths(const QDBusConnection &conn, const QString &service,
                                     bool *ok = nullptr);
NMObjectPathList listDevicePaths(const QDBusConnection &conn, const QString &service);
QVariant lookupChange(const QVariantMap &changes, const char *camel, const char *snake,
                      bool *found = nullptr);
QDBusConnection networkBus();
QDBusConnection::BusType networkBusType();
QString nmServiceName();
bool parseMetered(const QVariant &v, qint32 *outCode);
bool parseMtu(const QVariant &v, quint32 *outMtu);
Ip4Details readIp4Config(const QDBusConnection &conn, const QString &service, const QString &path);
Ip6Details readIp6Config(const QDBusConnection &conn, const QString &service, const QString &path);
QString readTrimmedFile(const QString &path);
bool settingAutoconnect(const NMSettingsMap &settings);
QStringList splitListInput(const QVariant &v);
bool canModifySystemConnections(const QDBusConnection &conn, const QString &service);
QString currentUserPermission();
void applyDefaultUserScope(QVariantMap *con, const QDBusConnection &conn, const QString &service,
                           bool forceUserScope = false);
void updateConnectionAsync(NetworkBridge *self,
                           const QDBusConnection &conn,
                           const QString &service,
                           const QString &conPath,
                           const NMSettingsMap &settings,
                           const QString &fallbackError,
                           std::function<void(bool ok, const QString &error)> onDone);

} // namespace Nm
