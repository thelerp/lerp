#include <QtTest>

#include "Defaults.h"
#include "Schema.h"
#include "TypedSettings.h"
#include "TypedSettingsSections.h"

#include "TestSupport.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>

#include <type_traits>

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
    void schemaGlassBoolAndIntegerCoercion();
    void typedSectionsMatchDefaults();
    void typedSectionApplyMapEmitsOnlyChangedKey();
    void settingReentrancyUnobserveAndTwoPhaseNotify();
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

    TypedSettings store;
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

void TestDefaults::schemaGlassBoolAndIntegerCoercion()
{
    const Schema &schema = Schema::instance();

    // Regression: glass.enabled must NEVER coerce "false", 0, or invalid strings to true.
    const Schema::Result sFalse = schema.coerce(
        QStringLiteral("glass"), QStringLiteral("enabled"), QStringLiteral("false"), true);
    QVERIFY(sFalse.ok);
    QCOMPARE(sFalse.value.toBool(), false);

    const Schema::Result nZero = schema.coerce(
        QStringLiteral("glass"), QStringLiteral("enabled"), 0, true);
    QVERIFY(nZero.ok);
    QCOMPARE(nZero.value.toBool(), false);

    const Schema::Result invalid = schema.coerce(
        QStringLiteral("glass"), QStringLiteral("enabled"), QStringLiteral("bogus"), true);
    QVERIFY(!invalid.ok);

    // Explicit integer coercion: bar.barHeight rounds 28.5 -> int(29).
    const Schema::Result intRes = schema.coerce(
        QStringLiteral("bar"), QStringLiteral("barHeight"), 28.5, 28);
    QVERIFY(intRes.ok);
    QVERIFY(intRes.normalized);
    QCOMPARE(intRes.value.typeId(), QMetaType::Int);
    QCOMPARE(intRes.value.toInt(), 29);

    // String array validation rejects non-string elements.
    const Schema::Result badArr = schema.coerce(
        QStringLiteral("spotlight"), QStringLiteral("emojiRecent"),
        QVariantList{QStringLiteral("ok"), 42}, QVariantList{});
    QVERIFY(!badArr.ok);

    const Schema::Result goodArr = schema.coerce(
        QStringLiteral("plugins"), QStringLiteral("trustedClones"),
        QVariantList{QStringLiteral("com.example.clone")}, QVariantList{});
    QVERIFY(goodArr.ok);
    QCOMPARE(goodArr.value.toList().size(), 1);
}

