#pragma once

#include "AsyncTask.h"

#include <QDBusError>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <functional>

class QTimer;

// LerpSettingsBackend.FirewallBridge: firewalld/ufw/nftables status and
// control, including firewalld D-Bus reload signals and systemd job tracking.
// LERP_SECURITY_BUS=session switches to the session bus for tests;
// LERP_FIREWALLD_SERVICE and LERP_POLKIT_SERVICE override service names for tests.
class FirewallBridge : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit FirewallBridge(QObject *parent = nullptr);
    ~FirewallBridge() override;

    Q_INVOKABLE void subscribe();
    Q_INVOKABLE QVariantMap firewallStatus() const;
    Q_INVOKABLE void refreshFirewall();
    Q_INVOKABLE void setFirewallEnabled(const QString &backend, bool enabled);
    Q_INVOKABLE void setFirewallOptions(const QString &backend,
                                        bool blockAll,
                                        bool stealth,
                                        bool logging);
    Q_INVOKABLE void cancelPending();

    // Pure parsing helpers exposed for unit tests and the privacy summary.
    static QVariantMap parseUfwConf(const QString &content);
    static bool parseDefaultUfw(const QString &content);
    static bool parseUfwBeforeRules(const QString &content);

signals:
    void firewallChanged();
    void firewallReady(const QVariantMap &info);
    void operationFinished(const QString &op, bool ok, const QString &error);

private slots:
    void onFirewallDReloaded(const QDBusMessage &msg);
    void onFirewallDDefaultZoneChanged(const QDBusMessage &msg);
    void onSystemdJobRemoved(uint id,
                             const QDBusObjectPath &job,
                             const QString &unit,
                             const QString &result);

private:
    struct PendingFirewallJob
    {
        QString op;
        QTimer *timeout = nullptr;
    };

    struct CompletedFirewallJob
    {
        QString jobPath;
        QString result;
    };

    void ensureEventsSubscribed();
    void ensureSystemdJobSubscribed();
    void finishFirewallJob(const QString &op, const QString &result);

    void runPkexec(const QStringList &args, const QString &op, const QString &fallbackError);

    LerpAsync::Runner m_async{this};
    bool m_eventsSubscribed = false;
    bool m_systemdJobSubscribed = false;
    QHash<QString, PendingFirewallJob> m_pendingFirewallJobs;
    QList<CompletedFirewallJob> m_recentCompletedJobs;
};
