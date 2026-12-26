#include "TypedSettings.h"

#include "ConfigStore.h"
#include "Defaults.h"
#include "Schema.h"
#include "SchemaKeys.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>

namespace SettingsCore {
namespace {

QString xdgConfigHome()
{
    const QString env = qEnvironmentVariable("XDG_CONFIG_HOME").trimmed();
    return env.isEmpty() ? (QDir::homePath() + QStringLiteral("/.config")) : env;
}

bool isNumericType(int typeId) noexcept
{
    return typeId == QMetaType::Int
        || typeId == QMetaType::UInt
        || typeId == QMetaType::LongLong
        || typeId == QMetaType::ULongLong
        || typeId == QMetaType::Double
        || typeId == QMetaType::Float;
}

bool isIntegerType(int typeId) noexcept
{
    return typeId == QMetaType::Int
        || typeId == QMetaType::UInt
        || typeId == QMetaType::LongLong
        || typeId == QMetaType::ULongLong;
}

bool variantsEqual(const QVariant &a, const QVariant &b)
{
    const bool aNull = !a.isValid() || a.typeId() == QMetaType::Nullptr;
    const bool bNull = !b.isValid() || b.typeId() == QMetaType::Nullptr;
    if (aNull || bNull)
        return aNull == bNull;

    const int ta = a.typeId();
    const int tb = b.typeId();

    if (ta == QMetaType::Bool || tb == QMetaType::Bool)
        return ta == tb && a.toBool() == b.toBool();

    if (isNumericType(ta) && isNumericType(tb)) {
        if (isIntegerType(ta) && isIntegerType(tb)) {
            if (ta == QMetaType::ULongLong && tb == QMetaType::ULongLong)
                return a.toULongLong() == b.toULongLong();
            if (ta == QMetaType::ULongLong || tb == QMetaType::ULongLong) {
                const qulonglong ua = (ta == QMetaType::ULongLong) ? a.toULongLong() : b.toULongLong();
                const qlonglong sb = (ta == QMetaType::ULongLong) ? b.toLongLong() : a.toLongLong();
                return sb >= 0 && ua == static_cast<qulonglong>(sb);
            }
            return a.toLongLong() == b.toLongLong();
        }
        const double da = a.toDouble();
        const double db = b.toDouble();
        return (std::isnan(da) && std::isnan(db)) || da == db;
    }

    if (ta == QMetaType::QString && tb == QMetaType::QString)
        return a.toString() == b.toString();

    if (ta == QMetaType::QStringList && tb == QMetaType::QStringList)
        return a.toStringList() == b.toStringList();

    if ((ta == QMetaType::QStringList || ta == QMetaType::QVariantList)
        && (tb == QMetaType::QStringList || tb == QMetaType::QVariantList)) {
        if (ta == QMetaType::QStringList && tb == QMetaType::QVariantList) {
            const QStringList la = a.toStringList();
            const QVariantList lb = b.toList();
            if (la.size() != lb.size())
                return false;
            for (qsizetype i = 0; i < la.size(); ++i) {
                if (lb[i].typeId() != QMetaType::QString || la[i] != lb[i].toString())
                    return false;
            }
            return true;
        }
        if (tb == QMetaType::QStringList && ta == QMetaType::QVariantList)
            return variantsEqual(b, a);
        const QVariantList la = a.toList();
        const QVariantList lb = b.toList();
        if (la.size() != lb.size())
            return false;
        for (qsizetype i = 0; i < la.size(); ++i) {
            if (!variantsEqual(la[i], lb[i]))
                return false;
        }
        return true;
    }

    if (ta == QMetaType::QVariantMap && tb == QMetaType::QVariantMap) {
        const QVariantMap ma = a.toMap();
        const QVariantMap mb = b.toMap();
        if (ma.size() != mb.size())
            return false;
        for (auto it = ma.cbegin(); it != ma.cend(); ++it) {
            const auto other = mb.constFind(it.key());
            if (other == mb.constEnd() || !variantsEqual(it.value(), other.value()))
                return false;
        }
        return true;
    }

    return a == b;
}

QVariantMap coerceDiskNestedMap(const QString &section, const QString &prefix,
                                const QVariantMap &defaults, const QVariantMap &current,
                                const QVariantMap &incoming)
{
    QVariantMap out = current.isEmpty() ? defaults : current;
    for (auto it = incoming.cbegin(); it != incoming.cend(); ++it) {
        const QString path = prefix.isEmpty() ? it.key()
                                              : (prefix + QLatin1Char('.') + it.key());
        if (defaults.value(it.key()).typeId() == QMetaType::QVariantMap
            && it.value().typeId() == QMetaType::QVariantMap) {
            out.insert(it.key(),
                       coerceDiskNestedMap(section, path, defaults.value(it.key()).toMap(),
                                           out.value(it.key()).toMap(), it.value().toMap()));
            continue;
        }
        const QVariant fb = out.contains(it.key()) ? out.value(it.key()) : defaults.value(it.key());
        const Schema::Result res = Schema::instance().coerce(section, path, it.value(), fb);
        if (res.ok)
            out.insert(it.key(), res.value);
    }
    return out;
}

} // namespace

#define TYPED_SETTINGS_SECTIONS(X) \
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

bool writeTypedSetting(TypedSettings *owner, QStringView section, QStringView key,
                       const QVariant &value, QString *errorOut)
{
    if (!owner) {
        if (errorOut)
            *errorOut = QStringLiteral("Setting has no TypedSettings owner");
        return false;
    }
    return owner->set(section.toString(), key.toString(), value, errorOut);
}

QObject *typedSettingsAsObject(TypedSettings *owner) noexcept
{
    return owner;
}

TypedSettings::TypedSettings(QObject *parent)
    : QObject(parent)
    , m_configHome(xdgConfigHome())
    , m_configPath(m_configHome + QStringLiteral("/lerp/config.json"))
    , m_client(this)
    , m_appearance(this)
    , m_glass(this)
    , m_bar(this)
    , m_dock(this)
    , m_widgets(this)
    , m_tokens(this)
    , m_plugins(this)
    , m_titlebars(this)
    , m_input(this)
    , m_power(this)
    , m_notifications(this)
    , m_spotlight(this)
    , m_system(this)
    , m_accessibility(this)
{
    for (const QString &sec : Defaults::instance().sections())
        m_sections.insert(sec, Defaults::instance().section(sec));

    loadColdFromDisk();

#define INIT_TYPED(name, Pascal) \
    m_##name.applyMap(m_sections.value(lerp::core::schema::Pascal::Section), false);
    TYPED_SETTINGS_SECTIONS(INIT_TYPED)
#undef INIT_TYPED

    connect(&m_client, &SettingsReader::daemonAvailabilityChanged, this, [this](bool avail) {
        if (avail) {
            m_sectionRev.clear();
            hydrateAllFromDaemon();
        } else {
            m_sectionRev.clear();
            if (m_hydrated) {
                m_hydrated = false;
                emit hydratedChanged(false);
            }
        }
    });
    // Emit sectionChanged/keyChanged/changed ONLY after m_sections and typed
    // Setting<T> members are updated (never forward raw SettingsReader::keyChanged,
    // which would cause stale reads and double-emissions on local writes).
    connect(&m_client, &SettingsReader::sectionChangedRev, this,
            [this](const QString &sec, const QVariantMap &vals, quint64 rev) {
                if (rev > 0) {
                    if (rev <= m_sectionRev.value(sec, 0))
                        return;
                    m_sectionRev[sec] = rev;
                }
                if (applySectionDelta(sec, vals, /*fullReplace=*/true))
                    emit changed();
            });
    connect(&m_client, &SettingsReader::monitorOverrideChanged, this,
            [this](const QString &sec, const QString &screen, const QString &key, const QVariant &val) {
                if (val.isValid() && !val.isNull())
                    m_screenOverrides[screen][sec].insert(key, val);
                else
                    m_screenOverrides[screen][sec].remove(key);
                emit monitorOverrideChanged(sec, screen, key, val);
                emit sectionChanged(sec);
                emit changed();
            });
    connect(&m_client, &SettingsReader::domainReset, this, [this](const QString &sec) {
        if (!Defaults::instance().contains(sec))
            return;
        // SectionChanged already delivers fresh values for changed keys during reset;
        // only emit domain-level reset notification if a mirrored or stale section still differs.
        bool domOk = false;
        const QVariantMap fresh = m_client.getDomain(sec, &domOk);
        if (domOk && !fresh.isEmpty()) {
            if (applySectionDelta(sec, fresh, /*fullReplace=*/true))
                emit changed();
        }
    });

    m_client.start();
    if (m_client.daemonAvailable())
        hydrateAllFromDaemon();

    m_ready = true;
}

void TypedSettings::loadColdFromDisk()
{
    QFile f(m_configPath);
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(f.read(4 * 1024 * 1024));
    if (!doc.isObject())
        return;
    const QJsonObject root = doc.object();

    // Apply appearance LAST so canonical appearance.* wins over any legacy bar.* mirror.
    QStringList order = Defaults::instance().sections();
    if (order.removeOne(lerp::core::schema::Appearance::Section))
        order.append(lerp::core::schema::Appearance::Section);

    for (const QString &sec : order) {
        if (!root.value(sec).isObject())
            continue;
        const QVariantMap defs = Defaults::instance().section(sec);
        QVariantMap merged = m_sections.value(sec);
        const QVariantMap disk = root.value(sec).toObject().toVariantMap();
        for (auto it = disk.cbegin(); it != disk.cend(); ++it) {
            const QString &key = it.key();
            if (!Schema::instance().knows(sec, key))
                continue;
            const bool isMirrored =
                (sec == lerp::core::schema::Appearance::Section
                 || sec == lerp::core::schema::Bar::Section)
                && ConfigStore::isVisualMirroredKey(key);
            if (isMirrored) {
                const QVariant fb = m_sections.value(lerp::core::schema::Appearance::Section).value(key);
                const Schema::Result res = Schema::instance().coerce(sec, key, it.value(), fb);
                if (res.ok) {
                    m_sections[lerp::core::schema::Appearance::Section].insert(key, res.value);
                    m_sections[lerp::core::schema::Bar::Section].insert(key, res.value);
                    if (sec == lerp::core::schema::Appearance::Section
                        || sec == lerp::core::schema::Bar::Section) {
                        merged.insert(key, res.value);
                    }
                }
                continue;
            }
            if (defs.value(key).typeId() == QMetaType::QVariantMap
                && it.value().typeId() == QMetaType::QVariantMap) {
                merged.insert(key,
                              coerceDiskNestedMap(sec, key, defs.value(key).toMap(),
                                                  merged.value(key).toMap(), it.value().toMap()));
            } else {
                const QVariant fb = merged.contains(key) ? merged.value(key) : defs.value(key);
                const Schema::Result res = Schema::instance().coerce(sec, key, it.value(), fb);
                if (res.ok)
                    merged.insert(key, res.value);
            }
        }
        m_sections.insert(sec, merged);
    }
    const QVariantMap sysMap = m_sections.value(lerp::core::schema::System::Section);
    if (sysMap.contains(QStringLiteral("wallpaperCmd")))
        m_sections[lerp::core::schema::Bar::Section].insert(
            QStringLiteral("wallpaperCmd"), sysMap.value(QStringLiteral("wallpaperCmd")));
}

bool TypedSettings::hydrateAllFromDaemon()
{
    bool revOk = false;
    const quint64 rev = m_client.revision(&revOk);
    bool ok = false;
    const QJsonObject all = m_client.getAll(&ok);
    if (!ok || all.isEmpty()) {
        if (m_hydrated) {
            m_hydrated = false;
            emit hydratedChanged(false);
        }
        return false;
    }
    bool any = false;
    for (const QString &sec : Defaults::instance().sections()) {
        if (!all.value(sec).isObject())
            continue;
        if (revOk && rev > 0)
            m_sectionRev[sec] = std::max(m_sectionRev.value(sec, 0), rev);
        const QVariantMap next = all.value(sec).toObject().toVariantMap();
        any |= applySectionDelta(sec, next, /*fullReplace=*/true);
    }
    const bool newlyHydrated = !m_hydrated;
    if (newlyHydrated) {
        m_hydrated = true;
        emit hydratedChanged(true);
    }
    if (any || newlyHydrated)
        emit changed();
    return true;
}

void TypedSettings::syncTypedSection(const QString &section)
{
    const QVariantMap vals = m_sections.value(section);
#define SYNC_TYPED(name, Pascal) \
    if (section == lerp::core::schema::Pascal::Section) { m_##name.applyMap(vals); return; }
    TYPED_SETTINGS_SECTIONS(SYNC_TYPED)
#undef SYNC_TYPED
}

#undef TYPED_SETTINGS_SECTIONS

QString TypedSettings::configHome() const { return m_configHome; }
QString TypedSettings::configPath() const { return m_configPath; }
bool TypedSettings::ready() const { return m_ready; }
bool TypedSettings::hydrated() const { return m_hydrated; }
int TypedSettings::schemaVersion() const { return Defaults::instance().schemaVersion(); }
SettingsAdminClient *TypedSettings::client() { return &m_client; }
const SettingsAdminClient *TypedSettings::client() const { return &m_client; }

QVariant TypedSettings::get(const QString &section, const QString &key) const
{
    return m_sections.value(section).value(key);
}

QVariantMap TypedSettings::sectionMap(const QString &section) const
{
    return m_sections.value(section);
}

bool TypedSettings::applySectionDelta(const QString &section, const QVariantMap &delta,
                                      bool fullReplace)
{
    if (!Defaults::instance().contains(section))
        return false;
    QVariantMap cur = m_sections.value(section);
    QStringList changedKeys;
    for (auto it = delta.cbegin(); it != delta.cend(); ++it) {
        if (!cur.contains(it.key()) || !variantsEqual(cur.value(it.key()), it.value())) {
            cur.insert(it.key(), it.value());
            changedKeys.append(it.key());
        }
    }
    if (fullReplace) {
        for (auto it = cur.begin(); it != cur.end(); ) {
            if (!delta.contains(it.key())) {
                changedKeys.append(it.key());
                it = cur.erase(it);
            } else {
                ++it;
            }
        }
    }
    if (changedKeys.isEmpty())
        return false;
    m_sections.insert(section, cur);
    syncTypedSection(section);
    emit sectionChanged(section);
    for (const QString &k : changedKeys)
        emit keyChanged(section, k);
    return true;
}

void TypedSettings::applyAppliedObject(const QJsonObject &applied,
                                       const QVariantMap &fallbackPatches,
                                       quint64 rev)
{
    bool any = false;
    if (!applied.isEmpty()) {
        for (auto it = applied.constBegin(); it != applied.constEnd(); ++it) {
            if (it.value().isObject()) {
                const QString sec = it.key();
                if (rev > 0)
                    m_sectionRev[sec] = std::max(m_sectionRev.value(sec, 0), rev);
                any |= applySectionDelta(sec, it.value().toObject().toVariantMap());
            }
        }
    } else {
        for (auto it = fallbackPatches.cbegin(); it != fallbackPatches.cend(); ++it) {
            const QString sec = it.key();
            if (rev > 0)
                m_sectionRev[sec] = std::max(m_sectionRev.value(sec, 0), rev);
            any |= applySectionDelta(sec, it.value().toMap());
        }
    }
    if (any)
        emit changed();
}

bool TypedSettings::set(const QString &section, const QString &key, const QVariant &value,
                        QString *errorOut)
{
    QJsonObject applied;
    quint64 rev = 0;
    if (!m_client.set(section, key, value, errorOut, &applied, &rev))
        return false;
    applyAppliedObject(applied, QVariantMap{{section, QVariantMap{{key, value}}}}, rev);
    return true;
}

bool TypedSettings::set(const QString &dottedKey, const QVariant &value, QString *errorOut)
{
    const int dot = dottedKey.indexOf(QLatin1Char('.'));
    if (dot <= 0 || dot + 1 >= dottedKey.size()) {
        if (errorOut)
            *errorOut = QStringLiteral("expected 'section.key' format, got '%1'").arg(dottedKey);
        return false;
    }
    return set(dottedKey.left(dot), dottedKey.mid(dot + 1), value, errorOut);
}

bool TypedSettings::patch(const QString &section, const QVariantMap &values, QString *errorOut)
{
    QJsonObject applied;
    quint64 rev = 0;
    if (!m_client.patch(section, values, errorOut, &applied, &rev))
        return false;
    applyAppliedObject(applied, QVariantMap{{section, values}}, rev);
    return true;
}

bool TypedSettings::patch(const QVariantMap &sectionPatches, QString *errorOut)
{
    return patchBatch(sectionPatches, errorOut);
}

bool TypedSettings::patchBatch(const QVariantMap &sectionPatches, QString *errorOut)
{
    QJsonObject applied;
    quint64 rev = 0;
    if (!m_client.patchBatch(sectionPatches, errorOut, &applied, &rev))
        return false;
    applyAppliedObject(applied, sectionPatches, rev);
    return true;
}

bool TypedSettings::reset(const QString &domain, const QString &key, QString *errorOut)
{
    quint64 rev = 0;
    if (!m_client.reset(domain, key, errorOut, &rev))
        return false;
    bool any = false;
    if (Defaults::instance().contains(domain)) {
        if (rev > 0)
            m_sectionRev[domain] = std::max(m_sectionRev.value(domain, 0), rev);
        bool domOk = false;
        const QVariantMap remote = m_client.getDomain(domain, &domOk);
        QVariantMap next;
        if (domOk && !remote.isEmpty()) {
            next = remote;
        } else if (key.isEmpty()) {
            next = Defaults::instance().section(domain);
        } else {
            next = m_sections.value(domain);
            const QVariantMap defs = Defaults::instance().section(domain);
            if (defs.contains(key))
                next.insert(key, defs.value(key));
        }
        any |= applySectionDelta(domain, next, /*fullReplace=*/true);

        // Immediately sync mirrored keys under `bar` when `appearance` or `system` resets.
        if (domain == lerp::core::schema::Appearance::Section) {
            QVariantMap barDelta;
            for (auto it = next.cbegin(); it != next.cend(); ++it) {
                if (ConfigStore::isVisualMirroredKey(it.key()))
                    barDelta.insert(it.key(), it.value());
            }
            if (!barDelta.isEmpty()) {
                if (rev > 0)
                    m_sectionRev[lerp::core::schema::Bar::Section] =
                        std::max(m_sectionRev.value(lerp::core::schema::Bar::Section, 0), rev);
                any |= applySectionDelta(lerp::core::schema::Bar::Section, barDelta);
            }
        } else if (domain == lerp::core::schema::System::Section
                   && (key.isEmpty() || key == QLatin1String("wallpaperCmd"))) {
            const QString wpCmdKey = QStringLiteral("wallpaperCmd");
            if (next.contains(wpCmdKey)) {
                if (rev > 0)
                    m_sectionRev[lerp::core::schema::Bar::Section] =
                        std::max(m_sectionRev.value(lerp::core::schema::Bar::Section, 0), rev);
                any |= applySectionDelta(lerp::core::schema::Bar::Section,
                                         QVariantMap{{wpCmdKey, next.value(wpCmdKey)}});
            }
        }
        if (any)
            emit changed();
    }
    return true;
}

bool TypedSettings::reload()
{
    return hydrateAllFromDaemon();
}

QVariantMap TypedSettings::defaults(const QString &section) const
{
    return Defaults::instance().section(section);
}

bool TypedSettings::isModified(const QString &section, const QString &key) const
{
    const QVariantMap defs = Defaults::instance().section(section);
    if (!defs.contains(key))
        return false;
    return !variantsEqual(m_sections.value(section).value(key), defs.value(key));
}

QStringList TypedSettings::modifiedKeys(const QString &section) const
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

QVariantMap TypedSettings::modifiedSummary() const
{
    QVariantMap out;
    for (const QString &sec : Defaults::instance().sections()) {
        const QStringList keys = modifiedKeys(sec);
        if (!keys.isEmpty())
            out.insert(sec, keys);
    }
    return out;
}

QVariantMap TypedSettings::forScreen(const QString &section, const QString &screenName)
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

bool TypedSettings::setForScreen(const QString &section, const QString &screenName,
                                 const QString &key, const QVariant &value,
                                 QString *errorOut)
{
    QVariant coerced;
    if (!m_client.setForScreen(section, screenName, key, value, errorOut, &coerced))
        return false;
    const QVariant canonical = coerced.isValid() ? coerced : value;
    if (canonical.isValid() && !canonical.isNull())
        m_screenOverrides[screenName][section].insert(key, canonical);
    else
        m_screenOverrides[screenName][section].remove(key);
    emit monitorOverrideChanged(section, screenName, key, canonical);
    emit sectionChanged(section);
    emit changed();
    return true;
}

QStringList TypedSettings::globalOnly(const QString &section) const
{
    return Schema::instance().globalOnlyKeys(section);
}

} // namespace SettingsCore
