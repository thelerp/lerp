#include <QtTest>

#include "Defaults.h"
#include "Schema.h"
#include "SettingsStore.h"
#include "TypedSettingsSections.h"

#include "TestSupport.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QMetaProperty>
#include <QSignalSpy>

using namespace SettingsCore;

namespace {

QJsonObject loadJsonFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QJsonParseError error;
    const QJsonDocument document =
        QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError)
        return {};
    return document.object();
}

void compareMaps(const QVariantMap &values,
                 const QJsonObject &json, const QString &prefix)
{
    QCOMPARE(values.keys().size(), json.keys().size());
    for (auto it = json.begin(); it != json.end(); ++it) {
        const QString path = prefix.isEmpty() ? it.key()
                                              : prefix + QLatin1Char('.') + it.key();
        QVERIFY2(values.contains(it.key()), qPrintable(QStringLiteral("missing ") + path));
        const QVariant value = values.value(it.key());
        QCOMPARE(variantTypeName(value), jsonTypeName(it.value()));
        if (it.value().isObject()) {
            compareMaps(value.toMap(), it.value().toObject(), path);
        } else if (it.value().isArray()) {
            QCOMPARE(value.toList().size(), it.value().toArray().size());
        } else {
            QCOMPARE(QJsonValue::fromVariant(value), it.value());
        }
    }
}

} // namespace

class TestDefaults : public QObject
{
    Q_OBJECT

private slots:
    void schemaVersionMatchesArtifact();
    void sectionsMatchArtifact();
    void everyKeyAndTypeMatchesArtifact();
    void canonicalValuesAreStable();
    void accessorMatchesArtifact();
    void schemaKnowsEveryDefaultKey();
    void typedSectionsMatchDefaults();
    void typedSectionApplyMapEmitsOnlyChangedKey();
};

void TestDefaults::schemaVersionMatchesArtifact()
{
    const QJsonObject root =
        loadJsonFile(QStringLiteral(SETTINGSCORE_SCHEMA_DIR "/defaults.json"));
    QVERIFY(!root.isEmpty());
    QCOMPARE(root.value(QStringLiteral("schemaVersion")).toInt(), 1);
    const QJsonObject schemaRoot =
        loadJsonFile(QStringLiteral(SETTINGSCORE_SCHEMA_DIR "/schema.json"));
    QCOMPARE(schemaRoot.value(QStringLiteral("schemaVersion")).toInt(), 1);
    QCOMPARE(Defaults::instance().schemaVersion(), 1);
    QCOMPARE(Defaults::instance().schemaVersion(),
             root.value(QStringLiteral("schemaVersion")).toInt());
}

void TestDefaults::sectionsMatchArtifact()
{
    const QJsonObject root =
        loadJsonFile(QStringLiteral(SETTINGSCORE_SCHEMA_DIR "/defaults.json"));
    const QJsonObject defaults =
        root.value(QStringLiteral("defaults")).toObject();
    QCOMPARE(Defaults::instance().sections(), defaults.keys());
    QCOMPARE(Defaults::instance().sections().size(), 14);
    QVERIFY(Defaults::instance().contains(QStringLiteral("accessibility")));
    QVERIFY(Defaults::instance().contains(QStringLiteral("glass")));
    QVERIFY(Defaults::instance().contains(QStringLiteral("titlebars")));
    QVERIFY(Defaults::instance().contains(QStringLiteral("input")));
    QVERIFY(Defaults::instance().contains(QStringLiteral("power")));
    QVERIFY(Defaults::instance().contains(QStringLiteral("notifications")));
    QVERIFY(Defaults::instance().contains(QStringLiteral("spotlight")));
    QVERIFY(Defaults::instance().contains(QStringLiteral("system")));
    QVERIFY(!Defaults::instance().contains(QStringLiteral("migrations")));
}

void TestDefaults::everyKeyAndTypeMatchesArtifact()
{
    const QJsonObject root =
        loadJsonFile(QStringLiteral(SETTINGSCORE_SCHEMA_DIR "/defaults.json"));
    const QJsonObject defaults =
        root.value(QStringLiteral("defaults")).toObject();

    for (auto sectionIt = defaults.begin(); sectionIt != defaults.end();
         ++sectionIt) {
        const QVariantMap values =
            Defaults::instance().section(sectionIt.key());
        QVERIFY2(!values.isEmpty(),
                 qPrintable(QStringLiteral("empty section ")
                            + sectionIt.key()));
        compareMaps(values, sectionIt.value().toObject(),
                    sectionIt.key());
    }
}

