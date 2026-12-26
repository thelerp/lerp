#pragma once

#include "ConfigStore.h"
#include "HyprSocketBridge.h"

#include <QDBusAbstractAdaptor>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusServer>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QString>
#include <QTimer>
#include <QVariantMap>

namespace SettingsCore {

class SettingsDaemon;

// 100% READ-ONLY D-Bus adaptor exposed on the session bus (org.lerp.Settings).
// Safe for every Landlock-sandboxed LerpKit app, standby worker, and lerp-portal.
class SettingsReadOnlyAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.lerp.Settings")

public:
    explicit SettingsReadOnlyAdaptor(SettingsDaemon *daemon);

public Q_SLOTS:
    QString Get(const QString &section, const QString &key) const;
    QString GetSection(const QString &section) const;
    QString GetAll() const;
    QString GetEffective(const QString &section, const QString &screenName) const;
    QString GetTheme() const;
    QString GetState() const;
    uint SchemaVersion() const;
    qulonglong Revision() const;

Q_SIGNALS:
    void Changed(const QString &changesJson);
    void SectionChanged(const QString &section, const QString &json);
    void SectionChangedRev(const QString &section, const QString &json, qulonglong revision);
    void AppearanceChanged(const QVariantMap &delta);
    void MonitorOverrideChanged(const QString &section, const QString &screen,
                                const QString &key, const QString &valueJson);
    void DomainReset(const QString &section);
    void StateChanged(const QString &stateJson);

private:
    SettingsDaemon *m_daemon = nullptr;
};

// Privileged RW peer object exposed ONLY over the 0700 QDBusServer UNIX socket
// ($XDG_RUNTIME_DIR/lerp-admin/bus). Every peer must authenticate with the 0600
// random capability token ($XDG_RUNTIME_DIR/lerp-admin/bus.token), which is
// blocked by Landlock ABI 1+ open() rules across all sandboxed LerpKit apps.
class SettingsAdminPeer;

class SettingsAdminAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.lerp.Settings.Admin")

public:
    explicit SettingsAdminAdaptor(SettingsAdminPeer *peer);

public Q_SLOTS:
    QString Authenticate(const QString &token);
    QString Ping();
    QString Set(const QString &section, const QString &key, const QString &valueJson);
    QString Patch(const QString &section, const QString &valuesJson);
    QString PatchBatch(const QString &patchesJson);
    QString Reset(const QString &section, const QString &key);
    QString SetForScreen(const QString &section, const QString &screenName,
                         const QString &key, const QString &valueJson);
    QString PatchState(const QString &patchJson);
    QString RemoveStateKey(const QString &key);
    QString SyncGreeter(const QDBusMessage &message);

private:
    SettingsAdminPeer *m_peer = nullptr;
};

class SettingsAdminPeer : public QObject
{
    Q_OBJECT

public:
    SettingsAdminPeer(SettingsDaemon *daemon, QDBusConnection conn, QObject *parent = nullptr);
    ~SettingsAdminPeer() override;

    void detach();

    QString authenticate(const QString &token);
    QString ping();
    QString set(const QString &section, const QString &key, const QString &valueJson);
    QString patch(const QString &section, const QString &valuesJson);
    QString patchBatch(const QString &patchesJson);
    QString reset(const QString &section, const QString &key);
    QString setForScreen(const QString &section, const QString &screenName,
                         const QString &key, const QString &valueJson);
    QString patchState(const QString &patchJson);
    QString removeStateKey(const QString &key);
    QString syncGreeterAsync(const QDBusMessage &message);

private Q_SLOTS:
    void onPeerDisconnected();

private:
    bool requireAuth(QString *errReplyOut) const;

    SettingsDaemon *m_daemon = nullptr;
    QDBusConnection m_conn;
    bool m_authenticated = false;
};

// Headless single-writer settings daemon (`lerp-settingsd`).
// Pure Qt6::Core + Qt6::DBus (zero Qml, Network, Gui, GIO).
// Displays are owned directly by hyprlerp (OutputPreviewManager -> displays.json).
class SettingsDaemon : public QObject
{
    Q_OBJECT

public:
    explicit SettingsDaemon(QObject *parent = nullptr);
    SettingsDaemon(QString configHome, QString stateHome, QString cacheHome,
                   QString adminBusPath, QString dbusServiceName,
                   QObject *parent = nullptr);
    ~SettingsDaemon() override;

    bool start(QString *errorOut = nullptr);
    void shutdown();

    ConfigStore *store() { return &m_store; }
    const ConfigStore *store() const { return &m_store; }
    bool verifyAdminToken(const QString &candidate) const;
    QString buildGreeterProjectionJson() const;

private:
    void onNewAdminConnection(const QDBusConnection &conn);
    void onValuesChanged(const QList<ConfigStore::ChangeEntry> &changes);
    void onAppearanceChanged(const QVariantMap &delta);
    void onCompositorDelta(const QJsonObject &delta);

    void scheduleToolkitSync();
    void runToolkitSync();
    QString findToolkitSyncBinary() const;

    ConfigStore m_store;
    HyprSocketBridge m_hyprBridge;
    QString m_adminBusPath;
    QString m_adminTokenPath;
    QByteArray m_adminToken;
    QString m_dbusServiceName;

    SettingsReadOnlyAdaptor *m_dbusAdaptor = nullptr;
    QDBusServer *m_adminServer = nullptr;
    QList<QPointer<SettingsAdminPeer>> m_peers;
    int m_lockFd = -1;
    bool m_dbusObjectRegistered = false;
    bool m_dbusRegistered = false;
    bool m_shuttingDown = false;

    QTimer m_toolkitSyncDebounce;
    QTimer m_toolkitSyncTimeout;
    QProcess *m_toolkitSyncProc = nullptr;
    QByteArray m_pendingToolkitPayload;
    bool m_toolkitSyncDirty = false;
};

} // namespace SettingsCore