void TestDefaults::typedSectionsMatchDefaults()
{
    QCOMPARE(kTypedSettingsSectionCount, 14);
    QCOMPARE(kTypedSettingsKeyCount, 243);

    static_assert(std::is_same_v<decltype(DockSettingsSection::pinnedFolders)::ValueType, QStringList>);
    static_assert(std::is_same_v<decltype(PluginsSettingsSection::enabled)::ValueType, QStringList>);
    static_assert(std::is_same_v<decltype(PluginsSettingsSection::disabled)::ValueType, QStringList>);
    static_assert(std::is_same_v<decltype(PluginsSettingsSection::trustedClones)::ValueType, QStringList>);
    static_assert(std::is_same_v<decltype(TitlebarsSettingsSection::hidden)::ValueType, QStringList>);
    static_assert(std::is_same_v<decltype(TitlebarsSettingsSection::forced)::ValueType, QStringList>);
    static_assert(std::is_same_v<decltype(BarSettingsSection::wallpaperFavs)::ValueType, QStringList>);
    static_assert(std::is_same_v<decltype(BarSettingsSection::barTrayOrder)::ValueType, QStringList>);
    static_assert(std::is_same_v<decltype(BarSettingsSection::barTrayHidden)::ValueType, QStringList>);
    static_assert(std::is_same_v<decltype(NotificationsSettingsSection::mutedApps)::ValueType, QStringList>);
    static_assert(std::is_same_v<decltype(SpotlightSettingsSection::emojiRecent)::ValueType, QStringList>);
    static_assert(std::is_same_v<decltype(SpotlightSettingsSection::searchLocations)::ValueType, QStringList>);
    static_assert(std::is_same_v<decltype(SpotlightSettingsSection::providerOrder)::ValueType, QStringList>);
    static_assert(std::is_same_v<decltype(BarSettingsSection::barHeight)::ValueType, int>);

    static_assert(!std::is_base_of_v<QObject, AppearanceSettingsSection>);
    static_assert(!std::is_base_of_v<QObject, GlassSettingsSection>);
    static_assert(!std::is_base_of_v<QObject, BarSettingsSection>);
    static_assert(!std::is_base_of_v<QObject, DockSettingsSection>);
    static_assert(!std::is_base_of_v<QObject, WidgetsSettingsSection>);
    static_assert(!std::is_base_of_v<QObject, TokensSettingsSection>);
    static_assert(!std::is_base_of_v<QObject, PluginsSettingsSection>);
    static_assert(!std::is_base_of_v<QObject, TitlebarsSettingsSection>);
    static_assert(!std::is_base_of_v<QObject, InputSettingsSection>);
    static_assert(!std::is_base_of_v<QObject, PowerSettingsSection>);
    static_assert(!std::is_base_of_v<QObject, NotificationsSettingsSection>);
    static_assert(!std::is_base_of_v<QObject, SpotlightSettingsSection>);
    static_assert(!std::is_base_of_v<QObject, SystemSettingsSection>);
    static_assert(!std::is_base_of_v<QObject, AccessibilitySettingsSection>);

    StoreFixture fixture;
    QVERIFY(fixture.isValid());

    TypedSettings store;

    // Verify compile-time typed getters across each generated C++ value kind.
    const QVariantMap barDef = Defaults::instance().section(QStringLiteral("bar"));
    QCOMPARE(store.bar().barHeight.get(), barDef.value(QStringLiteral("barHeight")).toInt());
    QCOMPARE(store.bar().barHeight(), barDef.value(QStringLiteral("barHeight")).toInt());
    QCOMPARE(store.bar().barEnabled.get(), barDef.value(QStringLiteral("barEnabled")).toBool());
    QCOMPARE(store.bar().profile.get(), barDef.value(QStringLiteral("profile")).toString());
    QCOMPARE(store.bar().uiScaleManual.get(), barDef.value(QStringLiteral("uiScaleManual")).toDouble());
    QCOMPARE(store.bar().barWidgets.get().size(),
             barDef.value(QStringLiteral("barWidgets")).toList().size());

    // Metadata pointers & zero eager observer allocations.
    QCOMPARE(store.bar().barHeight.owner(), &store);
    QCOMPARE(store.bar().barHeight.sectionName(), u"bar");
    QCOMPARE(store.bar().barHeight.keyName(), u"barHeight");
    QVERIFY(!store.bar().barHeight.hasObservers());
    QVERIFY(!store.appearance().darkMode.hasObservers());
    QVERIFY(!store.glass().opacity.hasObservers());
    QVERIFY(!store.dock().iconSize.hasObservers());
    QVERIFY(!store.tokens().space.hasObservers());

    // Cross-check representative defaults across all 14 sections.
    QCOMPARE(store.appearance().darkMode.get(),
             Defaults::instance().section(QStringLiteral("appearance")).value(QStringLiteral("darkMode")).toBool());
    QCOMPARE(store.glass().opacity.get(),
             Defaults::instance().section(QStringLiteral("glass")).value(QStringLiteral("opacity")).toDouble());
    QCOMPARE(store.dock().iconSize.get(),
             Defaults::instance().section(QStringLiteral("dock")).value(QStringLiteral("iconSize")).toInt());
    QCOMPARE(store.widgets().tempUnit.get(),
             Defaults::instance().section(QStringLiteral("widgets")).value(QStringLiteral("tempUnit")).toString());
    QCOMPARE(store.tokens().space.get(),
             Defaults::instance().section(QStringLiteral("tokens")).value(QStringLiteral("space")).toMap());
    QCOMPARE(store.plugins().theme.get(),
             Defaults::instance().section(QStringLiteral("plugins")).value(QStringLiteral("theme")).toString());
    QCOMPARE(store.titlebars().hidden.get(), QStringList{});
    QCOMPARE(store.plugins().trustedClones.get(), QStringList{});
    QCOMPARE(store.input().kbRepeatRate.get(),
             Defaults::instance().section(QStringLiteral("input")).value(QStringLiteral("kbRepeatRate")).toInt());
    QCOMPARE(store.power().idleLockMinutes.get(),
             Defaults::instance().section(QStringLiteral("power")).value(QStringLiteral("idleLockMinutes")).toInt());
    QCOMPARE(store.notifications().notificationsEnabled.get(),
             Defaults::instance().section(QStringLiteral("notifications")).value(QStringLiteral("notificationsEnabled")).toBool());
    QCOMPARE(store.spotlight().spotlightEnabled.get(),
             Defaults::instance().section(QStringLiteral("spotlight")).value(QStringLiteral("spotlightEnabled")).toBool());
    QCOMPARE(store.system().nightTemp.get(),
             Defaults::instance().section(QStringLiteral("system")).value(QStringLiteral("nightTemp")).toInt());
    QCOMPARE(store.accessibility().zoomKbd.get(),
             Defaults::instance().section(QStringLiteral("accessibility")).value(QStringLiteral("zoomKbd")).toBool());
}

