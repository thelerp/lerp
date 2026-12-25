#pragma once

#include "LerpQmlCompat.h"
#include "SettingsClient.h"
#include "TypedSettingsSections.h"

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>

namespace SettingsCore {

// Thin reactive QML singleton proxy (`SettingsStore`) backed 100% by lerp-settingsd
// over read-only session D-Bus + privileged QDBusServer peer bus.
// Zero local disk writes, zero competing store, zero legacy D-Bus adaptor.
class SettingsStore : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QVariantMap appearance READ appearance NOTIFY appearanceChanged)
    Q_PROPERTY(QVariantMap glass READ glass NOTIFY glassChanged)
    Q_PROPERTY(QVariantMap bar READ bar NOTIFY barChanged)
    Q_PROPERTY(QVariantMap dock READ dock NOTIFY dockChanged)
    Q_PROPERTY(QVariantMap widgets READ widgets NOTIFY widgetsChanged)
    Q_PROPERTY(QVariantMap tokens READ tokens NOTIFY tokensChanged)
    Q_PROPERTY(QVariantMap plugins READ plugins NOTIFY pluginsChanged)
    Q_PROPERTY(QVariantMap titlebars READ titlebars NOTIFY titlebarsChanged)
    Q_PROPERTY(QVariantMap input READ input NOTIFY inputChanged)
    Q_PROPERTY(QVariantMap power READ power NOTIFY powerChanged)
    Q_PROPERTY(QVariantMap notifications READ notifications NOTIFY notificationsChanged)
    Q_PROPERTY(QVariantMap spotlight READ spotlight NOTIFY spotlightChanged)
    Q_PROPERTY(QVariantMap system READ system NOTIFY systemChanged)
    Q_PROPERTY(QVariantMap accessibility READ accessibility NOTIFY accessibilityChanged)
    Q_PROPERTY(QVariantMap locked READ lockedKeys NOTIFY lockedChanged)

    Q_PROPERTY(SettingsCore::AppearanceSettingsSection *appearanceTyped READ appearanceTyped CONSTANT)
    Q_PROPERTY(SettingsCore::GlassSettingsSection *glassTyped READ glassTyped CONSTANT)
    Q_PROPERTY(SettingsCore::BarSettingsSection *barTyped READ barTyped CONSTANT)
    Q_PROPERTY(SettingsCore::DockSettingsSection *dockTyped READ dockTyped CONSTANT)
    Q_PROPERTY(SettingsCore::WidgetsSettingsSection *widgetsTyped READ widgetsTyped CONSTANT)
    Q_PROPERTY(SettingsCore::TokensSettingsSection *tokensTyped READ tokensTyped CONSTANT)
    Q_PROPERTY(SettingsCore::PluginsSettingsSection *pluginsTyped READ pluginsTyped CONSTANT)
    Q_PROPERTY(SettingsCore::TitlebarsSettingsSection *titlebarsTyped READ titlebarsTyped CONSTANT)
    Q_PROPERTY(SettingsCore::InputSettingsSection *inputTyped READ inputTyped CONSTANT)
    Q_PROPERTY(SettingsCore::PowerSettingsSection *powerTyped READ powerTyped CONSTANT)
    Q_PROPERTY(SettingsCore::NotificationsSettingsSection *notificationsTyped READ notificationsTyped CONSTANT)
    Q_PROPERTY(SettingsCore::SpotlightSettingsSection *spotlightTyped READ spotlightTyped CONSTANT)
    Q_PROPERTY(SettingsCore::SystemSettingsSection *systemTyped READ systemTyped CONSTANT)
    Q_PROPERTY(SettingsCore::AccessibilitySettingsSection *accessibilityTyped READ accessibilityTyped CONSTANT)

    Q_PROPERTY(QString configHome READ configHome CONSTANT)
    Q_PROPERTY(QString path READ path CONSTANT)
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)
    Q_PROPERTY(bool daemonManaged READ daemonManaged CONSTANT)
    Q_PROPERTY(int generation READ generation NOTIFY generationChanged)
    Q_PROPERTY(int schemaVersion READ schemaVersion CONSTANT)
    Q_PROPERTY(QVariantList diagnostics READ diagnostics NOTIFY diagnosticsChanged)

