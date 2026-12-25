#include <QtTest>

#include <QColor>
#include <QImage>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QScopedPointer>
#include <QSet>
#include <QSignalSpy>

#include "BarGlyphItem.h"

namespace {

int countNonTransparentPixels(const QImage &img)
{
    int count = 0;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            if (qAlpha(img.pixel(x, y)) > 0)
                ++count;
        }
    }
    return count;
}

int alphaAtLogical(const QImage &img, qreal lx, qreal ly)
{
    const qreal s = std::min(img.width(), img.height()) / 18.0;
    const int px = std::clamp(qRound(lx * s), 0, img.width() - 1);
    const int py = std::clamp(qRound(ly * s), 0, img.height() - 1);
    return qAlpha(img.pixel(px, py));
}

int countNonTransparentInLogicalRect(const QImage &img, qreal x0, qreal y0, qreal x1, qreal y1)
{
    const qreal s = std::min(img.width(), img.height()) / 18.0;
    const int px0 = std::clamp(static_cast<int>(std::floor(x0 * s)), 0, img.width() - 1);
    const int py0 = std::clamp(static_cast<int>(std::floor(y0 * s)), 0, img.height() - 1);
    const int px1 = std::clamp(static_cast<int>(std::ceil(x1 * s)), 0, img.width() - 1);
    const int py1 = std::clamp(static_cast<int>(std::ceil(y1 * s)), 0, img.height() - 1);
    int count = 0;
    for (int y = py0; y <= py1; ++y) {
        for (int x = px0; x <= px1; ++x) {
            if (qAlpha(img.pixel(x, y)) > 0)
                ++count;
        }
    }
    return count;
}

} // namespace

class TestBarGlyph : public QObject
{
    Q_OBJECT

private slots:
    void kindsMetadataAndProperties();
    void allKindsRenderNonEmpty();
    void unknownAndEmptyProduceTransparent();
    void wifiGeometryLevelAndSlash();
    void moonCutoutDestinationOut();
    void sleepBottomSemicircleAndContrastLeftSemicircle();
    void speakerLevelsAndSunLevels();
    void qmlInstantiation();
};

void TestBarGlyph::kindsMetadataAndProperties()
{
    BarGlyphItem item;
    QCOMPARE(item.implicitWidth(), 18.0);
    QCOMPARE(item.implicitHeight(), 18.0);
    QCOMPARE(item.color(), QColor(Qt::white));
    QCOMPARE(item.level(), 3.0);
    QCOMPARE(item.flag(), false);
    QCOMPARE(item.knownKind(), false);

    const QStringList list = item.kinds();
    QCOMPARE(list.size(), 59);
    QCOMPARE(list.first(), QStringLiteral("arch"));
    QCOMPARE(list.last(), QStringLiteral("m_logout"));

    QSet<QString> unique(list.begin(), list.end());
    QCOMPARE(unique.size(), 59);

    for (const QString &k : list) {
        item.setKind(k);
        QVERIFY2(item.knownKind(), qPrintable(QStringLiteral("Expected knownKind true for %1").arg(k)));
    }

    item.setKind(QString());
    QCOMPARE(item.knownKind(), false);
    item.setKind(QStringLiteral("nonexistent"));
    QCOMPARE(item.knownKind(), false);

    QSignalSpy kindSpy(&item, &BarGlyphItem::kindChanged);
    QSignalSpy colorSpy(&item, &BarGlyphItem::colorChanged);
    QSignalSpy levelSpy(&item, &BarGlyphItem::levelChanged);
    QSignalSpy flagSpy(&item, &BarGlyphItem::flagChanged);

    item.setKind(QStringLiteral("wifi"));
    item.setKind(QStringLiteral("wifi"));
    item.setColor(QColor(Qt::red));
    item.setColor(QColor(Qt::red));
    item.setLevel(1.5);
    item.setLevel(1.5);
    item.setFlag(true);
    item.setFlag(true);

    QCOMPARE(kindSpy.count(), 1);
    QCOMPARE(colorSpy.count(), 1);
    QCOMPARE(levelSpy.count(), 1);
    QCOMPARE(flagSpy.count(), 1);
}

void TestBarGlyph::allKindsRenderNonEmpty()
{
    const QStringList list = BarGlyphItem::allKinds();
    QCOMPARE(list.size(), 59);

    for (const QString &k : list) {
        const QImage img = BarGlyphItem::renderGlyph(k, 36, 36, Qt::white, 3.0, false);
        QCOMPARE(img.size(), QSize(36, 36));
        QCOMPARE(img.format(), QImage::Format_ARGB32_Premultiplied);
        const int nonEmpty = countNonTransparentPixels(img);
        QVERIFY2(nonEmpty > 10,
                 qPrintable(QStringLiteral("Glyph '%1' produced too few opaque pixels (%2)").arg(k).arg(nonEmpty)));
    }
}

void TestBarGlyph::unknownAndEmptyProduceTransparent()
{
    const QImage emptyImg = BarGlyphItem::renderGlyph(QString(), 36, 36, Qt::white, 3.0, false);
    QCOMPARE(emptyImg.size(), QSize(36, 36));
    QCOMPARE(countNonTransparentPixels(emptyImg), 0);

    const QImage unknownImg = BarGlyphItem::renderGlyph(QStringLiteral("nonexistent"), 36, 36, Qt::white, 3.0, false);
    QCOMPARE(unknownImg.size(), QSize(36, 36));
    QCOMPARE(countNonTransparentPixels(unknownImg), 0);

    const QImage zeroImg = BarGlyphItem::renderGlyph(QStringLiteral("wifi"), 0, 36, Qt::white);
    QVERIFY(zeroImg.isNull());
}