void TestDefaults::typedSectionApplyMapEmitsOnlyChangedKey()
{
    QObject obsCtx;

    BarSettingsSection bar;
    QVERIFY(!bar.barHeight.hasObservers());
    int barHeightCount = 0;
    int showTrayCount = 0;
    int profileCount = 0;
    int widgetsCount = 0;
    int scaleCount = 0;
    const auto bhId = bar.barHeight.observe(&obsCtx, [&barHeightCount](const int &) { ++barHeightCount; });
    bar.showTray.observe(&obsCtx, [&showTrayCount]() { ++showTrayCount; });
    bar.profile.observe(&obsCtx, [&profileCount]() { ++profileCount; });
    bar.barWidgets.observe(&obsCtx, [&widgetsCount]() { ++widgetsCount; });
    bar.uiScaleManual.observe(&obsCtx, [&scaleCount]() { ++scaleCount; });
    QVERIFY(bar.barHeight.hasObservers());

    QVariantMap barMap = Defaults::instance().section(QStringLiteral("bar"));
    bar.applyMap(barMap);
    QCOMPARE(barHeightCount, 0);
    QCOMPARE(showTrayCount, 0);
    QCOMPARE(profileCount, 0);
    QCOMPARE(widgetsCount, 0);
    QCOMPARE(scaleCount, 0);

    barMap.insert(QStringLiteral("barHeight"), 36);
    bar.applyMap(barMap);
    QCOMPARE(bar.barHeight.get(), 36);
    QCOMPARE(barHeightCount, 1);
    QCOMPARE(showTrayCount, 0);
    QCOMPARE(profileCount, 0);
    QCOMPARE(widgetsCount, 0);
    QCOMPARE(scaleCount, 0);

    // JSON round-trip double(36.0) equals int(36) and must not re-emit.
    barMap.insert(QStringLiteral("barHeight"), 36.0);
    bar.applyMap(barMap);
    QCOMPARE(barHeightCount, 1);

    barMap.insert(QStringLiteral("showTray"), false);
    bar.applyMap(barMap);
    QCOMPARE(bar.showTray.get(), false);
    QCOMPARE(barHeightCount, 1);
    QCOMPARE(showTrayCount, 1);
    QCOMPARE(profileCount, 0);
    QCOMPARE(widgetsCount, 0);
    QCOMPARE(scaleCount, 0);

    bar.barHeight.unobserve(bhId);
    QVERIFY(!bar.barHeight.hasObservers());
    barMap.insert(QStringLiteral("barHeight"), 42);
    bar.applyMap(barMap);
    QCOMPARE(bar.barHeight.get(), 42);
    QCOMPARE(barHeightCount, 1);

    GlassSettingsSection glass;
    int opacityCount = 0;
    int blurCount = 0;
    int enabledCount = 0;
    int styleCount = 0;
    glass.opacity.observe(&obsCtx, [&opacityCount]() { ++opacityCount; });
    glass.blur.observe(&obsCtx, [&blurCount]() { ++blurCount; });
    glass.enabled.observe(&obsCtx, [&enabledCount]() { ++enabledCount; });
    glass.style.observe(&obsCtx, [&styleCount]() { ++styleCount; });

    QVariantMap glassMap = Defaults::instance().section(QStringLiteral("glass"));
    glassMap.insert(QStringLiteral("opacity"), 0.75);
    glass.applyMap(glassMap);
    QCOMPARE(glass.opacity.get(), 0.75);
    QCOMPARE(opacityCount, 1);
    QCOMPARE(blurCount, 0);
    QCOMPARE(enabledCount, 0);
    QCOMPARE(styleCount, 0);

    DockSettingsSection dock;
    int iconSizeCount = 0;
    int hideModeCount = 0;
    int magCount = 0;
    dock.iconSize.observe(&obsCtx, [&iconSizeCount]() { ++iconSizeCount; });
    dock.hideMode.observe(&obsCtx, [&hideModeCount]() { ++hideModeCount; });
    dock.magnification.observe(&obsCtx, [&magCount]() { ++magCount; });

    QVariantMap dockMap = Defaults::instance().section(QStringLiteral("dock"));
    dockMap.insert(QStringLiteral("iconSize"), 64);
    dock.applyMap(dockMap);
    QCOMPARE(dock.iconSize.get(), 64);
    QCOMPARE(iconSizeCount, 1);
    QCOMPARE(hideModeCount, 0);
    QCOMPARE(magCount, 0);

    TokensSettingsSection tokens;
    int spaceCount = 0;
    int radiusCount = 0;
    tokens.space.observe(&obsCtx, [&spaceCount]() { ++spaceCount; });
    tokens.radius.observe(&obsCtx, [&radiusCount]() { ++radiusCount; });

    QVariantMap tokensMap = Defaults::instance().section(QStringLiteral("tokens"));
    tokens.applyMap(tokensMap);
    QCOMPARE(spaceCount, 0);
    QCOMPARE(radiusCount, 0);

    QVariantMap spaceMap = tokensMap.value(QStringLiteral("space")).toMap();
    spaceMap.insert(QStringLiteral("md"), 16);
    tokensMap.insert(QStringLiteral("space"), spaceMap);
    tokens.applyMap(tokensMap);
    QCOMPARE(tokens.space.get().value(QStringLiteral("md")).toInt(), 16);
    QCOMPARE(spaceCount, 1);
    QCOMPARE(radiusCount, 0);
}

