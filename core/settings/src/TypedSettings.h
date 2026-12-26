#pragma once

#include "SettingsClient.h"
#include "TypedSettingsSections.h"

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantMap>

namespace SettingsCore {

// Headless C++ reactive settings facade (zero QML, Qt6::Core + Qt6::DBus only).
// Loads defaults + cold disk snapshot immediately on construction, then hydrates
// and stays live-synced with lerp-settingsd over session D-Bus + admin peer bus.
class TypedSettings : public QObject
{
    Q_OBJECT

public:
    explicit TypedSettings(QObject *parent = nullptr);
    ~TypedSettings() override = default;

    AppearanceSettingsSection &appearance() noexcept { return m_appearance; }
    const AppearanceSettingsSection &appearance() const noexcept { return m_appearance; }
    GlassSettingsSection &glass() noexcept { return m_glass; }
    const GlassSettingsSection &glass() const noexcept { return m_glass; }
    BarSettingsSection &bar() noexcept { return m_bar; }
    const BarSettingsSection &bar() const noexcept { return m_bar; }
    DockSettingsSection &dock() noexcept { return m_dock; }
    const DockSettingsSection &dock() const noexcept { return m_dock; }
    WidgetsSettingsSection &widgets() noexcept { return m_widgets; }
    const WidgetsSettingsSection &widgets() const noexcept { return m_widgets; }
    TokensSettingsSection &tokens() noexcept { return m_tokens; }
    const TokensSettingsSection &tokens() const noexcept { return m_tokens; }
    PluginsSettingsSection &plugins() noexcept { return m_plugins; }
    const PluginsSettingsSection &plugins() const noexcept { return m_plugins; }
    TitlebarsSettingsSection &titlebars() noexcept { return m_titlebars; }
    const TitlebarsSettingsSection &titlebars() const noexcept { return m_titlebars; }
    InputSettingsSection &input() noexcept { return m_input; }
    const InputSettingsSection &input() const noexcept { return m_input; }
    PowerSettingsSection &power() noexcept { return m_power; }
    const PowerSettingsSection &power() const noexcept { return m_power; }
    NotificationsSettingsSection &notifications() noexcept { return m_notifications; }
    const NotificationsSettingsSection &notifications() const noexcept { return m_notifications; }
    SpotlightSettingsSection &spotlight() noexcept { return m_spotlight; }
    const SpotlightSettingsSection &spotlight() const noexcept { return m_spotlight; }
    SystemSettingsSection &system() noexcept { return m_system; }
    const SystemSettingsSection &system() const noexcept { return m_system; }
    AccessibilitySettingsSection &accessibility() noexcept { return m_accessibility; }
    const AccessibilitySettingsSection &accessibility() const noexcept { return m_accessibility; }

    QString configHome() const;
    QString configPath() const;
    bool ready() const;
    bool hydrated() const;
    int schemaVersion() const;

    SettingsAdminClient *client();
    const SettingsAdminClient *client() const;

    QVariant get(const QString &section, const QString &key) const;
    QVariantMap sectionMap(const QString &section) const;

    bool set(const QString &section, const QString &key, const QVariant &value,
             QString *errorOut = nullptr);
    bool set(const QString &dottedKey, const QVariant &value, QString *errorOut = nullptr);
    bool patch(const QString &section, const QVariantMap &values, QString *errorOut = nullptr);
    bool patch(const QVariantMap &sectionPatches, QString *errorOut = nullptr);
    bool patchBatch(const QVariantMap &sectionPatches, QString *errorOut = nullptr);
    bool reset(const QString &domain, const QString &key = {}, QString *errorOut = nullptr);
    bool reload();

    QVariantMap defaults(const QString &section) const;
    bool isModified(const QString &section, const QString &key) const;
    QStringList modifiedKeys(const QString &section) const;
    QVariantMap modifiedSummary() const;

    QVariantMap forScreen(const QString &section, const QString &screenName);
    bool setForScreen(const QString &section, const QString &screenName,
                      const QString &key, const QVariant &value,
                      QString *errorOut = nullptr);
    QStringList globalOnly(const QString &section) const;

signals:
    void sectionChanged(const QString &section);
    void keyChanged(const QString &section, const QString &key);
    void monitorOverrideChanged(const QString &section, const QString &screenName,
                                const QString &key, const QVariant &value);
    void hydratedChanged(bool hydrated);
    void changed();

private:
    void loadColdFromDisk();
    bool hydrateAllFromDaemon();
    void syncTypedSection(const QString &section);
    bool applySectionDelta(const QString &section, const QVariantMap &delta,
                           bool fullReplace = false);
    void applyAppliedObject(const QJsonObject &applied, const QVariantMap &fallbackPatches,
                            quint64 rev = 0);

    QString m_configHome;
    QString m_configPath;
    SettingsAdminClient m_client;
    AppearanceSettingsSection m_appearance;
    GlassSettingsSection m_glass;
    BarSettingsSection m_bar;
    DockSettingsSection m_dock;
    WidgetsSettingsSection m_widgets;
    TokensSettingsSection m_tokens;
    PluginsSettingsSection m_plugins;
    TitlebarsSettingsSection m_titlebars;
    InputSettingsSection m_input;
    PowerSettingsSection m_power;
    NotificationsSettingsSection m_notifications;
    SpotlightSettingsSection m_spotlight;
    SystemSettingsSection m_system;
    AccessibilitySettingsSection m_accessibility;
    QHash<QString, QVariantMap> m_sections;
    QHash<QString, quint64> m_sectionRev;
    QHash<QString, QHash<QString, QVariantMap>> m_screenOverrides;
    bool m_ready = false;
    bool m_hydrated = false;
};

} // namespace SettingsCore
