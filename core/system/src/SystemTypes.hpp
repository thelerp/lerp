#pragma once

#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

namespace lerp::core {

struct AudioAlertSoundInfo
{
    QString label;
    QString path;

    bool operator==(const AudioAlertSoundInfo &) const = default;

    static AudioAlertSoundInfo fromVariantMap(const QVariantMap &map)
    {
        AudioAlertSoundInfo info;
        info.label = map.value(QStringLiteral("label")).toString();
        info.path = map.value(QStringLiteral("path")).toString();
        return info;
    }

    static QVector<AudioAlertSoundInfo> fromVariantList(const QVariantList &list)
    {
        QVector<AudioAlertSoundInfo> out;
        out.reserve(list.size());
        for (const QVariant &item : list)
            out.append(fromVariantMap(item.toMap()));
        return out;
    }
};

struct AudioNodeInfo
{
    QString name;
    QString description;
    QString displayName;
    QString icon;
    bool isDefault = false;
    bool muted = false;
    double volume = 0.0;
    bool isSource = false;

    bool operator==(const AudioNodeInfo &) const = default;

    static AudioNodeInfo fromVariantMap(const QVariantMap &map)
    {
        AudioNodeInfo info;
        info.name = map.value(QStringLiteral("name")).toString();
        info.description = map.value(QStringLiteral("description")).toString();
        info.displayName = map.value(QStringLiteral("displayName")).toString();
        info.icon = map.value(QStringLiteral("icon")).toString();
        info.isDefault = map.value(QStringLiteral("isDefault")).toBool();
        info.muted = map.value(QStringLiteral("muted")).toBool();
        info.volume = map.value(QStringLiteral("volume")).toDouble();
        info.isSource = map.value(QStringLiteral("isSource")).toBool();
        return info;
    }

    static QVector<AudioNodeInfo> fromVariantList(const QVariantList &list)
    {
        QVector<AudioNodeInfo> out;
        out.reserve(list.size());
        for (const QVariant &item : list)
            out.append(fromVariantMap(item.toMap()));
        return out;
    }
};

struct AudioStreamInfo
{
    quint32 index = 0;
    QString name;
    QString appName;
    QString iconName;
    double volume = 0.0;
    bool muted = false;
    bool isInput = false;

    bool operator==(const AudioStreamInfo &) const = default;

    static AudioStreamInfo fromVariantMap(const QVariantMap &map)
    {
        AudioStreamInfo info;
        info.index = map.value(QStringLiteral("index")).toUInt();
        info.name = map.value(QStringLiteral("name")).toString();
        info.appName = map.value(QStringLiteral("appName")).toString();
        info.iconName = map.value(QStringLiteral("iconName")).toString();
        info.volume = map.value(QStringLiteral("volume")).toDouble();
        info.muted = map.value(QStringLiteral("muted")).toBool();
        info.isInput = map.value(QStringLiteral("isInput")).toBool();
        return info;
    }

    static QVector<AudioStreamInfo> fromVariantList(const QVariantList &list)
    {
        QVector<AudioStreamInfo> out;
        out.reserve(list.size());
        for (const QVariant &item : list)
            out.append(fromVariantMap(item.toMap()));
        return out;
    }
};

struct AudioStateInfo
{
    bool available = false;
    QString player;
    QString sinkName;
    QString sinkDescription;
    double volume = 0.0;
    bool muted = false;
    double balance = 0.0;
    double leftVolume = 0.0;
    double rightVolume = 0.0;
    QString sourceName;
    QString sourceDescription;
    double sourceVolume = 0.0;
    bool sourceMuted = false;
    QVector<AudioNodeInfo> outputs;
    QVector<AudioNodeInfo> inputs;
    QVector<AudioAlertSoundInfo> sounds;

    bool operator==(const AudioStateInfo &) const = default;

