#include <QtTest>

#include <QDir>
#include <QFile>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QScopedPointer>
#include <QTemporaryDir>

#include "TestSupport.h"

// The C++ overlay tests in tst_overlays cover the store. This test covers the
// QML consumer side: a real QML object loads services/Settings.qml and reads
// forScreen()/setForScreen(), including metadata, per-screen isolation,
// global-only forwarding and reset.
class TestOverlayQml : public QObject
{
    Q_OBJECT

private slots:
    void consumerReadsAndWritesPerScreen();
};

QString qmlImportPath()
{
    return qEnvironmentVariable("SETTINGSCORE_QML_IMPORT_PATH",
                                QStringLiteral(SETTINGSCORE_QML_DIR));
}

void TestOverlayQml::consumerReadsAndWritesPerScreen()
{
    if (!QFile::exists(QStringLiteral(SETTINGSCORE_FACADE_FILE)))
        QSKIP("services/Settings.qml is not present in this source tree");
    if (!QFile::exists(QStringLiteral(SETTINGSCORE_OVERLAY_CONSUMER)))
        QSKIP("overlay-consumer.qml is not present in this source tree");

    StoreFixture fixture;
    QVERIFY(fixture.isValid());

    QTemporaryDir moduleRoot;
    QVERIFY(moduleRoot.isValid());
    QVERIFY(QDir().mkpath(moduleRoot.path() + QStringLiteral("/Probe")));
    QVERIFY(QFile::copy(
        QStringLiteral(SETTINGSCORE_FACADE_FILE),
        moduleRoot.path() + QStringLiteral("/Probe/Settings.qml")));
    QVERIFY(StoreFixture::writeBytes(
        moduleRoot.path() + QStringLiteral("/Probe/qmldir"),
        QByteArrayLiteral("module Probe\nsingleton Settings Settings.qml\n")));

    QQmlEngine engine;
    engine.addImportPath(moduleRoot.path());
    engine.addImportPath(qmlImportPath());

    QQmlComponent component(
        &engine,
        QUrl::fromLocalFile(QStringLiteral(SETTINGSCORE_OVERLAY_CONSUMER)));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));

    QScopedPointer<QObject> probe(component.create());
    QVERIFY(probe);

    QCOMPARE(probe->property("done").toBool(), true);
    QCOMPARE(probe->property("failure").toString(), QString());

    // Consumer-visible values, not just the store internals.
    QCOMPARE(probe->property("dpBefore").toInt(), 28);
    QCOMPARE(probe->property("dpAfter").toInt(), 36);
    QCOMPARE(probe->property("hdmiAfter").toInt(), 28);
    QCOMPARE(probe->property("dpOverlay").toBool(), true);
    QCOMPARE(probe->property("hdmiOverlay").toBool(), false);
    QCOMPARE(probe->property("dpScreen").toString(), QStringLiteral("DP-1"));
    QCOMPARE(probe->property("accentIsGlobal").toBool(), true);
    QCOMPARE(probe->property("accentAfter").toString(),
             QStringLiteral("#FF0000"));
    QCOMPARE(probe->property("resetCleared").toBool(), true);
}

QTEST_GUILESS_MAIN(TestOverlayQml)

#include "tst_overlay_qml.moc"
