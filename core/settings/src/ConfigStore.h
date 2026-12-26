#pragma once

#include <QFileSystemWatcher>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <QVariant>
#include <QVariantMap>

#include <cstdint>

namespace SettingsCore {

// Returns the privileged peer-to-peer QDBusServer socket path:
//   1) $LERP_SETTINGS_ADMIN_BUS (if set, e.g. in tests)
//   2) $XDG_RUNTIME_DIR/lerp-admin/bus
QString defaultAdminBusSocketPath();

// Capability token path paired with the admin bus (0600 inside 0700 lerp-admin/).
// Blocked by Landlock ABI 1+ open() rules for every sandboxed app.
QString defaultAdminTokenPath(const QString &busPath = {});

// Derived read-only visual cache for Frame-0 LerpKit Theme & lerp-portal:
//   $XDG_CACHE_HOME/lerp/theme.json
QString defaultThemeCachePath();

// Single-source-of-truth desktop settings & ephemeral state store owned exclusively
// by headless lerp-settingsd.
//
// Files:
//   $XDG_CONFIG_HOME/lerp/config.json                  — all user preferences (_version: 1)
//   $XDG_CONFIG_HOME/lerp/monitors/<id>/overrides.json — per-monitor visual overrides
//   $XDG_STATE_HOME/lerp/state.json                    — ephemeral machine state (0600)
//   $XDG_CACHE_HOME/lerp/theme.json                    — derived RO visual tokens for sandboxed apps
//
// Persistence policy:
//   - Immediate symlink-safe atomic writes (openat O_CREAT|O_EXCL|O_NOFOLLOW + fchmod + fsync + renameat).
//   - Fail-closed write guard if config.json/state.json is malformed JSON or _version > supported.
//   - Pre-write freshness check against unnotified concurrent external edits.
//   - Single on-disk representation: mirrored visual keys serialize only under `appearance`,
//     ephemeral keys live only in `state.json` (derived on read), unknown top-level sections preserved.
class ConfigStore : public QObject
{
    Q_OBJECT

public:
    enum class FileState { Missing, Valid, Invalid };

    struct ChangeEntry {
        QString section;
        QString key;
        QVariant value;
    };

    explicit ConfigStore(QObject *parent = nullptr);
    ConfigStore(QString configHome, QString stateHome, QString cacheHome,
                QObject *parent = nullptr);
    ~ConfigStore() override = default;

    void initialize();

    // Paths
    QString configPath() const;
    QString statePath() const;
    QString displaysPath() const;
    QString themeCachePath() const;
    QString monitorOverridePath(const QString &screenName) const;

    int schemaVersion() const;
    std::uint64_t revision() const noexcept { return m_revision; }
    bool writeBlocked() const;
    QString lastError() const;

    // Reads
    bool knownSection(const QString &section) const;
    QVariant get(const QString &section, const QString &key) const;
    QVariantMap section(const QString &section) const;
    QJsonObject allSections() const;
    QVariantMap effectiveForScreen(const QString &section, const QString &screenName) const;
    QVariantMap themeSnapshot() const;

    // Writes (immediate symlink-safe atomic commit; appliedOut returns canonical coerced values)
    bool set(const QString &section, const QString &key, const QVariant &value,
             QString *errorOut = nullptr, QJsonObject *appliedOut = nullptr);
    bool patch(const QString &section, const QVariantMap &values,
               QString *errorOut = nullptr, QJsonObject *appliedOut = nullptr);
    bool patchBatch(const QVariantMap &sectionPatches,
                    QString *errorOut = nullptr, QJsonObject *appliedOut = nullptr);
    bool reset(const QString &section, const QString &key = {},
               QString *errorOut = nullptr);
    bool setMonitorOverride(const QString &section, const QString &screenName,
                            const QString &key, const QVariant &value,
                            QString *errorOut = nullptr, QVariant *coercedOut = nullptr);

    // Ephemeral machine state ($XDG_STATE_HOME/lerp/state.json)
    QJsonObject state() const;
    bool patchState(const QJsonObject &patchObj, QString *errorOut = nullptr);
    bool removeStateKey(const QString &key, QString *errorOut = nullptr);

    static bool isVisualMirroredKey(const QString &key);
    static bool isValidSafeId(const QString &id);

signals:
    void valuesChanged(const QList<SettingsCore::ConfigStore::ChangeEntry> &changes);
    void monitorOverrideChanged(const QString &section, const QString &screenName,
                                const QString &key, const QVariant &value);
    void appearanceChanged(const QVariantMap &themeDelta);
    void compositorDeltaReady(const QJsonObject &delta);
    void domainReset(const QString &section);
    void stateChanged(const QJsonObject &state);

private:
    void loadConfigFromDisk(bool initial);
    void loadStateFromDisk(bool initial);
    void refreshConfigIfStaleOnDisk();
    void refreshStateIfStaleOnDisk();
    void updateWatches();
    void onWatchedPathChanged();

    bool validateSectionPatch(const QString &section, const QVariantMap &values,
                              QString *errorOut) const;
    void applyValidatedSection(const QString &section, const QVariantMap &values,
                               QList<ChangeEntry> *changes, QJsonObject *appliedSec,
                               bool *touchedConfig, bool *touchedState, bool isHydration);
    bool saveConfigAtomic(QString *errorOut);
    bool saveStateAtomic(QString *errorOut);
    void writeThemeCacheAtomic();

    void emitDeltas(const QList<ChangeEntry> &changes, const QVariantMap &prevTheme);
    void emitEphemeralStateDiff(const QJsonObject &prevState);

    QString m_configHome;
    QString m_stateHome;
    QString m_cacheHome;

    QFileSystemWatcher m_watcher;
    QByteArray m_lastConfigBytes;
    QByteArray m_lastStateBytes;
    FileState m_configFileState = FileState::Missing;
    FileState m_stateFileState = FileState::Missing;
    QString m_lastError;

    QHash<QString, QVariantMap> m_values;
    QHash<QString, QVariantMap> m_quarantine;
    QJsonObject m_unknownTopLevel;
    QJsonObject m_state;
    std::uint64_t m_revision = 0;
};

} // namespace SettingsCore