    static AudioStateInfo fromVariantMap(const QVariantMap &map)
    {
        AudioStateInfo info;
        info.available = map.contains(QStringLiteral("pulseAvailable"))
            ? map.value(QStringLiteral("pulseAvailable")).toBool()
            : map.value(QStringLiteral("available")).toBool();
        info.player = map.value(QStringLiteral("player")).toString();
        info.sinkName = map.value(QStringLiteral("sinkName")).toString();
        info.sinkDescription = map.value(QStringLiteral("sinkDescription")).toString();
        info.volume = map.value(QStringLiteral("volume")).toDouble();
        info.muted = map.value(QStringLiteral("muted")).toBool();
        info.balance = map.value(QStringLiteral("balance")).toDouble();
        info.leftVolume = map.value(QStringLiteral("leftVolume")).toDouble();
        info.rightVolume = map.value(QStringLiteral("rightVolume")).toDouble();
        info.sourceName = map.value(QStringLiteral("sourceName")).toString();
        info.sourceDescription = map.value(QStringLiteral("sourceDescription")).toString();
        info.sourceVolume = map.value(QStringLiteral("sourceVolume")).toDouble();
        info.sourceMuted = map.value(QStringLiteral("sourceMuted")).toBool();
        info.outputs = AudioNodeInfo::fromVariantList(map.value(QStringLiteral("outputs")).toList());
        info.inputs = AudioNodeInfo::fromVariantList(map.value(QStringLiteral("inputs")).toList());
        info.sounds = AudioAlertSoundInfo::fromVariantList(map.value(QStringLiteral("sounds")).toList());
        return info;
    }
};

struct WifiStateInfo
{
    bool available = false;
    bool enabled = false;
    bool hardwareEnabled = false;
    QString device;
    QString devicePath;
    QString mac;
    QString permMac;
    bool autoconnect = true;
    bool active = false;
    QString ssid;
    QString activeConnection;
    QString activeUuid;
    int state = 0;
    int bitrate = 0;
    int signal = 0;

    bool operator==(const WifiStateInfo &) const = default;

    static WifiStateInfo fromVariantMap(const QVariantMap &map)
    {
        WifiStateInfo info;
        info.available = map.value(QStringLiteral("available")).toBool();
        info.enabled = map.value(QStringLiteral("enabled")).toBool();
        info.hardwareEnabled = map.value(QStringLiteral("hardwareEnabled")).toBool();
        info.device = map.value(QStringLiteral("device")).toString();
        info.devicePath = map.value(QStringLiteral("devicePath")).toString();
        info.mac = map.value(QStringLiteral("mac")).toString();
        info.permMac = map.value(QStringLiteral("permMac")).toString();
        info.autoconnect = map.value(QStringLiteral("autoconnect"), true).toBool();
        info.active = map.value(QStringLiteral("active")).toBool();
        info.ssid = map.value(QStringLiteral("ssid")).toString();
        info.activeConnection = map.value(QStringLiteral("activeConnection")).toString();
        info.activeUuid = map.value(QStringLiteral("activeUuid")).toString();
        info.state = map.value(QStringLiteral("state")).toInt();
        info.bitrate = map.value(QStringLiteral("bitrate")).toInt();
        info.signal = map.value(QStringLiteral("signal")).toInt();
        return info;
    }
};

struct WifiAccessPointInfo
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

    bool operator==(const WifiAccessPointInfo &) const = default;

    static WifiAccessPointInfo fromVariantMap(const QVariantMap &map)
    {
        WifiAccessPointInfo info;
        info.ssid = map.value(QStringLiteral("ssid")).toString();
        info.signal = map.value(QStringLiteral("signal")).toInt();
        info.security = map.value(QStringLiteral("security")).toString();
        info.secure = map.value(QStringLiteral("secure")).toBool();
        info.owe = map.value(QStringLiteral("owe")).toBool();
        info.active = map.value(QStringLiteral("active")).toBool();
        info.known = map.value(QStringLiteral("known")).toBool();
        info.bssid = map.value(QStringLiteral("bssid")).toString();
        info.frequency = map.value(QStringLiteral("frequency")).toInt();
        info.apPath = map.value(QStringLiteral("apPath")).toString();
        return info;
    }

