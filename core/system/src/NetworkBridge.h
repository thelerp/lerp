#pragma once

#include "AsyncTask.h"
#include "SystemTypes.hpp"

#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

class QTimer;

// NetworkBridge: native QtDBus client for NetworkManager.
// Connects lazily on first query or mutation so idle overhead is zero.
// LERP_NETWORK_BUS=session selects the session bus for tests;
// LERP_NM_SERVICE overrides the D-Bus service name for tests.
class NetworkBridge : public QObject
{
    Q_OBJECT

public:
    explicit NetworkBridge(QObject *parent = nullptr);
    ~NetworkBridge() override = default;

    bool available() const;
    bool canModifySystemConnections() const;
    static QString currentUserPermission();

    // NetworkManager queries
    lerp::core::WifiStateInfo wifiStateTyped();
    void refreshWifiState();
    QVariantMap wifiAdvanced();
    void refreshWifiAdvanced();
    QVariantMap wifiDetails(const QString &ssid);
    void refreshWifiDetails(const QString &ssid);
    QVector<lerp::core::WifiAccessPointInfo> wifiAccessPointsTyped();
    void refreshWifiAccessPoints();
    QVector<lerp::core::NetworkServiceInfo> servicesTyped();
    void refreshServices();
    QVariantList vpnList();
    void refreshVpnList();
    QVariantMap vpnDetails(const QString &nameOrUuid);
    void refreshVpnDetails(const QString &nameOrUuid);
    void cancelPending();

    // NetworkManager async mutations
    void setWifiEnabled(bool enabled);
    void requestWifiScan();
    void connectWifi(const QString &ssid, const QString &password = QString());
    void setWifiDeviceAutoconnect(bool autoconnect);
    void setHotspotAutoconnect(bool autoconnect);
    void activateConnection(const QString &uuidOrName, bool up);
    void deleteConnection(const QString &uuidOrName);
    void setConnectionAutoconnect(const QString &uuidOrName, bool autoconnect);
    void setConnectionPriority(const QString &uuidOrName, int priority);
    void setServiceOrder(const QStringList &conNames);
    void addService(const QString &type, const QString &name,
                                const QString &ifname = QString());
    void renewWifiLease(const QString &ssid);
    void applyWifiDetails(const QString &uuidOrName, const QVariantMap &changes);

    // Pure conversion and validation helpers exposed for unit testing.
    static QString prefixToMask(int prefix);
    static int maskToPrefix(const QString &mask, bool *ok = nullptr);
    static QString securityLabel(const QString &keyMgmt);
    static QString apSecurityLabel(quint32 flags, quint32 wpaFlags, quint32 rsnFlags);
    static QString ipv4FromNetworkOrder(quint32 addr);
    static quint32 ipv4ToNetworkOrder(const QString &addr, bool *ok = nullptr);
    static bool isValidIfname(const QString &ifname);
    static bool isValidPacUrl(const QString &url);
    static bool isValidWifiSsid(const QString &ssid);
    static bool isValidWifiPassphrase(const QString &password);
    static bool isValidSaePassphrase(const QString &password);

signals:
    void networkChanged();
    void wifiAccessPointsChanged();
    void wifiStateInfoReady(const lerp::core::WifiStateInfo &state);
    void wifiAdvancedReady(const QVariantMap &info);
    void wifiDetailsReady(const QString &ssid, const QVariantMap &info);
    void servicesInfoReady(const QVector<lerp::core::NetworkServiceInfo> &services);
    void vpnListReady(const QVariantList &vpns);
    void vpnDetailsReady(const QString &nameOrUuid, const QVariantMap &info);
    void wifiAccessPointsInfoReady(const QVector<lerp::core::WifiAccessPointInfo> &aps);
    void operationFinished(const QString &op, bool ok, const QString &error);

private slots:
    void onNmStateChanged(uint state);
    void onNmDeviceChanged(const QDBusObjectPath &path);
    void onNmConnectionChanged(const QDBusObjectPath &path);
    void onNmConnectionUpdated();
    void onNmAccessPointChanged(const QDBusObjectPath &path);
    void onNmPropertiesChanged(const QString &interface,
                               const QVariantMap &changed,
                               const QStringList &invalidated);

private:
    void ensureNmSubscribed();
    void scheduleWifiAccessPointsChanged();
    void callNmAsync(const QDBusConnection &conn,
                     const QDBusMessage &msg,
                     const QString &op,
                     const QString &fallbackError,
                     bool scheduleApRefresh = false,
                     std::function<bool(const QDBusError &err)> onError = {});

    mutable bool m_availableChecked = false;
    mutable bool m_available = false;
    bool m_nmSubscribed = false;
    QTimer *m_apDebounceTimer = nullptr;
    lerp::core::async::Runner m_async{this};
};