void TestDefaults::canonicalValuesAreStable()
{
    const QVariantMap glass = Defaults::instance().section(QStringLiteral("glass"));
    QCOMPARE(glass.value(QStringLiteral("enabled")).toBool(), true);
    QCOMPARE(glass.value(QStringLiteral("style")).toString(),
             QStringLiteral("liquid"));
    QCOMPARE(glass.value(QStringLiteral("blurEnabled")).toBool(), true);
    QCOMPARE(glass.value(QStringLiteral("opacity")).toDouble(), 0.42);

    const QVariantMap bar = Defaults::instance().section(QStringLiteral("bar"));
    QCOMPARE(bar.value(QStringLiteral("barHeight")).toInt(), 28);
    QCOMPARE(bar.value(QStringLiteral("profile")).toString(),
             QStringLiteral("full"));
    QVERIFY(!bar.contains(QStringLiteral("appUsage")));
    QVERIFY(!bar.contains(QStringLiteral("notifDnd")));
    QVERIFY(!bar.contains(QStringLiteral("idleLockMinutes")));
    QVERIFY(!bar.contains(QStringLiteral("kbRepeatRate")));
    QVERIFY(!bar.contains(QStringLiteral("spotlightApps")));
    QVERIFY(!bar.contains(QStringLiteral("gamingMode")));

    const QVariantMap input = Defaults::instance().section(QStringLiteral("input"));
    QCOMPARE(input.value(QStringLiteral("kbRepeatRate")).toInt(), 35);
    QCOMPARE(input.value(QStringLiteral("tpNatural")).toBool(), true);

    const QVariantMap power = Defaults::instance().section(QStringLiteral("power"));
    QCOMPARE(power.value(QStringLiteral("idleLockMinutes")).toInt(), 10);
    QCOMPARE(power.value(QStringLiteral("idleBlankMinutes")).toInt(), 20);
    QCOMPARE(power.value(QStringLiteral("idleSuspendMinutes")).toInt(), 0);
    QCOMPARE(power.value(QStringLiteral("keepAwake")).toBool(), false);

    const QVariantMap notifications =
        Defaults::instance().section(QStringLiteral("notifications"));
    QCOMPARE(notifications.value(QStringLiteral("notificationsEnabled")).toBool(), true);
    QCOMPARE(notifications.value(QStringLiteral("notifDnd")).toBool(), false);

    const QVariantMap spotlight =
        Defaults::instance().section(QStringLiteral("spotlight"));
    QCOMPARE(spotlight.value(QStringLiteral("spotlightEnabled")).toBool(), true);
    QCOMPARE(spotlight.value(QStringLiteral("clipHistory")).toBool(), true);

    const QVariantMap system = Defaults::instance().section(QStringLiteral("system"));
    QCOMPARE(system.value(QStringLiteral("centerNewWindows")).toBool(), true);
    QCOMPARE(system.value(QStringLiteral("nightTemp")).toInt(), 4000);
    QCOMPARE(system.value(QStringLiteral("uiSounds")).toBool(), true);

    const QVariantMap dock = Defaults::instance().section(QStringLiteral("dock"));
    QCOMPARE(dock.value(QStringLiteral("iconSize")).toInt(), 52);
    QCOMPARE(dock.value(QStringLiteral("hideMode")).toString(),
             QStringLiteral("smart"));

    const QVariantMap widgets =
        Defaults::instance().section(QStringLiteral("widgets"));
    QCOMPARE(widgets.value(QStringLiteral("tempUnit")).toString(),
             QStringLiteral("C"));
    QCOMPARE(widgets.value(QStringLiteral("widgetScale")).toDouble(), 1.0);

    const QVariantMap plugins =
        Defaults::instance().section(QStringLiteral("plugins"));
    QCOMPARE(plugins.value(QStringLiteral("theme")).toString(), QString());

    const QVariantMap titlebars =
        Defaults::instance().section(QStringLiteral("titlebars"));
    QVERIFY(titlebars.value(QStringLiteral("hidden")).toList().isEmpty());
    QVERIFY(titlebars.value(QStringLiteral("forced")).toList().isEmpty());

    const QVariantMap tokens = Defaults::instance().section(QStringLiteral("tokens"));
    QCOMPARE(tokens.value(QStringLiteral("space")).toMap()
                 .value(QStringLiteral("xs"))
                 .toInt(),
             4);
}

