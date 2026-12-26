#pragma once

// Shared internal D-Bus helpers for SecurityBridge and FirewallBridge.
// Internal helper; not part of the public C++ API.

#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QLoggingCategory>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <optional>

class QObject;

Q_DECLARE_LOGGING_CATEGORY(lcSecurityBridge)

namespace SecurityInternal {

inline constexpr int kBusCheckTimeoutMs = 1000;
inline constexpr int kQueryTimeoutMs = 1500;
inline constexpr int kInteractiveTimeoutMs = 120000;

inline constexpr auto kDBusService = "org.freedesktop.DBus";
inline constexpr auto kDBusPath = "/org/freedesktop/DBus";
inline constexpr auto kDBusInterface = "org.freedesktop.DBus";
inline constexpr auto kObjectManagerInterface = "org.freedesktop.DBus.ObjectManager";

inline constexpr auto kSystemdService = "org.freedesktop.systemd1";
inline constexpr auto kSystemdPath = "/org/freedesktop/systemd1";
inline constexpr auto kSystemdManagerInterface = "org.freedesktop.systemd1.Manager";
inline constexpr auto kSystemdUnitInterface = "org.freedesktop.systemd1.Unit";

QDBusConnection::BusType securitySystemBusType();
QDBusConnection securitySystemBus();

QString envPathOr(const char *envVar, QLatin1String fallback);
QStringList capturePathDirs();

std::optional<QVariant> callBlocking(const QDBusConnection &bus,
                                     const QString &service,
                                     const QString &path,
                                     const QString &interface,
                                     const QString &method,
                                     const QVariantList &args = {},
                                     int timeoutMs = kQueryTimeoutMs);

QString extractObjectPath(const QVariant &raw);
bool isSystemdUnitActive(const QDBusConnection &bus, const QString &unit);

void callInteractive(
    QObject *owner,
    const QString &service,
    const QString &path,
    const QString &interface,
    const QString &method,
    const QVariantList &args,
    const QString &op,
    const QString &fallbackError,
    const std::function<void(const QDBusMessage &reply)> &onSuccess,
    const std::function<void(const QDBusError &err, const QString &formatted)> &onError);

// Without an explicit callback, success or failure is reported through the bridge's
// operationFinished signal.
template <typename Bridge>
void sendInteractiveSystemCall(
    Bridge *bridge,
    const QString &service,
    const QString &path,
    const QString &interface,
    const QString &method,
    const QVariantList &args,
    const QString &op,
    const QString &fallbackError,
    const std::function<void(const QDBusMessage &reply)> &onSuccess,
    const std::function<void(const QDBusError &err, const QString &formatted)> &onError = {})
{
    callInteractive(
        bridge, service, path, interface, method, args, op, fallbackError,
        [bridge, op, onSuccess](const QDBusMessage &reply) {
            if (onSuccess)
                onSuccess(reply);
            else
                emit bridge->operationFinished(op, true, QString());
        },
        [bridge, op, onError](const QDBusError &err, const QString &formatted) {
            if (onError)
                onError(err, formatted);
            else
                emit bridge->operationFinished(op, false, formatted);
        });
}

// Defined by FirewallBridge.cpp so the privacy summary can include the
// firewall backend/active state without a second implementation.
// When includeDetails is false, only backend/active detection is performed.
QVariantMap queryFirewallStatus(const QDBusConnection &bus,
                                const QString &etcRoot,
                                const QStringList &pathDirs,
                                bool includeDetails = true);

} // namespace SecurityInternal
