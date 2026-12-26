#pragma once

#include <QDBusConnection>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QVariant>
#include <QVariantMap>

#include <functional>

class QDBusServiceWatcher;

namespace SettingsCore {

// Read-only client for org.lerp.Settings (Qt6::Core + Qt6::DBus).
// Cold-reads $XDG_CACHE_HOME/lerp/theme.json before subscribing on session D-Bus
// and re-hydrates automatically on serviceOwnerChanged.
class SettingsReader : public QObject
{
    Q_OBJECT

public:
    static constexpr const char *kServiceName = "org.lerp.Settings";
    static constexpr const char *kObjectPath = "/org/lerp/Settings";
    static constexpr const char *kInterfaceName = "org.lerp.Settings";

    explicit SettingsReader(QObject *parent = nullptr);
    ~SettingsReader() override = default;

    void start();
    bool daemonAvailable() const;

    QVariantMap appearance() const;
    QVariant get(const QString &section, const QString &key, bool *okOut = nullptr) const;
    QVariantMap getDomain(const QString &section, bool *okOut = nullptr) const;
    QJsonObject getAll(bool *okOut = nullptr) const;
    QVariantMap getEffective(const QString &section, const QString &screen) const;
    QJsonObject getState(bool *okOut = nullptr) const;
    quint64 revision(bool *okOut = nullptr) const;

signals:
    void daemonAvailabilityChanged(bool available);
    void appearanceChanged(const QVariantMap &delta);
    void sectionChanged(const QString &section, const QVariantMap &values);
    void sectionChangedRev(const QString &section, const QVariantMap &values, quint64 revision);
    void keyChanged(const QString &section, const QString &key, const QVariant &value);
    void monitorOverrideChanged(const QString &section, const QString &screen,
                                const QString &key, const QVariant &value);
    void domainReset(const QString &section);
    void stateChanged(const QJsonObject &state);

protected slots:
    void onDBusAppearanceChanged(const QVariantMap &delta);
    void onDBusChanged(const QString &changesJson);
    void onDBusSectionChanged(const QString &section, const QString &json);
    void onDBusSectionChangedRev(const QString &section, const QString &json, qulonglong revision);
    void onDBusMonitorOverrideChanged(const QString &section, const QString &screen,
                                      const QString &key, const QString &valueJson);
    void onDBusDomainReset(const QString &section);
    void onDBusStateChanged(const QString &stateJson);

private:
    QString resolvedServiceName() const;
    bool callReadMethod(const QString &method, const QVariantList &args, QString *replyOut) const;
    void loadThemeCacheFromDisk();
    void hydrateThemeAsync();

    QDBusServiceWatcher *m_watcher = nullptr;
    QVariantMap m_appearance;
    mutable QHash<QString, QVariantMap> m_sectionCache;
    bool m_daemonAvailable = false;
    bool m_hasRevisions = false;
    bool m_started = false;
};

// Privileged admin client (extends SettingsReader with write / state / greeter RPCs
// over QDBusServer peer bus $XDG_RUNTIME_DIR/lerp-admin/bus authenticated with the
// 0600 capability token $XDG_RUNTIME_DIR/lerp-admin/bus.token).
class SettingsAdminClient : public SettingsReader
{
    Q_OBJECT

public:
    static constexpr const char *kAdminObjectPath = "/org/lerp/Settings/Admin";
    static constexpr const char *kAdminInterface = "org.lerp.Settings.Admin";

    explicit SettingsAdminClient(QObject *parent = nullptr);
    ~SettingsAdminClient() override;

    bool ping(QJsonObject *resultOut = nullptr, QString *errorOut = nullptr);
    bool set(const QString &section, const QString &key, const QVariant &value,
             QString *errorOut = nullptr, QJsonObject *appliedOut = nullptr,
             quint64 *revisionOut = nullptr);
    bool patch(const QString &section, const QVariantMap &values,
               QString *errorOut = nullptr, QJsonObject *appliedOut = nullptr,
               quint64 *revisionOut = nullptr);
    bool patchBatch(const QVariantMap &sectionPatches,
                    QString *errorOut = nullptr, QJsonObject *appliedOut = nullptr,
                    quint64 *revisionOut = nullptr);
    bool reset(const QString &section, const QString &key = {}, QString *errorOut = nullptr,
               quint64 *revisionOut = nullptr);
    bool setForScreen(const QString &section, const QString &screenName,
                      const QString &key, const QVariant &value,
                      QString *errorOut = nullptr, QVariant *coercedOut = nullptr);

    bool patchState(const QJsonObject &patchObj, QString *errorOut = nullptr);
    bool removeStateKey(const QString &key, QString *errorOut = nullptr);
    bool syncGreeter(QString *errorOut = nullptr);
    void syncGreeterAsync(std::function<void(bool ok, const QString &error)> callback);

private:
    bool ensureAdminPeer(QString *errorOut);
    bool callAdmin(const QString &method, const QVariantList &args,
                   QJsonObject *resultOut = nullptr, QString *errorOut = nullptr,
                   int timeoutMs = 3000);

    QString m_peerConnName;
};

} // namespace SettingsCore