    static QVector<WifiAccessPointInfo> fromVariantList(const QVariantList &list)
    {
        QVector<WifiAccessPointInfo> out;
        out.reserve(list.size());
        for (const QVariant &item : list)
            out.append(fromVariantMap(item.toMap()));
        return out;
    }
};

struct NetworkServiceInfo
{
    QString name;
    QString con;
    QString uuid;
    QString type;
    QString device;
    QString state;
    bool active = false;
    QString ip;
    QString mac;
    qint64 metric = -1;
    int priority = 0;
    bool autoconnect = true;
    bool isVirtual = false;

    bool operator==(const NetworkServiceInfo &) const = default;

    static NetworkServiceInfo fromVariantMap(const QVariantMap &map)
    {
        NetworkServiceInfo info;
        info.name = map.value(QStringLiteral("name")).toString();
        info.con = map.value(QStringLiteral("con")).toString();
        info.uuid = map.value(QStringLiteral("uuid")).toString();
        info.type = map.value(QStringLiteral("type")).toString();
        info.device = map.value(QStringLiteral("device")).toString();
        info.state = map.value(QStringLiteral("state")).toString();
        info.active = map.value(QStringLiteral("active")).toBool();
        info.ip = map.value(QStringLiteral("ip")).toString();
        info.mac = map.value(QStringLiteral("mac")).toString();
        info.metric = map.value(QStringLiteral("metric"), -1).toLongLong();
        info.priority = map.value(QStringLiteral("priority")).toInt();
        info.autoconnect = map.value(QStringLiteral("autoconnect"), true).toBool();
        info.isVirtual = map.value(QStringLiteral("virtual")).toBool();
        return info;
    }

    static QVector<NetworkServiceInfo> fromVariantList(const QVariantList &list)
    {
        QVector<NetworkServiceInfo> out;
        out.reserve(list.size());
        for (const QVariant &item : list)
            out.append(fromVariantMap(item.toMap()));
        return out;
    }
};

struct BluetoothDeviceInfo
{
    bool available = false;
    bool found = false;
    QString mac;
    QString name;
    QString alias;
    bool paired = false;
    bool trusted = false;
    bool connected = false;
    bool blocked = false;
    QString icon;
    QString modalias;
    int battery = -1;
    int rssi = 0;
    bool hasRssi = false;
    QString path;

    bool operator==(const BluetoothDeviceInfo &) const = default;

    static BluetoothDeviceInfo fromVariantMap(const QVariantMap &map)
    {
        BluetoothDeviceInfo info;
        info.available = map.value(QStringLiteral("available")).toBool();
        info.found = map.value(QStringLiteral("found")).toBool();
        info.mac = map.value(QStringLiteral("mac")).toString();
        info.name = map.value(QStringLiteral("name")).toString();
        info.alias = map.value(QStringLiteral("alias")).toString();
        info.paired = map.value(QStringLiteral("paired")).toBool();
        info.trusted = map.value(QStringLiteral("trusted")).toBool();
        info.connected = map.value(QStringLiteral("connected")).toBool();
        info.blocked = map.value(QStringLiteral("blocked")).toBool();
        info.icon = map.value(QStringLiteral("icon")).toString();
        info.modalias = map.value(QStringLiteral("modalias")).toString();
        info.battery = map.value(QStringLiteral("battery"), -1).toInt();
        info.rssi = map.value(QStringLiteral("rssi")).toInt();
        info.hasRssi = map.value(QStringLiteral("hasRssi")).toBool();
        info.path = map.value(QStringLiteral("path")).toString();
        return info;
    }
};

struct BatteryHistoryEntry
{
    quint32 ts = 0;
    double pct = 0.0;
    quint32 state = 0;

    bool operator==(const BatteryHistoryEntry &) const = default;

    static BatteryHistoryEntry fromVariantMap(const QVariantMap &map)
    {
        BatteryHistoryEntry entry;
        entry.ts = map.value(QStringLiteral("ts")).toUInt();
        entry.pct = map.value(QStringLiteral("pct")).toDouble();
        entry.state = map.value(QStringLiteral("state")).toUInt();
        return entry;
    }