void TestBarGlyph::wifiGeometryLevelAndSlash()
{
    const QImage full = BarGlyphItem::renderGlyph(QStringLiteral("wifi"), 72, 72, Qt::white, 3.0, false);
    QVERIFY(alphaAtLogical(full, 9.0, 5.6) > 200);
    // Arcs must curve upward, leaving the bottom band empty.
    QCOMPARE(countNonTransparentInLogicalRect(full, 0.0, 16.0, 18.0, 18.0), 0);

    const QImage low = BarGlyphItem::renderGlyph(QStringLiteral("wifi"), 72, 72, Qt::white, 0.0, false);
    QVERIFY(full != low);
    QVERIFY(alphaAtLogical(low, 9.0, 5.6) > 20);
    QVERIFY(alphaAtLogical(low, 9.0, 5.6) < 120);

    const QImage slashed = BarGlyphItem::renderGlyph(QStringLiteral("wifi"), 72, 72, Qt::white, 3.0, true);
    QVERIFY(slashed != full);
    QCOMPARE(alphaAtLogical(full, 3.0, 3.0), 0);
    QVERIFY(alphaAtLogical(slashed, 3.0, 3.0) > 150);
}

void TestBarGlyph::moonCutoutDestinationOut()
{
    const QImage moon = BarGlyphItem::renderGlyph(QStringLiteral("moon"), 72, 72, Qt::white, 3.0, false);
    QVERIFY(alphaAtLogical(moon, 5.5, 9.5) > 240);
    QCOMPARE(alphaAtLogical(moon, 11.4, 6.8), 0);
    QCOMPARE(alphaAtLogical(moon, 10.5, 7.5), 0);
}

void TestBarGlyph::sleepBottomSemicircleAndContrastLeftSemicircle()
{
    const QImage sleep = BarGlyphItem::renderGlyph(QStringLiteral("m_sleep"), 72, 72, Qt::white, 3.0, false);
    QVERIFY(alphaAtLogical(sleep, 9.0, 12.2) > 240);
    QCOMPARE(alphaAtLogical(sleep, 9.0, 5.8), 0);

    const QImage contrast = BarGlyphItem::renderGlyph(QStringLiteral("contrast"), 72, 72, Qt::white, 3.0, false);
    QVERIFY(alphaAtLogical(contrast, 6.8, 9.0) > 240);
    QCOMPARE(alphaAtLogical(contrast, 11.2, 9.0), 0);

    const QImage settings = BarGlyphItem::renderGlyph(QStringLiteral("m_settings"), 72, 72, Qt::white, 3.0, false);
    QVERIFY(alphaAtLogical(settings, 10.5, 9.0) > 240);
    QCOMPARE(alphaAtLogical(settings, 7.5, 9.0), 0);
}

void TestBarGlyph::speakerLevelsAndSunLevels()
{
    const QImage spkMuted = BarGlyphItem::renderGlyph(QStringLiteral("speaker"), 72, 72, Qt::white, 0.0, false);
    const QImage spkFull = BarGlyphItem::renderGlyph(QStringLiteral("speaker"), 72, 72, Qt::white, 3.0, false);
    QVERIFY(spkMuted != spkFull);
    QVERIFY(alphaAtLogical(spkMuted, 13.1, 9.0) > 150);
    QVERIFY(alphaAtLogical(spkFull, 15.8, 9.0) > 150);
    QCOMPARE(alphaAtLogical(spkMuted, 15.8, 9.0), 0);

    const QImage sunLow = BarGlyphItem::renderGlyph(QStringLiteral("sun"), 72, 72, Qt::white, 1.0, false);
    const QImage sunHigh = BarGlyphItem::renderGlyph(QStringLiteral("sun"), 72, 72, Qt::white, 3.0, false);
    QVERIFY(sunLow != sunHigh);
    QVERIFY(countNonTransparentPixels(sunHigh) > countNonTransparentPixels(sunLow));
}

void TestBarGlyph::qmlInstantiation()
{
    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(SETTINGSCORE_QML_DIR));

    QQmlComponent comp(&engine);
    comp.setData(
        QByteArrayLiteral(
            "import QtQuick\n"
            "import Lerp.System 1.0\n"
            "BarGlyphItem {\n"
            "    kind: \"wifi\"\n"
            "    color: \"#ff8800\"\n"
            "    level: 2\n"
            "    flag: true\n"
            "}\n"),
        QUrl(QStringLiteral("qrc:/tst_barglyph.qml")));

    QVERIFY2(!comp.isError(), qPrintable(comp.errorString()));
    QScopedPointer<QObject> obj(comp.create());
    QVERIFY2(obj != nullptr, qPrintable(comp.errorString()));

    auto *glyph = qobject_cast<BarGlyphItem *>(obj.data());
    QVERIFY(glyph != nullptr);
    QCOMPARE(glyph->kind(), QStringLiteral("wifi"));
    QCOMPARE(glyph->knownKind(), true);
    QCOMPARE(glyph->color(), QColor(QStringLiteral("#ff8800")));
    QCOMPARE(glyph->level(), 2.0);
    QCOMPARE(glyph->flag(), true);
    QCOMPARE(glyph->kinds().size(), 59);
}

QTEST_MAIN(TestBarGlyph)
#include "tst_barglyph.moc"
