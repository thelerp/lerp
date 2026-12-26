#pragma once

#include "AsyncTask.h"
#include "SystemTypes.hpp"

#include <QDBusMessage>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>

// BluetoothBridge: native QtDBus client for the BlueZ
// device metadata that Quickshell's Bluetooth service does not expose
// (adapter-independent details, modalias, trust state and battery level).
// Connects lazily on first query or mutation so idle overhead is zero.
// LERP_BLUEZ_BUS=session selects the session bus for tests; LERP_NETWORK_BUS
// and LERP_NM_BUS are accepted as compatibility aliases. LERP_BLUEZ_SERVICE
// overrides the D-Bus service name.
class BluetoothBridge : public QObject
{
    Q_OBJECT

public:
    explicit BluetoothBridge(QObject *parent = nullptr);
    ~BluetoothBridge() override = default;

    bool available() const;

    lerp::core::BluetoothDeviceInfo btDeviceInfo(const QString &mac);
    void refreshBtInfo(const QString &mac);
    void btSetTrusted(const QString &mac, bool trusted);
    void cancelPending();

signals:
    void btDeviceInfoReady(const QString &mac, const lerp::core::BluetoothDeviceInfo &info);
    void bluetoothChanged();
    void operationFinished(const QString &op, bool ok, const QString &error);

private slots:
    void onBluezPropertiesChanged(const QString &interface,
                                  const QVariantMap &changed,
                                  const QStringList &invalidated);
    void onBluezObjectManagerSignal(const QDBusMessage &message);

private:
    void ensureBluezSubscribed();

    mutable bool m_availableChecked = false;
    mutable bool m_available = false;
    bool m_bluezSubscribed = false;
    lerp::core::async::Runner m_async{this};
};
