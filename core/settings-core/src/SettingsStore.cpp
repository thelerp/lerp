#include "SettingsStore.h"

#include "Defaults.h"
#include "Schema.h"
#include "SchemaKeys.h"

#include <QDir>
#include <QFile>
#include <QJSValue>
#include <QJsonDocument>
#include <QJsonObject>

namespace SettingsCore {
namespace {

QString xdgConfigHome()
{
    const QString env = qEnvironmentVariable("XDG_CONFIG_HOME").trimmed();
    return env.isEmpty() ? (QDir::homePath() + QStringLiteral("/.config")) : env;
}

QVariant normalizeQmlVariant(const QVariant &v)
{
    if (v.userType() == qMetaTypeId<QJSValue>())
        return v.value<QJSValue>().toVariant();
    return v;
}

bool variantsEqual(const QVariant &a, const QVariant &b)
{
    return QJsonValue::fromVariant(a) == QJsonValue::fromVariant(b);
}

} // namespace

#define LERP_SETTINGS_SECTIONS(X) \
    X(appearance, Appearance) \
    X(glass, Glass) \
    X(bar, Bar) \
    X(dock, Dock) \
    X(widgets, Widgets) \
    X(tokens, Tokens) \
    X(plugins, Plugins) \
    X(titlebars, Titlebars) \
    X(input, Input) \
    X(power, Power) \
    X(notifications, Notifications) \
    X(spotlight, Spotlight) \
    X(system, System) \
    X(accessibility, Accessibility)

SettingsStore::SettingsStore(QObject *parent)
    : QObject(parent)
    , m_configHome(xdgConfigHome())
    , m_path(m_configHome + QStringLiteral("/lerp/config.json"))
    , m_client(this)
{
    for (const QString &sec : Defaults::instance().sections())
        m_sections.insert(sec, Defaults::instance().section(sec));

    loadColdFromDisk();

#define INIT_TYPED(name, Pascal) \
    m_##name##Typed = new Pascal##SettingsSection(this); \
    m_##name##Typed->applyMap(m_sections.value(LerpSchema::Pascal::Section), false);
    LERP_SETTINGS_SECTIONS(INIT_TYPED)
#undef INIT_TYPED

    connect(&m_client, &SettingsReader::daemonAvailabilityChanged, this, [this](bool avail) {
        if (avail)
            hydrateAllFromDaemon();
    });
    connect(&m_client, &SettingsReader::sectionChanged, this,
            [this](const QString &sec, const QVariantMap &vals) {
                if (!Defaults::instance().contains(sec))
                    return;
                if (m_sections.value(sec) == vals)
                    return;
                m_sections.insert(sec, vals);
                syncTypedSection(sec);
                emitSectionSignal(sec);
                bumpGeneration();
            });
    connect(&m_client, &SettingsReader::keyChanged, this,
            [this](const QString &sec, const QString &key, const QVariant &) {
                // Do NOT mutate m_sections here — sectionChanged delivers the full authoritative
                // section snapshot right after Changed and emits section + generation signals once.
                if (Defaults::instance().contains(sec))
                    emit keyChanged(sec, key);
            });
    connect(&m_client, &SettingsReader::monitorOverrideChanged, this,
            [this](const QString &sec, const QString &screen, const QString &key, const QVariant &val) {
                if (val.isValid() && !val.isNull())
                    m_screenOverrides[screen][sec].insert(key, val);
                else
                    m_screenOverrides[screen][sec].remove(key);
                emitSectionSignal(sec);
                bumpGeneration();
            });
    connect(&m_client, &SettingsReader::domainReset, this, [this](const QString &sec) {
        const QVariantMap fresh = m_client.getDomain(sec);
        if (!fresh.isEmpty()) {
            m_sections.insert(sec, fresh);
            syncTypedSection(sec);
        }
        emitSectionSignal(sec);
        bumpGeneration();
    });

    m_client.start();
    if (m_client.daemonAvailable())
        hydrateAllFromDaemon();

    m_ready = true;
    emit readyChanged();
}

void SettingsStore::loadColdFromDisk()
{
    QFile f(m_path);
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(f.read(4 * 1024 * 1024));
    if (!doc.isObject())
        return;
    const QJsonObject root = doc.object();
    for (const QString &sec : Defaults::instance().sections()) {
        if (!root.value(sec).isObject())
            continue;
        QVariantMap merged = m_sections.value(sec);
        const QVariantMap disk = root.value(sec).toObject().toVariantMap();
        for (auto it = disk.cbegin(); it != disk.cend(); ++it)
            merged.insert(it.key(), it.value());
        m_sections.insert(sec, merged);
    }
}

void SettingsStore::hydrateAllFromDaemon()
{
    const QJsonObject all = m_client.getAll();
    if (all.isEmpty())
        return;
    for (const QString &sec : Defaults::instance().sections()) {
        if (!all.value(sec).isObject())
            continue;
        const QVariantMap next = all.value(sec).toObject().toVariantMap();
        if (next != m_sections.value(sec)) {
            m_sections.insert(sec, next);
            syncTypedSection(sec);
            emitSectionSignal(sec);
        }
    }
    bumpGeneration();
}

void SettingsStore::syncTypedSection(const QString &section)
{
    const QVariantMap vals = m_sections.value(section);
#define SYNC_TYPED(name, Pascal) \
    if (section == LerpSchema::Pascal::Section) { m_##name##Typed->applyMap(vals); return; }
    LERP_SETTINGS_SECTIONS(SYNC_TYPED)
#undef SYNC_TYPED
}

void SettingsStore::emitSectionSignal(const QString &section)
{
#define EMIT_SECTION(name, Pascal) \
    if (section == LerpSchema::Pascal::Section) { emit name##Changed(); return; }
    LERP_SETTINGS_SECTIONS(EMIT_SECTION)
#undef EMIT_SECTION
}

void SettingsStore::bumpGeneration()
{
    ++m_generation;
    emit generationChanged();
    emit changed();
}

#define DEFINE_SECTION_GETTERS(name, Pascal) \
    QVariantMap SettingsStore::name() const { return m_sections.value(LerpSchema::Pascal::Section); } \
    Pascal##SettingsSection *SettingsStore::name##Typed() const { return m_##name##Typed; }
LERP_SETTINGS_SECTIONS(DEFINE_SECTION_GETTERS)
#undef DEFINE_SECTION_GETTERS
#undef LERP_SETTINGS_SECTIONS

QString SettingsStore::configHome() const { return m_configHome; }
QString SettingsStore::path() const { return m_path; }
bool SettingsStore::ready() const { return m_ready; }
int SettingsStore::generation() const { return m_generation; }
int SettingsStore::schemaVersion() const { return Defaults::instance().schemaVersion(); }
QVariantList SettingsStore::diagnostics() const { return m_diagnostics; }

QVariant SettingsStore::get(const QString &section, const QString &key) const
{
    return m_sections.value(section).value(key);
}

bool SettingsStore::set(const QString &section, const QString &key, const QVariant &value)
{
    const QVariant normalized = normalizeQmlVariant(value);
    QString err;
    QJsonObject applied;
    if (!m_client.set(section, key, normalized, &err, &applied))
        return false;
    const QJsonObject appliedSec = applied.value(section).toObject();
    const QVariant canonical = appliedSec.contains(key)
                                   ? appliedSec.value(key).toVariant()
                                   : normalized;
    if (Defaults::instance().contains(section)
        && !variantsEqual(m_sections.value(section).value(key), canonical)) {
        m_sections[section].insert(key, canonical);
        syncTypedSection(section);
        emitSectionSignal(section);
        emit keyChanged(section, key);
        bumpGeneration();
    }
    return true;
}

bool SettingsStore::patch(const QString &section, const QVariantMap &values)
{
    QString err;
    QJsonObject applied;
    if (!m_client.patch(section, values, &err, &applied))
        return false;
    const QVariantMap canonicalMap = applied.value(section).isObject()
                                         ? applied.value(section).toObject().toVariantMap()
                                         : values;
    if (Defaults::instance().contains(section)) {
        bool changedAny = false;
        QStringList changedKeys;
        for (auto it = canonicalMap.cbegin(); it != canonicalMap.cend(); ++it) {
            if (!variantsEqual(m_sections.value(section).value(it.key()), it.value())) {
                m_sections[section].insert(it.key(), it.value());
                changedKeys.append(it.key());
                changedAny = true;
            }
        }
        if (changedAny) {
            syncTypedSection(section);
            emitSectionSignal(section);
            for (const QString &k : changedKeys)
                emit keyChanged(section, k);
            bumpGeneration();
        }
    }
    return true;
}

bool SettingsStore::patchBatch(const QVariantMap &sectionPatches)
{
    QString err;
    QJsonObject applied;
    if (!m_client.patchBatch(sectionPatches, &err, &applied))
        return false;
    bool any = false;
    for (auto sit = sectionPatches.cbegin(); sit != sectionPatches.cend(); ++sit) {
        const QString sec = sit.key();
        if (!Defaults::instance().contains(sec))
            continue;
        const QVariantMap patchMap = applied.value(sec).isObject()
                                         ? applied.value(sec).toObject().toVariantMap()
                                         : sit.value().toMap();
        bool secChanged = false;
        QStringList changedKeys;
        for (auto kit = patchMap.cbegin(); kit != patchMap.cend(); ++kit) {
            if (!variantsEqual(m_sections.value(sec).value(kit.key()), kit.value())) {
                m_sections[sec].insert(kit.key(), kit.value());
                changedKeys.append(kit.key());
                secChanged = true;
            }
        }
        if (secChanged) {
            syncTypedSection(sec);
            emitSectionSignal(sec);
            for (const QString &k : changedKeys)
                emit keyChanged(sec, k);
            any = true;
        }
    }
    if (any)
        bumpGeneration();
    return true;
}

bool SettingsStore::reset(const QString &section)
{
    QString err;
    if (!m_client.reset(section, {}, &err))
        return false;
    if (Defaults::instance().contains(section)) {
        bool domOk = false;
        const QVariantMap remote = m_client.getDomain(section, &domOk);
        const QVariantMap next = (domOk && !remote.isEmpty())
                                     ? remote
                                     : Defaults::instance().section(section);
        if (m_sections.value(section) != next) {
            m_sections.insert(section, next);
            syncTypedSection(section);
            emitSectionSignal(section);
            bumpGeneration();
        }
    }
    return true;
}

bool SettingsStore::reload()
{
    hydrateAllFromDaemon();
    return m_ready;
}

QVariantMap SettingsStore::defaults(const QString &section) const
{
    return Defaults::instance().section(section);
}

bool SettingsStore::isModified(const QString &section, const QString &key) const
{
    const QVariantMap defs = Defaults::instance().section(section);
    if (!defs.contains(key))
        return false;
    return !variantsEqual(m_sections.value(section).value(key), defs.value(key));
}

QStringList SettingsStore::modifiedKeys(const QString &section) const
{
    const QVariantMap defs = Defaults::instance().section(section);
    const QVariantMap cur = m_sections.value(section);
    QStringList out;
    for (auto it = defs.cbegin(); it != defs.cend(); ++it) {
        if (cur.contains(it.key()) && !variantsEqual(cur.value(it.key()), it.value()))
            out.append(it.key());
    }
    return out;
}

QVariantMap SettingsStore::modifiedSummary() const
{
    QVariantMap out;
    for (const QString &sec : Defaults::instance().sections()) {
        const QStringList keys = modifiedKeys(sec);
        if (!keys.isEmpty())
            out.insert(sec, keys);
    }
    return out;
}

QVariantMap SettingsStore::forScreen(const QString &section, const QString &screenName)
{
    QVariantMap eff = m_client.getEffective(section, screenName);
    if (eff.isEmpty()) {
        eff = m_sections.value(section);
        const QVariantMap ov = m_screenOverrides.value(screenName).value(section);
        for (auto it = ov.cbegin(); it != ov.cend(); ++it)
            eff.insert(it.key(), it.value());
    }
    eff.insert(QStringLiteral("_screen"), screenName);
    eff.insert(QStringLiteral("_globalOnly"), globalOnly(section));
    return eff;
}

bool SettingsStore::setForScreen(const QString &section, const QString &screenName,
                                 const QString &key, const QVariant &value)
{
    const QVariant normalized = normalizeQmlVariant(value);
    QString err;
    QVariant coerced;
    if (!m_client.setForScreen(section, screenName, key, normalized, &err, &coerced))
        return false;
    const QVariant canonical = coerced.isValid() ? coerced : normalized;
    if (canonical.isValid() && !canonical.isNull())
        m_screenOverrides[screenName][section].insert(key, canonical);
    else
        m_screenOverrides[screenName][section].remove(key);
    emitSectionSignal(section);
    bumpGeneration();
    return true;
}

QStringList SettingsStore::globalOnly(const QString &section) const
{
    return Schema::instance().globalOnlyKeys(section);
}

} // namespace SettingsCore
