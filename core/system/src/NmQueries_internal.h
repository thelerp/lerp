#pragma once

#include "NmDBus_internal.h"
#include "SystemTypes.hpp"

namespace Nm {
QStringList configuredIpv4Addresses(const QVariantMap &ipv4);
QStringList configuredIpv4Dns(const QVariantMap &ipv4);
QStringList configuredIpv6Addresses(const QVariantMap &ipv6);
QStringList configuredIpv6Dns(const QVariantMap &ipv6);
lerp::core::WifiStateInfo queryWifiStateOnBus(const QDBusConnection &conn, const QString &service);
QVector<lerp::core::WifiAccessPointInfo> queryWifiAccessPointsOnBus(const QDBusConnection &conn,
                                                                    const QString &service);
QVector<lerp::core::NetworkServiceInfo> queryServicesOnBus(const QDBusConnection &conn,
                                                           const QString &service);
QVariantList queryVpnListOnBus(const QDBusConnection &conn, const QString &service);
QVariantMap queryWifiAdvancedOnBus(const QDBusConnection &conn, const QString &service);
QVariantMap queryWifiDetailsOnBus(const QDBusConnection &conn, const QString &service,
                                  const QString &ssidQuery);
QVariantMap queryVpnDetailsOnBus(const QDBusConnection &conn, const QString &service,
                                 const QString &nameOrUuid);

} // namespace Nm
