#include "BluetoothBridge.h"

#include "DBusHelpers.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDBusVariant>
#include <QVariant>

#include <mutex>

using BluezManagedObjects = QMap<QDBusObjectPath, QMap<QString, QVariantMap>>;
Q_DECLARE_METATYPE(BluezManagedObjects)

namespace {

constexpr int kQueryTimeoutMs = 1500;
constexpr int kMutateTimeoutMs = 5000;

constexpr auto kDBusService = "org.freedesktop.DBus";
constexpr auto kDBusPath = "/org/freedesktop/DBus";
constexpr auto kDBusInterface = "org.freedesktop.DBus";
constexpr auto kPropsInterface = "org.freedesktop.DBus.Properties";
constexpr auto kObjectManagerInterface = "org.freedesktop.DBus.ObjectManager";

constexpr auto kBluezService = "org.bluez";
constexpr auto kBluezDeviceInterface = "org.bluez.Device1";
constexpr auto kBluezBatteryInterface = "org.bluez.Battery1";

QDBusConnection::BusType bluezBusType()
{
    if (qEnvironmentVariable("LERP_BLUEZ_BUS") == QLatin1String("session")
        || qEnvironmentVariable("LERP_NETWORK_BUS") == QLatin1String("session")
        || qEnvironmentVariable("LERP_NM_BUS") == QLatin1String("session")) {
        return QDBusConnection::SessionBus;
    }
    return QDBusConnection::SystemBus;
}

QDBusConnection bluezBus()
{
    return bluezBusType() == QDBusConnection::SessionBus
        ? QDBusConnection::sessionBus()
        : QDBusConnection::systemBus();
}

QString bluezServiceName()
{
    const QString override = qEnvironmentVariable("LERP_BLUEZ_SERVICE").trimmed();
    return override.isEmpty() ? QString::fromLatin1(kBluezService) : override;
}

void ensureMetaTypesRegistered()
{
    static std::once_flag once;
    std::call_once(once, []() {
        qDBusRegisterMetaType<BluezManagedObjects>();
    });
}

QVariantMap queryBtInfoOnBus(const QDBusConnection &conn, const QString &service,
                             const QString &wantedMac)
{
    ensureMetaTypesRegistered();

    if (!conn.isConnected()) {
        return {
            {QStringLiteral("available"), false},
            {QStringLiteral("found"), false},
        };
    }

    QDBusMessage msg = QDBusMessage::createMethodCall(
        service, QStringLiteral("/"), QString::fromLatin1(kObjectManagerInterface),
        QStringLiteral("GetManagedObjects"));
    const QDBusMessage reply = conn.call(msg, QDBus::Block, kQueryTimeoutMs);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        return {
            {QStringLiteral("available"), false},
            {QStringLiteral("found"), false},
        };
    }

    BluezManagedObjects objects;
    const QVariant unwrapped = LerpDBus::unwrapVariant(reply.arguments().at(0));
    if (unwrapped.userType() == qMetaTypeId<BluezManagedObjects>()) {
        objects = unwrapped.value<BluezManagedObjects>();
    } else if (unwrapped.canConvert<QDBusArgument>()) {
        const QDBusArgument arg = unwrapped.value<QDBusArgument>();
        arg >> objects;
    }