public:
    explicit SettingsStore(QObject *parent = nullptr);
    ~SettingsStore() override = default;

    QVariantMap appearance() const;
    QVariantMap glass() const;
    QVariantMap bar() const;
    QVariantMap dock() const;
    QVariantMap widgets() const;
    QVariantMap tokens() const;
    QVariantMap plugins() const;
    QVariantMap titlebars() const;
    QVariantMap input() const;
    QVariantMap power() const;
    QVariantMap notifications() const;
    QVariantMap spotlight() const;
    QVariantMap system() const;
    QVariantMap accessibility() const;

    AppearanceSettingsSection *appearanceTyped() const;
    GlassSettingsSection *glassTyped() const;
    BarSettingsSection *barTyped() const;
    DockSettingsSection *dockTyped() const;
    WidgetsSettingsSection *widgetsTyped() const;
    TokensSettingsSection *tokensTyped() const;
    PluginsSettingsSection *pluginsTyped() const;
    TitlebarsSettingsSection *titlebarsTyped() const;
    InputSettingsSection *inputTyped() const;
    PowerSettingsSection *powerTyped() const;
    NotificationsSettingsSection *notificationsTyped() const;
    SpotlightSettingsSection *spotlightTyped() const;
    SystemSettingsSection *systemTyped() const;
    AccessibilitySettingsSection *accessibilityTyped() const;

    QString configHome() const;
    QString path() const;
    bool ready() const;
    bool daemonManaged() const { return true; }
    int generation() const;
    int schemaVersion() const;
    QVariantList diagnostics() const;

    Q_INVOKABLE QVariant get(const QString &section, const QString &key) const;
    Q_INVOKABLE bool set(const QString &section, const QString &key, const QVariant &value);
    Q_INVOKABLE bool patch(const QString &section, const QVariantMap &values);
    Q_INVOKABLE bool patchBatch(const QVariantMap &sectionPatches);
    Q_INVOKABLE bool reset(const QString &section);
    Q_INVOKABLE bool reload();
    Q_INVOKABLE void flush() {}

    Q_INVOKABLE QVariantMap defaults(const QString &section) const;
    Q_INVOKABLE bool isModified(const QString &section, const QString &key) const;
    Q_INVOKABLE QStringList modifiedKeys(const QString &section) const;
    Q_INVOKABLE QVariantMap modifiedSummary() const;

    Q_INVOKABLE bool isLocked(const QString &, const QString &) const { return false; }
    Q_INVOKABLE QVariantMap lockedKeys() const { return {}; }

    Q_INVOKABLE QVariantMap forScreen(const QString &section, const QString &screenName);
    Q_INVOKABLE bool setForScreen(const QString &section, const QString &screenName,
                                  const QString &key, const QVariant &value);
    Q_INVOKABLE QStringList globalOnly(const QString &section) const;

signals:
    void appearanceChanged();
    void glassChanged();
    void barChanged();
    void dockChanged();
    void widgetsChanged();
    void tokensChanged();
    void pluginsChanged();
    void titlebarsChanged();
    void inputChanged();
    void powerChanged();
    void notificationsChanged();
    void spotlightChanged();
    void systemChanged();
    void accessibilityChanged();
    void keyChanged(const QString &section, const QString &key);
    void changed();
    void readyChanged();
    void generationChanged();
    void diagnosticsChanged();
    void lockedChanged();

private:
    void loadColdFromDisk();
    void hydrateAllFromDaemon();
    void syncTypedSection(const QString &section);
    void emitSectionSignal(const QString &section);
    void bumpGeneration();

    QString m_configHome;
    QString m_path;
    SettingsAdminClient m_client;
    AppearanceSettingsSection *m_appearanceTyped = nullptr;
    GlassSettingsSection *m_glassTyped = nullptr;
    BarSettingsSection *m_barTyped = nullptr;
    DockSettingsSection *m_dockTyped = nullptr;
    WidgetsSettingsSection *m_widgetsTyped = nullptr;
    TokensSettingsSection *m_tokensTyped = nullptr;
    PluginsSettingsSection *m_pluginsTyped = nullptr;
    TitlebarsSettingsSection *m_titlebarsTyped = nullptr;
    InputSettingsSection *m_inputTyped = nullptr;
    PowerSettingsSection *m_powerTyped = nullptr;
    NotificationsSettingsSection *m_notificationsTyped = nullptr;
    SpotlightSettingsSection *m_spotlightTyped = nullptr;
    SystemSettingsSection *m_systemTyped = nullptr;
    AccessibilitySettingsSection *m_accessibilityTyped = nullptr;
    QHash<QString, QVariantMap> m_sections;
    QHash<QString, QHash<QString, QVariantMap>> m_screenOverrides;
    QVariantList m_diagnostics;
    int m_generation = 0;
    bool m_ready = false;
};

} // namespace SettingsCore
