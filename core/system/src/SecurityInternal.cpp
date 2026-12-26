#include "SecurityInternal.h"

#include "DBusHelpers.h"

#include <QDBusObjectPath>
#include <QDir>
#include <QLoggingCategory>

Q_LOGGING_CATEGORY(lcSecurityBridge, "lerp.system.security", QtInfoMsg)

namespace SecurityInternal {

QDBusConnection::BusType securitySystemBusType()
{
    if (qEnvironmentVariable("LERP_SECURITY_BUS") == QLatin1String("session"))
        return QDBusConnection::SessionBus;
    return QDBusConnection::SystemBus;
}

QDBusConnection securitySystemBus()
{
    if (securitySystemBusType() == QDBusConnection::SessionBus)
        return QDBusConnection::sessionBus();
    return QDBusConnection::systemBus();
}

QString envPathOr(const char *envVar, QLatin1String fallback)
{
    const QString override = qEnvironmentVariable(envVar);
    return override.isEmpty() ? QString(fallback) : override;
}

QStringList capturePathDirs()
{
    return qEnvironmentVariable("PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts);
}

std::optional<QVariant> callBlocking(const QDBusConnection &bus,
                                     const QString &service,
                                     const QString &path,
                                     const QString &interface,
                                     const QString &method,
                                     const QVariantList &args,
                                     int timeoutMs)
{
    if (!bus.isConnected())
        return std::nullopt;
    QDBusMessage msg = QDBusMessage::createMethodCall(service, path, interface, method);
    if (!args.isEmpty())
        msg.setArguments(args);
    const QDBusMessage reply = bus.call(msg, QDBus::Block, timeoutMs);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return std::nullopt;
    return reply.arguments().constFirst();
}

QString extractObjectPath(const QVariant &raw)
{
    const QVariant unwrapped = lerp::core::dbus::unwrapVariant(raw);
    QString path;
    if (unwrapped.userType() == qMetaTypeId<QDBusObjectPath>())
        path = unwrapped.value<QDBusObjectPath>().path();
    else if (unwrapped.typeId() == QMetaType::QString)
        path = unwrapped.toString();
    if (path.isEmpty() || path == QLatin1String("/"))
        return {};
    return path;
}

bool isSystemdUnitActive(const QDBusConnection &bus, const QString &unit)
{
    const auto loaded = callBlocking(
        bus, QString::fromLatin1(kSystemdService), QString::fromLatin1(kSystemdPath),
        QString::fromLatin1(kSystemdManagerInterface), QStringLiteral("LoadUnit"), {unit});
    if (!loaded)
        return false;

    const QString unitPath = extractObjectPath(*loaded);
    if (unitPath.isEmpty())
        return false;

    const auto stateProp = lerp::core::dbus::getProperty(
        bus, QString::fromLatin1(kSystemdService), unitPath,
        QString::fromLatin1(kSystemdUnitInterface), QStringLiteral("ActiveState"),
        kQueryTimeoutMs);
    if (!stateProp)
        return false;
    const QString state = stateProp->toString();
    return state == QLatin1String("active") || state == QLatin1String("reloading");
}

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
    const std::function<void(const QDBusError &err, const QString &formatted)> &onError)
{
    lerp::core::dbus::callAsyncInteractive(
        owner, securitySystemBus(), service, path, interface, method, args,
        [onSuccess](const QDBusMessage &reply) {
            if (onSuccess)
                onSuccess(reply);
        },
        [op, fallbackError, onError](const QDBusError &dbusErr) {
            const QString formatted = lerp::core::dbus::formatError(dbusErr, fallbackError);
            qCInfo(lcSecurityBridge) << op << "failed:" << formatted;
            if (onError)
                onError(dbusErr, formatted);
        },
        kInteractiveTimeoutMs);
}

} // namespace SecurityInternal