    static QVector<BatteryHistoryEntry> fromVariantList(const QVariantList &list)
    {
        QVector<BatteryHistoryEntry> out;
        out.reserve(list.size());
        for (const QVariant &item : list)
            out.append(fromVariantMap(item.toMap()));
        return out;
    }
};

struct BatteryInfo
{
    bool present = false;
    bool ac = false;
    QString name;
    QString device;
    int percent = 0;
    QString status;
    QString technology;
    QString cycles;
    int health = -1;
    int limit = -1;
    QString limitPath;
    bool chargeThresholdSupported = false;
    bool chargeThresholdEnabled = false;
    int chargeStartThreshold = -1;
    int chargeEndThreshold = -1;
    QVector<BatteryHistoryEntry> history;

    bool operator==(const BatteryInfo &) const = default;

    static BatteryInfo fromVariantMap(const QVariantMap &map)
    {
        BatteryInfo info;
        info.present = map.value(QStringLiteral("present")).toBool();
        info.ac = map.value(QStringLiteral("ac")).toBool();
        info.name = map.value(QStringLiteral("name")).toString();
        info.device = map.value(QStringLiteral("device")).toString();
        info.percent = map.value(QStringLiteral("percent")).toInt();
        info.status = map.value(QStringLiteral("status")).toString();
        info.technology = map.value(QStringLiteral("technology")).toString();
        info.cycles = map.value(QStringLiteral("cycles")).toString();
        info.health = map.value(QStringLiteral("health"), -1).toInt();
        info.limit = map.value(QStringLiteral("limit"), -1).toInt();
        info.limitPath = map.value(QStringLiteral("limitPath")).toString();
        info.chargeThresholdSupported = map.value(QStringLiteral("chargeThresholdSupported")).toBool();
        info.chargeThresholdEnabled = map.value(QStringLiteral("chargeThresholdEnabled")).toBool();
        info.chargeStartThreshold = map.value(QStringLiteral("chargeStartThreshold"), -1).toInt();
        info.chargeEndThreshold = map.value(QStringLiteral("chargeEndThreshold"), -1).toInt();
        info.history = BatteryHistoryEntry::fromVariantList(map.value(QStringLiteral("history")).toList());
        return info;
    }
};

struct PowerProfileInfo
{
    bool available = false;
    QString activeProfile;
    QStringList profiles;
    QString error;

    bool operator==(const PowerProfileInfo &) const = default;

    static PowerProfileInfo fromVariantMap(const QVariantMap &map)
    {
        PowerProfileInfo info;
        info.available = map.value(QStringLiteral("available")).toBool();
        info.activeProfile = map.value(QStringLiteral("activeProfile")).toString();
        info.profiles = map.value(QStringLiteral("profiles")).toStringList();
        info.error = map.value(QStringLiteral("error")).toString();
        return info;
    }
};

} // namespace lerp::core

Q_DECLARE_METATYPE(lerp::core::AudioAlertSoundInfo)
Q_DECLARE_METATYPE(lerp::core::AudioNodeInfo)
Q_DECLARE_METATYPE(lerp::core::AudioStreamInfo)
Q_DECLARE_METATYPE(QVector<lerp::core::AudioStreamInfo>)
Q_DECLARE_METATYPE(lerp::core::AudioStateInfo)
Q_DECLARE_METATYPE(lerp::core::WifiStateInfo)
Q_DECLARE_METATYPE(lerp::core::WifiAccessPointInfo)
Q_DECLARE_METATYPE(QVector<lerp::core::WifiAccessPointInfo>)
Q_DECLARE_METATYPE(lerp::core::NetworkServiceInfo)
Q_DECLARE_METATYPE(QVector<lerp::core::NetworkServiceInfo>)
Q_DECLARE_METATYPE(lerp::core::BluetoothDeviceInfo)
Q_DECLARE_METATYPE(lerp::core::BatteryHistoryEntry)
Q_DECLARE_METATYPE(lerp::core::BatteryInfo)
Q_DECLARE_METATYPE(lerp::core::PowerProfileInfo)
