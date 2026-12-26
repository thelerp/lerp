#pragma once

#include "AsyncTask.h"
#include "SystemTypes.hpp"

#include <QDBusObjectPath>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>

// PowerBridge: native sysfs battery inspection, UPower charge history
// and EnableChargeThreshold via QtDBus (with validated pkexec tee fallback), and
// power-profiles-daemon query/control (UPower.PowerProfiles with
// net.hadess.PowerProfiles fallback).
// Environment overrides for testing:
//   LERP_POWER_SUPPLY_ROOT - override /sys/class/power_supply
//   LERP_POWER_BUS=session - use session bus instead of system bus
class PowerBridge : public QObject
{
    Q_OBJECT

public:
    explicit PowerBridge(QObject *parent = nullptr);
    ~PowerBridge() override = default;

    void subscribe();
    lerp::core::BatteryInfo batteryState();
    void refreshBattery();
    lerp::core::PowerProfileInfo powerProfileInfo();
    void refreshPowerProfile();
    void setPowerProfile(const QString &profile);
    void setChargeThreshold(int limitPercent);
    void cancelPending();

    // Pure parsing and validation helpers exposed for unit testing.
    static QVariantMap parseSysfsBattery(
        const QString &rootDir = QStringLiteral("/sys/class/power_supply"));
    static bool isValidPowerProfile(const QString &profile);
    static bool isValidChargeLimitPath(const QString &path);

signals:
    void batteryChanged();
    void batteryStateReady(const lerp::core::BatteryInfo &info);
    void powerProfileChanged();
    void powerProfileInfoReady(const lerp::core::PowerProfileInfo &info);
    void operationFinished(const QString &op, bool ok, const QString &error);

private slots:
    void onPowerProfilePropertiesChanged(const QString &interfaceName,
                                         const QVariantMap &changed,
                                         const QStringList &invalidated);
    void onUPowerDeviceEvent(const QDBusObjectPath &devicePath);
    void onUPowerPropertiesChanged(const QString &interfaceName,
                                   const QVariantMap &changed,
                                   const QStringList &invalidated);

private:
    void ensureSubscribed();
    void sendSetPowerProfile(const QString &profile, bool useFallback);
    void runPkexecChargeThreshold(const QString &limitPath, int limitPercent, const QString &op);

    lerp::core::async::Runner m_async{this};
    QString m_subscribedBusName;
    bool m_upowerSubscribed = false;
};