void TestDefaults::accessorMatchesArtifact()
{
    StoreFixture fixture;
    QVERIFY(fixture.isValid());

    SettingsStore store;
    for (const QString &section : Defaults::instance().sections()) {
        const QVariantMap expected = Defaults::instance().section(section);
        QCOMPARE(store.defaults(section), expected);
    }
    QVERIFY(store.defaults(QStringLiteral("nope")).isEmpty());
    QCOMPARE(store.schemaVersion(), 1);
}

void TestDefaults::schemaKnowsEveryDefaultKey()
{
    for (const QString &section : Defaults::instance().sections()) {
        const QVariantMap defaults = Defaults::instance().section(section);
        for (auto it = defaults.begin(); it != defaults.end(); ++it) {
            QVERIFY2(Schema::instance().knows(section, it.key()),
                     qPrintable(QStringLiteral("schema.json misses ")
                                + section + QLatin1Char('.') + it.key()));
        }
    }
}

void TestDefaults::typedSectionsMatchDefaults()
{
    QCOMPARE(kTypedSettingsSectionCount, 14);
    QCOMPARE(kTypedSettingsKeyCount, 200);

    StoreFixture fixture;
    QVERIFY(fixture.isValid());

    SettingsStore store;

    // Verify compile-time typed getters across each generated C++ value kind.
    const QVariantMap barDef = Defaults::instance().section(QStringLiteral("bar"));
    QCOMPARE(store.barTyped()->barHeight(), barDef.value(QStringLiteral("barHeight")).toInt());
    QCOMPARE(store.barTyped()->barEnabled(), barDef.value(QStringLiteral("barEnabled")).toBool());
    QCOMPARE(store.barTyped()->profile(), barDef.value(QStringLiteral("profile")).toString());
    QCOMPARE(store.barTyped()->uiScaleManual(), barDef.value(QStringLiteral("uiScaleManual")).toDouble());
    QCOMPARE(store.barTyped()->barWidgets().size(),
             barDef.value(QStringLiteral("barWidgets")).toList().size());

    const QList<QPair<QString, QObject *>> allSections = {
        {QStringLiteral("appearance"), store.appearanceTyped()},
        {QStringLiteral("glass"), store.glassTyped()},
        {QStringLiteral("bar"), store.barTyped()},
        {QStringLiteral("dock"), store.dockTyped()},
        {QStringLiteral("widgets"), store.widgetsTyped()},
        {QStringLiteral("tokens"), store.tokensTyped()},
        {QStringLiteral("plugins"), store.pluginsTyped()},
        {QStringLiteral("titlebars"), store.titlebarsTyped()},
        {QStringLiteral("input"), store.inputTyped()},
        {QStringLiteral("power"), store.powerTyped()},
        {QStringLiteral("notifications"), store.notificationsTyped()},
        {QStringLiteral("spotlight"), store.spotlightTyped()},
        {QStringLiteral("system"), store.systemTyped()},
        {QStringLiteral("accessibility"), store.accessibilityTyped()},
    };

    int totalCheckedKeys = 0;
    for (const auto &entry : allSections) {
        QVERIFY2(entry.second != nullptr, qPrintable(entry.first));
        const QVariantMap defs = Defaults::instance().section(entry.first);
        const QMetaObject *mo = entry.second->metaObject();
        for (auto it = defs.cbegin(); it != defs.cend(); ++it) {
            const int propIdx = mo->indexOfProperty(it.key().toUtf8().constData());
            QVERIFY2(propIdx >= 0,
                     qPrintable(QStringLiteral("missing typed Q_PROPERTY ")
                                + entry.first + QLatin1Char('.') + it.key()));
            const QMetaProperty prop = mo->property(propIdx);
            QVERIFY2(prop.hasNotifySignal(),
                     qPrintable(QStringLiteral("missing NOTIFY on ")
                                + entry.first + QLatin1Char('.') + it.key()));
            QCOMPARE(QJsonValue::fromVariant(prop.read(entry.second)), QJsonValue::fromVariant(it.value()));
            ++totalCheckedKeys;
        }
    }
    QCOMPARE(totalCheckedKeys, kTypedSettingsKeyCount);
}