    for (auto it = objects.cbegin(); it != objects.cend(); ++it) {
        const QMap<QString, QVariantMap> &ifaces = it.value();
        if (!ifaces.contains(QString::fromLatin1(kBluezDeviceInterface)))
            continue;
        const QVariantMap dev =
            LerpDBus::unpackVariantMap(ifaces.value(QString::fromLatin1(kBluezDeviceInterface)));
        const QString addr = dev.value(QStringLiteral("Address")).toString().toUpper();
        if (addr != wantedMac)
            continue;

        int battery = -1;
        if (ifaces.contains(QString::fromLatin1(kBluezBatteryInterface))) {
            const QVariantMap bat =
                LerpDBus::unpackVariantMap(ifaces.value(QString::fromLatin1(kBluezBatteryInterface)));
            if (bat.contains(QStringLiteral("Percentage")))
                battery = bat.value(QStringLiteral("Percentage")).toInt();
        }
        const bool hasRssi = dev.contains(QStringLiteral("RSSI"));
        const int rssi = hasRssi ? dev.value(QStringLiteral("RSSI")).toInt() : 0;

        return {
            {QStringLiteral("available"), true},
            {QStringLiteral("found"), true},
            {QStringLiteral("mac"), dev.value(QStringLiteral("Address")).toString()},
            {QStringLiteral("name"), dev.value(QStringLiteral("Name")).toString()},
            {QStringLiteral("alias"), dev.value(QStringLiteral("Alias")).toString()},
            {QStringLiteral("paired"), dev.value(QStringLiteral("Paired")).toBool()},
            {QStringLiteral("trusted"), dev.value(QStringLiteral("Trusted")).toBool()},
            {QStringLiteral("connected"), dev.value(QStringLiteral("Connected")).toBool()},
            {QStringLiteral("blocked"), dev.value(QStringLiteral("Blocked")).toBool()},
            {QStringLiteral("icon"), dev.value(QStringLiteral("Icon")).toString()},
            {QStringLiteral("modalias"), dev.value(QStringLiteral("Modalias")).toString()},
            {QStringLiteral("battery"), battery},
            {QStringLiteral("rssi"), rssi},
            {QStringLiteral("hasRssi"), hasRssi},
            {QStringLiteral("path"), it.key().path()},
        };
    }

    return {
        {QStringLiteral("available"), true},
        {QStringLiteral("found"), false},
    };
}

} // namespace

BluetoothBridge::BluetoothBridge(QObject *parent)
    : QObject(parent)
{
}

bool BluetoothBridge::available() const
{
    if (!m_availableChecked) {
        m_availableChecked = true;
        const QDBusConnection conn = bluezBus();
        if (conn.isConnected()) {
            QDBusMessage msg = QDBusMessage::createMethodCall(
                QString::fromLatin1(kDBusService), QString::fromLatin1(kDBusPath),
                QString::fromLatin1(kDBusInterface), QStringLiteral("NameHasOwner"));
            msg << bluezServiceName();
            const QDBusMessage reply = conn.call(msg, QDBus::Block, 1000);
            if (reply.type() == QDBusMessage::ReplyMessage)
                m_available = reply.arguments().value(0).toBool();
        }
    }
    return m_available;
}

void BluetoothBridge::ensureBluezSubscribed()
{
    ensureMetaTypesRegistered();
    if (m_bluezSubscribed)
        return;

    QDBusConnection conn = bluezBus();
    if (!conn.isConnected())
        return;

    const QString service = bluezServiceName();
    conn.connect(service, QString(), QString::fromLatin1(kPropsInterface),
                 QStringLiteral("PropertiesChanged"),
                 this, SLOT(onBluezPropertiesChanged(QString, QVariantMap, QStringList)));
    conn.connect(service, QStringLiteral("/"), QString::fromLatin1(kObjectManagerInterface),
                 QStringLiteral("InterfacesAdded"),
                 this, SLOT(onBluezObjectManagerSignal(QDBusMessage)));
    conn.connect(service, QStringLiteral("/"), QString::fromLatin1(kObjectManagerInterface),
                 QStringLiteral("InterfacesRemoved"),
                 this, SLOT(onBluezObjectManagerSignal(QDBusMessage)));
    m_bluezSubscribed = true;
}