void TestDefaults::settingReentrancyUnobserveAndTwoPhaseNotify()
{
    // 1) Reentrant write aborts stale outer dispatch.
    Setting<int> s(nullptr, u"bar", u"barHeight", 28);
    QObject ctx;
    QList<int> seen1;
    QList<int> seen2;
    s.observe(&ctx, [&](const int &v) {
        seen1.append(v);
        if (v == 30)
            s.syncValue(40, true);
    });
    s.observe(&ctx, [&](const int &v) {
        seen2.append(v);
    });
    QVERIFY(s.syncValue(30, true));
    // Outer dispatch for 30 must abort before calling observer 2 with stale value 30.
    QCOMPARE(seen1, (QList<int>{30, 40}));
    QCOMPARE(seen2, (QList<int>{40}));

    // 2) unobserve() during dispatch prevents the unobserved callback from firing.
    Setting<int> s2(nullptr, u"bar", u"barHeight", 28);
    int obs2Calls = 0;
    std::uint64_t obs2Id = 0;
    s2.observe(&ctx, [&](const int &) {
        s2.unobserve(obs2Id);
    });
    obs2Id = s2.observe(&ctx, [&](const int &) {
        ++obs2Calls;
    });
    QVERIFY(s2.syncValue(32, true));
    QCOMPARE(obs2Calls, 0);

    // 3) unobserve() disconnects destroyed signal so destroying temp context later is a clean no-op.
    Setting<int> s3(nullptr, u"bar", u"barHeight", 28);
    std::uint64_t tempId = 0;
    {
        auto tempCtx = std::make_unique<QObject>();
        tempId = s3.observe(tempCtx.get(), [](const int &) {});
        QVERIFY(s3.hasObservers());
        s3.unobserve(tempId);
        QVERIFY(!s3.hasObservers());
        // Add another observer and destroy tempCtx without crashing or affecting new observer.
        const auto liveId = s3.observe(&ctx, [](const int &) {});
        tempCtx.reset();
        QVERIFY(s3.hasObservers());
        s3.unobserve(liveId);
    }

    // 4) Two-phase stage-then-notify in generated applyMap():
    //    When barHeight observer fires, showTray already holds the newly staged value.
    //    And if barHeight observer mutates staged showTray, the outer loop does NOT double-notify showTray.
    BarSettingsSection bar;
    bool sawStagedTray = false;
    int trayNotifyCount = 0;
    bar.barHeight.observe(&ctx, [&](const int &) {
        sawStagedTray = (bar.showTray.get() == false);
        bar.showTray.syncValue(true, true);
    });
    bar.showTray.observe(&ctx, [&](const bool &) {
        ++trayNotifyCount;
    });
    QVariantMap patch = Defaults::instance().section(QStringLiteral("bar"));
    patch.insert(QStringLiteral("barHeight"), 36);
    patch.insert(QStringLiteral("showTray"), false);
    bar.applyMap(patch);
    QVERIFY(sawStagedTray);
    QCOMPARE(bar.showTray.get(), true);
    QCOMPARE(trayNotifyCount, 1);

    // 5) Destroying TypedSettings inside a Setting<T> observer callback must not UAF
    //    even when a second observer follows in the same notifyObservers() snapshot.
    {
        StoreFixture fixture;
        QVERIFY(fixture.isValid());
        auto ts = std::make_unique<TypedSettings>();
        QVERIFY(ts->ready());
        int firstCalls = 0;
        int secondCalls = 0;
        ts->bar().barHeight.observe(&ctx, [&](const int &) {
            ++firstCalls;
            ts.reset();
        });
        ts->bar().barHeight.observe(&ctx, [&](const int &) {
            ++secondCalls;
        });
        QVERIFY(ts->bar().barHeight.syncValue(40, true));
        QCOMPARE(ts.get(), nullptr);
        QCOMPARE(firstCalls, 1);
        // Second observer may fire with copied local value; no UAF in checking list->revision.
        QCOMPARE(secondCalls, 1);
    }
}

QTEST_GUILESS_MAIN(TestDefaults)

#include "tst_defaults.moc"