void TestDefaults::typedSectionApplyMapEmitsOnlyChangedKey()
{
    BarSettingsSection bar;
    QSignalSpy barHeightSpy(&bar, &BarSettingsSection::barHeightChanged);
    QSignalSpy showTraySpy(&bar, &BarSettingsSection::showTrayChanged);
    QSignalSpy profileSpy(&bar, &BarSettingsSection::profileChanged);
    QSignalSpy widgetsSpy(&bar, &BarSettingsSection::barWidgetsChanged);
    QSignalSpy scaleSpy(&bar, &BarSettingsSection::uiScaleManualChanged);

    QVariantMap barMap = Defaults::instance().section(QStringLiteral("bar"));
    bar.applyMap(barMap);
    QCOMPARE(barHeightSpy.count(), 0);
    QCOMPARE(showTraySpy.count(), 0);
    QCOMPARE(profileSpy.count(), 0);
    QCOMPARE(widgetsSpy.count(), 0);
    QCOMPARE(scaleSpy.count(), 0);

    barMap.insert(QStringLiteral("barHeight"), 36);
    bar.applyMap(barMap);
    QCOMPARE(bar.barHeight(), 36);
    QCOMPARE(barHeightSpy.count(), 1);
    QCOMPARE(showTraySpy.count(), 0);
    QCOMPARE(profileSpy.count(), 0);
    QCOMPARE(widgetsSpy.count(), 0);
    QCOMPARE(scaleSpy.count(), 0);

    // JSON round-trip double(36.0) equals int(36) and must not re-emit.
    barMap.insert(QStringLiteral("barHeight"), 36.0);
    bar.applyMap(barMap);
    QCOMPARE(barHeightSpy.count(), 1);

    barMap.insert(QStringLiteral("showTray"), false);
    bar.applyMap(barMap);
    QCOMPARE(bar.showTray(), false);
    QCOMPARE(barHeightSpy.count(), 1);
    QCOMPARE(showTraySpy.count(), 1);
    QCOMPARE(profileSpy.count(), 0);
    QCOMPARE(widgetsSpy.count(), 0);
    QCOMPARE(scaleSpy.count(), 0);

    GlassSettingsSection glass;
    QSignalSpy opacitySpy(&glass, &GlassSettingsSection::opacityChanged);
    QSignalSpy blurSpy(&glass, &GlassSettingsSection::blurChanged);
    QSignalSpy enabledSpy(&glass, &GlassSettingsSection::enabledChanged);
    QSignalSpy styleSpy(&glass, &GlassSettingsSection::styleChanged);

    QVariantMap glassMap = Defaults::instance().section(QStringLiteral("glass"));
    glassMap.insert(QStringLiteral("opacity"), 0.75);
    glass.applyMap(glassMap);
    QCOMPARE(glass.opacity(), 0.75);
    QCOMPARE(opacitySpy.count(), 1);
    QCOMPARE(blurSpy.count(), 0);
    QCOMPARE(enabledSpy.count(), 0);
    QCOMPARE(styleSpy.count(), 0);

    DockSettingsSection dock;
    QSignalSpy iconSizeSpy(&dock, &DockSettingsSection::iconSizeChanged);
    QSignalSpy hideModeSpy(&dock, &DockSettingsSection::hideModeChanged);
    QSignalSpy magSpy(&dock, &DockSettingsSection::magnificationChanged);

    QVariantMap dockMap = Defaults::instance().section(QStringLiteral("dock"));
    dockMap.insert(QStringLiteral("iconSize"), 64);
    dock.applyMap(dockMap);
    QCOMPARE(dock.iconSize(), 64);
    QCOMPARE(iconSizeSpy.count(), 1);
    QCOMPARE(hideModeSpy.count(), 0);
    QCOMPARE(magSpy.count(), 0);

    TokensSettingsSection tokens;
    QSignalSpy spaceSpy(&tokens, &TokensSettingsSection::spaceChanged);
    QSignalSpy radiusSpy(&tokens, &TokensSettingsSection::radiusChanged);

    QVariantMap tokensMap = Defaults::instance().section(QStringLiteral("tokens"));
    tokens.applyMap(tokensMap);
    QCOMPARE(spaceSpy.count(), 0);
    QCOMPARE(radiusSpy.count(), 0);

    QVariantMap spaceMap = tokensMap.value(QStringLiteral("space")).toMap();
    spaceMap.insert(QStringLiteral("md"), 16);
    tokensMap.insert(QStringLiteral("space"), spaceMap);
    tokens.applyMap(tokensMap);
    QCOMPARE(tokens.space().value(QStringLiteral("md")).toInt(), 16);
    QCOMPARE(spaceSpy.count(), 1);
    QCOMPARE(radiusSpy.count(), 0);
}

QTEST_GUILESS_MAIN(TestDefaults)

#include "tst_defaults.moc"