void BluetoothBridge::onBluezPropertiesChanged(const QString &interface,
                                               const QVariantMap &changed,
                                               const QStringList &invalidated)
{
    if (interface != QLatin1String(kBluezDeviceInterface)
        && interface != QLatin1String(kBluezBatteryInterface)) {
        return;
    }
    if (changed.size() == 1 && changed.contains(QStringLiteral("RSSI")) && invalidated.isEmpty())
        return;
    if (!changed.isEmpty() || !invalidated.isEmpty())
        emit bluetoothChanged();
}

void BluetoothBridge::onBluezObjectManagerSignal(const QDBusMessage &)
{
    emit bluetoothChanged();
}

QVariantMap BluetoothBridge::btInfo(const QString &mac)
{
    const QString wanted = mac.trimmed().toUpper();
    if (!LerpDBus::isValidMac(wanted)) {
        return {
            {QStringLiteral("available"), false},
            {QStringLiteral("found"), false},
        };
    }

    ensureBluezSubscribed();
    return queryBtInfoOnBus(bluezBus(), bluezServiceName(), wanted);
}

void BluetoothBridge::refreshBtInfo(const QString &mac)
{
    const QString wanted = mac.trimmed().toUpper();
    const bool validMac = LerpDBus::isValidMac(wanted);
    if (validMac)
        ensureBluezSubscribed();
    const QDBusConnection::BusType busType = bluezBusType();
    const QString service = bluezServiceName();
    m_async.run(
        QStringLiteral("btInfo"),
        [busType, service, wanted, validMac]() -> QVariantMap {
            if (!validMac) {
                return {
                    {QStringLiteral("available"), false},
                    {QStringLiteral("found"), false},
                };
            }
            LerpDBus::ScopedConnection scoped(busType, "lerp-bluez-info");
            return queryBtInfoOnBus(scoped.connection(), service, wanted);
        },
        [this, mac](QVariantMap info) {
            emit btInfoReady(mac, info);
        });
}

void BluetoothBridge::btSetTrusted(const QString &mac, bool trusted)
{
    const QString op = QStringLiteral("btSetTrusted");
    const QString wanted = mac.trimmed().toUpper();
    if (!LerpDBus::isValidMac(wanted)) {
        emit operationFinished(op, false, QStringLiteral("Invalid Bluetooth MAC address."));
        return;
    }
    ensureBluezSubscribed();
    const QDBusConnection conn = bluezBus();
    if (!conn.isConnected()) {
        emit operationFinished(op, false, QStringLiteral("D-Bus is not connected."));
        return;
    }

    const QVariantMap info = btInfo(wanted);
    if (!info.value(QStringLiteral("available")).toBool()) {
        emit operationFinished(op, false, QStringLiteral("BlueZ service is not available."));
        return;
    }
    const QString devPath = info.value(QStringLiteral("path")).toString();
    if (!info.value(QStringLiteral("found")).toBool() || !LerpDBus::isValidObjectPath(devPath)) {
        emit operationFinished(op, false,
                               QStringLiteral("Bluetooth device not found: %1").arg(mac));
        return;
    }

    QDBusMessage msg = QDBusMessage::createMethodCall(
        bluezServiceName(), devPath, QString::fromLatin1(kPropsInterface), QStringLiteral("Set"));
    msg << QString::fromLatin1(kBluezDeviceInterface) << QStringLiteral("Trusted")
        << QVariant::fromValue(QDBusVariant(trusted));

    auto *watcher = new QDBusPendingCallWatcher(conn.asyncCall(msg, kMutateTimeoutMs), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, op](QDBusPendingCallWatcher *w) {
                w->deleteLater();
                const QDBusMessage reply = w->reply();
                if (reply.type() == QDBusMessage::ReplyMessage) {
                    emit operationFinished(op, true, QString());
                    emit bluetoothChanged();
                } else {
                    emit operationFinished(
                        op, false,
                        LerpDBus::formatError(QDBusError(reply),
                                              QStringLiteral("Could not update device trust state.")));
                }
            });
}

void BluetoothBridge::cancelPending()
{
    m_async.cancelAll();
}
