#include "ClearIconBuilder.h"
#include "IconCache.h"
#include "ThemeIconCache.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QImageReader>
#include <QPainter>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>

// LerpFiles.IconCache's on-disk contract: exact PNG size, a sidecar keyed by
// the theme index and icon source mtimes, and invalidation when either changes.
class TestIconCache : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void cachePathsCarryThemePixelsAndName();
    void rendersExactPixelSizeAndWritesMetadata();
    void freshTracksIconAndThemeIndexMtimes();
    void missingIconLeavesNoCacheEntry();
    void resolvesDarkAndLightThemeVariants();
    void resolvesIconStyleVariants();
    void buildsNativeClearAppIconsOnly();
    void themeIndexHandlesSymlinkCycle();
    void normalizesUnpaddedIconsAndAbsolutePaths();
    void normalizesOverpaddedIconsAndPreservesTranslucentPlates();
    void rerendersWhenSourceFileMtimeChanges();

private:
    QString makeTheme(const QString &name, const QString &icon);
    QString m_root;
    QString m_themeDir;
    QTemporaryDir m_home;
};

void TestIconCache::init()
{
    QVERIFY(m_home.isValid());
    qputenv("XDG_CACHE_HOME", QFile::encodeName(m_home.filePath(QStringLiteral("cache"))));
    m_root = m_home.filePath(QStringLiteral("icons"));
    QVERIFY(QDir().mkpath(m_root));
    QIcon::setThemeSearchPaths({m_root});
    QIcon::setThemeName(QStringLiteral("LerpTest"));
    QIcon::setFallbackThemeName(QString());
}

void TestIconCache::cleanup()
{
    QDir(m_home.filePath(QStringLiteral("cache"))).removeRecursively();
    QDir(m_root).removeRecursively();
}

QString TestIconCache::makeTheme(const QString &name, const QString &icon)
{
    const QString theme = m_root + QLatin1Char('/') + name;
    const QString apps = theme + QStringLiteral("/apps/scalable");
    if (!QDir().mkpath(apps))
        return QString();
    QFile index(theme + QStringLiteral("/index.theme"));
    if (!index.open(QIODevice::WriteOnly | QIODevice::Text))
        return QString();
    index.write("[Icon Theme]\nName=Lerp Test\nDirectories=apps/scalable\n\n"
                "[apps/"
                "scalable]\nSize=64\nType=Scalable\nMinSize=1\nMaxSize="
                "1024\nContext=Applications\n");
    index.close();

    const QString svg = apps + QLatin1Char('/') + icon + QStringLiteral(".svg");
    QFile file(svg);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return QString();
    file.write("<svg xmlns='http://www.w3.org/2000/svg' width='64' height='64'>"
               "<rect x='4' y='4' width='56' height='56' rx='12' "
               "fill='#0a84ff'/></svg>\n");
    file.close();
    m_themeDir = theme;
    return svg;
}

void TestIconCache::cachePathsCarryThemePixelsAndName()
{
    QCOMPARE(ThemeIconCache::pngPath(QStringLiteral("LerpTest"), 98, QStringLiteral("folder")),
             ThemeIconCache::cacheRoot() + QStringLiteral("/LerpTest/98/folder.png"));
    QCOMPARE(ThemeIconCache::metaPath(QStringLiteral("LerpTest"), 98, QStringLiteral("folder")),
             ThemeIconCache::cacheRoot() + QStringLiteral("/LerpTest/98/folder.json"));
    // A name with a slash cannot escape the cache directory.
    const QString guarded = ThemeIconCache::pngPath(QStringLiteral("T"), 1, QStringLiteral("../x"));
    QVERIFY(!guarded.contains(QStringLiteral("/../")));
    QVERIFY(guarded.startsWith(ThemeIconCache::themeDir(QStringLiteral("T")) + QLatin1Char('/')));
}

void TestIconCache::rendersExactPixelSizeAndWritesMetadata()
{
    const QString svg = makeTheme(QStringLiteral("LerpTest"), QStringLiteral("test-icon"));
    QVERIFY(!svg.isEmpty());
    const ThemeIconCache::ThemeIndex index(QStringLiteral("LerpTest"));
    QCOMPARE(index.source(QStringLiteral("test-icon")).path, svg);

    const QString png = ThemeIconCache::pngPath(QStringLiteral("LerpTest"), 97, QStringLiteral("test-icon"));
    const QString meta = ThemeIconCache::metaPath(QStringLiteral("LerpTest"), 97, QStringLiteral("test-icon"));
    QString error;
    QVERIFY2(
        ThemeIconCache::render(QStringLiteral("LerpTest"), QStringLiteral("test-icon"), 97, png, meta, &error, &index),
        qPrintable(error));
    QVERIFY(QFileInfo::exists(png));
    QCOMPARE(QImageReader(png).size(), QSize(97, 97));
    QVERIFY(ThemeIconCache::fresh(png, meta, QStringLiteral("LerpTest"), QStringLiteral("test-icon"), 97));

    QFile file(meta);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
    QCOMPARE(json.value(QStringLiteral("theme")).toString(), QStringLiteral("LerpTest"));
    QCOMPARE(json.value(QStringLiteral("name")).toString(), QStringLiteral("test-icon"));
    QCOMPARE(json.value(QStringLiteral("px")).toInt(), 97);
    QCOMPARE(json.value(QStringLiteral("source")).toString(), svg);
}

void TestIconCache::freshTracksIconAndThemeIndexMtimes()
{
    const QString svg = makeTheme(QStringLiteral("LerpTest"), QStringLiteral("fresh-icon"));
    QVERIFY(!svg.isEmpty());
    const ThemeIconCache::ThemeIndex index(QStringLiteral("LerpTest"));
    const QString png = ThemeIconCache::pngPath(QStringLiteral("LerpTest"), 48, QStringLiteral("fresh-icon"));
    const QString meta = ThemeIconCache::metaPath(QStringLiteral("LerpTest"), 48, QStringLiteral("fresh-icon"));
    QVERIFY(ThemeIconCache::render(QStringLiteral("LerpTest"), QStringLiteral("fresh-icon"), 48, png, meta, nullptr,
                                  &index));
    QVERIFY(ThemeIconCache::fresh(png, meta, QStringLiteral("LerpTest"), QStringLiteral("fresh-icon"), 48));

    // The icon file changed: the old PNG must not be served.
    QFile iconFile(svg);
    QVERIFY(iconFile.open(QIODevice::ReadWrite));
    iconFile.write("<svg xmlns='http://www.w3.org/2000/svg' width='64' height='64'/>");
    QVERIFY(iconFile.flush());
    QVERIFY(iconFile.setFileTime(QFileInfo(svg).lastModified().addSecs(3), QFileDevice::FileModificationTime));
    iconFile.close();
    QVERIFY(!ThemeIconCache::fresh(png, meta, QStringLiteral("LerpTest"), QStringLiteral("fresh-icon"), 48));

    // Rendering again rewrites the sidecar from the current source mtime.
    QVERIFY(ThemeIconCache::render(QStringLiteral("LerpTest"), QStringLiteral("fresh-icon"), 48, png, meta));
    QVERIFY(ThemeIconCache::fresh(png, meta, QStringLiteral("LerpTest"), QStringLiteral("fresh-icon"), 48));

    // A theme index update invalidates the entry even when the icon is unchanged.
    const QString indexPath = m_themeDir + QStringLiteral("/index.theme");
    QFile indexFile(indexPath);
    QVERIFY(indexFile.open(QIODevice::Append | QIODevice::Text));
    indexFile.write("\n# updated\n");
    QVERIFY(indexFile.flush());
    QVERIFY(indexFile.setFileTime(QFileInfo(indexPath).lastModified().addSecs(3), QFileDevice::FileModificationTime));
    indexFile.close();
    QVERIFY(!ThemeIconCache::fresh(png, meta, QStringLiteral("LerpTest"), QStringLiteral("fresh-icon"), 48));
}

void TestIconCache::missingIconLeavesNoCacheEntry()
{
    const QString svg = makeTheme(QStringLiteral("LerpTest"), QStringLiteral("known"));
    QVERIFY(!svg.isEmpty());
    const ThemeIconCache::ThemeIndex index(QStringLiteral("LerpTest"));
    const QString png = ThemeIconCache::pngPath(QStringLiteral("LerpTest"), 32, QStringLiteral("not-there"));
    const QString meta = ThemeIconCache::metaPath(QStringLiteral("LerpTest"), 32, QStringLiteral("not-there"));
    QString error;
    QVERIFY(
        !ThemeIconCache::render(QStringLiteral("LerpTest"), QStringLiteral("not-there"), 32, png, meta, &error, &index));
    QVERIFY(!QFileInfo::exists(png));
    QVERIFY(!QFileInfo::exists(meta));
}

void TestIconCache::resolvesDarkAndLightThemeVariants()
{
    QVERIFY(!makeTheme(QStringLiteral("MacOS-Like-Dark"), QStringLiteral("folder")).isEmpty());
    QVERIFY(!makeTheme(QStringLiteral("MacOS-Like-Light"), QStringLiteral("folder")).isEmpty());
    QVERIFY(!makeTheme(QStringLiteral("Breeze"), QStringLiteral("folder")).isEmpty());
    QVERIFY(!makeTheme(QStringLiteral("Breeze-dark"), QStringLiteral("folder")).isEmpty());
    QVERIFY(!makeTheme(QStringLiteral("SoloPack"), QStringLiteral("folder")).isEmpty());

    QCOMPARE(ThemeIconCache::resolveVariant(QStringLiteral("MacOS-Like-Dark"), false),
             QStringLiteral("MacOS-Like-Light"));
    QCOMPARE(ThemeIconCache::resolveVariant(QStringLiteral("MacOS-Like-Light"), true),
             QStringLiteral("MacOS-Like-Dark"));
    QCOMPARE(ThemeIconCache::resolveVariant(QStringLiteral("MacOS-Like-Dark"), true),
             QStringLiteral("MacOS-Like-Dark"));
    QCOMPARE(ThemeIconCache::resolveVariant(QStringLiteral("Breeze-dark"), false),
             QStringLiteral("Breeze"));
    QCOMPARE(ThemeIconCache::resolveVariant(QStringLiteral("Breeze"), true),
             QStringLiteral("Breeze-dark"));
    QCOMPARE(ThemeIconCache::resolveVariant(QStringLiteral("SoloPack"), false),
             QStringLiteral("SoloPack"));
    QCOMPARE(ThemeIconCache::resolveVariant(QStringLiteral("SoloPack"), true),
             QStringLiteral("SoloPack"));
}

void TestIconCache::resolvesIconStyleVariants()
{
    QVERIFY(!makeTheme(QStringLiteral("MacOS-Like-Dark"), QStringLiteral("folder")).isEmpty());
    QVERIFY(!makeTheme(QStringLiteral("MacOS-Like-Light"), QStringLiteral("folder")).isEmpty());
    QVERIFY(!makeTheme(QStringLiteral("MacOS-Like-Clear-Dark"), QStringLiteral("folder")).isEmpty());
    QVERIFY(!makeTheme(QStringLiteral("MacOS-Like-Clear-Light"), QStringLiteral("folder")).isEmpty());
    QVERIFY(!makeTheme(QStringLiteral("SoloPack"), QStringLiteral("folder")).isEmpty());

    QCOMPARE(ThemeIconCache::resolveStyle(QStringLiteral("MacOS-Like-Dark"), QStringLiteral("default"), true),
             QStringLiteral("MacOS-Like-Dark"));
    QCOMPARE(ThemeIconCache::resolveStyle(QStringLiteral("MacOS-Like-Dark"), QStringLiteral("default"), false),
             QStringLiteral("MacOS-Like-Light"));
    QCOMPARE(ThemeIconCache::resolveStyle(QStringLiteral("MacOS-Like-Light"), QStringLiteral("dark"), false),
             QStringLiteral("MacOS-Like-Dark"));
    QCOMPARE(ThemeIconCache::resolveStyle(QStringLiteral("MacOS-Like-Dark"), QStringLiteral("clear"), true),
             QStringLiteral("MacOS-Like-Clear-Dark"));
    QCOMPARE(ThemeIconCache::resolveStyle(QStringLiteral("MacOS-Like-Dark"), QStringLiteral("clear"), false),
             QStringLiteral("MacOS-Like-Clear-Light"));
    QCOMPARE(ThemeIconCache::resolveStyle(QStringLiteral("MacOS-Like-Light"), QStringLiteral("tinted"), true),
             QStringLiteral("MacOS-Like-Clear-Dark"));
    QCOMPARE(ThemeIconCache::resolveStyle(QStringLiteral("MacOS-Like-Clear-Dark"), QStringLiteral("tinted"), false),
             QStringLiteral("MacOS-Like-Clear-Light"));
    QCOMPARE(ThemeIconCache::resolveStyle(QStringLiteral("MacOS-Like-Clear-Dark"), QStringLiteral("default"), true),
             QStringLiteral("MacOS-Like-Dark"));
    QCOMPARE(ThemeIconCache::resolveStyle(QStringLiteral("MacOS-Like-Clear-Dark"), QStringLiteral("default"), false),
             QStringLiteral("MacOS-Like-Light"));
    QCOMPARE(ThemeIconCache::resolveStyle(QStringLiteral("MacOS-Like-Clear-Light"), QStringLiteral("dark"), false),
             QStringLiteral("MacOS-Like-Dark"));
    QCOMPARE(ThemeIconCache::resolveStyle(QStringLiteral("SoloPack"), QStringLiteral("clear"), true),
             QStringLiteral("SoloPack"));
}

void TestIconCache::buildsNativeClearAppIconsOnly()
{
    const QString base = m_root + QStringLiteral("/MockPack-Light");
    const QString appsSvg = base + QStringLiteral("/apps/scalable");
    const QString appsPng = base + QStringLiteral("/apps/256");
    QVERIFY(QDir().mkpath(appsSvg));
    QVERIFY(QDir().mkpath(appsPng));

    QFile svg(appsSvg + QStringLiteral("/demo-app.svg"));
    QVERIFY(svg.open(QIODevice::WriteOnly | QIODevice::Text));
    svg.write("<svg xmlns='http://www.w3.org/2000/svg' width='64' height='64' viewBox='0 0 64 64'>"
              "<rect x='4' y='4' width='56' height='56' rx='13' fill='#0a84ff'/>"
              "<circle cx='32' cy='32' r='14' fill='#ffffff'/></svg>\n");
    svg.close();

    QVERIFY(QFile::link(QStringLiteral("demo-app.svg"), appsSvg + QStringLiteral("/demo-alias.svg")));

    QFile folderSvg(appsSvg + QStringLiteral("/folder-custom.svg"));
    QVERIFY(folderSvg.open(QIODevice::WriteOnly | QIODevice::Text));
    folderSvg.write("<svg xmlns='http://www.w3.org/2000/svg' width='64' height='64'>"
                    "<rect x='4' y='4' width='56' height='56' fill='#0a84ff'/></svg>\n");
    folderSvg.close();

    QImage flat(192, 192, QImage::Format_ARGB32);
    flat.fill(Qt::transparent);
    {
        QPainter p(&flat);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(214, 118, 88));
        p.drawRoundedRect(16, 16, 160, 160, 36, 36);
        p.setBrush(Qt::white);
        p.drawRect(68, 68, 56, 56);
    }
    QVERIFY(flat.save(appsPng + QStringLiteral("/flat-app.png"), "PNG"));

    const QString outDir = m_home.filePath(QStringLiteral("clear-out"));
    ClearIconBuilder::Options opts;
    opts.sourceDir = base;
    opts.destDir = outDir;
    opts.baseName = QStringLiteral("MockPack");
    opts.includeApps = false;

    const ClearIconBuilder::Result r = ClearIconBuilder::ensureThemes(opts);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(r.rendered, 2);
    QCOMPARE(r.failed, 0);
    QCOMPARE(r.symlinks, 1);

    const QString lightDemo = outDir + QStringLiteral("/MockPack-Clear-Light/apps/192/demo-app.png");
    const QString darkDemo = outDir + QStringLiteral("/MockPack-Clear-Dark/apps/192/demo-app.png");
    const QString lightFlat = outDir + QStringLiteral("/MockPack-Clear-Light/apps/192/flat-app.png");
    const QString darkAlias = outDir + QStringLiteral("/MockPack-Clear-Dark/apps/192/demo-alias.png");

    QVERIFY(QFileInfo::exists(lightDemo));
    QVERIFY(QFileInfo::exists(darkDemo));
    QVERIFY(QFileInfo::exists(lightFlat));
    QVERIFY(QFileInfo(darkAlias).isSymLink());
    QVERIFY(!QFileInfo::exists(outDir + QStringLiteral("/MockPack-Clear-Light/apps/192/folder-custom.png")));
    QVERIFY(!QFileInfo::exists(outDir + QStringLiteral("/MockPack-Clear-Light/places")));

    QImage ld(lightDemo);
    QImage dd(darkDemo);
    QCOMPARE(ld.size(), QSize(192, 192));
    QCOMPARE(dd.size(), QSize(192, 192));
    // Plate center should stay translucent while foreground glyph center is bright and opaque.
    QVERIFY(qAlpha(ld.pixel(32, 32)) > 10 && qAlpha(ld.pixel(32, 32)) < 110);
    QVERIFY(qAlpha(ld.pixel(96, 86)) > 170);
    QVERIFY(qAlpha(dd.pixel(96, 86)) > 170);
}

void TestIconCache::themeIndexHandlesSymlinkCycle()
{
    const QString svg = makeTheme(QStringLiteral("CycleTheme"), QStringLiteral("cycle-icon"));
    QVERIFY(!svg.isEmpty());
    const QString loop = m_root + QStringLiteral("/CycleTheme/apps/scalable/loop");
    QVERIFY(QFile::link(QStringLiteral("../.."), loop));

    const ThemeIconCache::ThemeIndex index(QStringLiteral("CycleTheme"));
    QCOMPARE(index.source(QStringLiteral("cycle-icon")).path, svg);
}

void TestIconCache::normalizesUnpaddedIconsAndAbsolutePaths()
{
    QVERIFY(!makeTheme(QStringLiteral("LerpTest"), QStringLiteral("padded-icon")).isEmpty());
    // Existing 56/64 (87.5%) padded icon stays unshrunk.
    const QString paddedPng = ThemeIconCache::pngPath(QStringLiteral("LerpTest"), 100, QStringLiteral("padded-icon"));
    const QString paddedMeta = ThemeIconCache::metaPath(QStringLiteral("LerpTest"), 100, QStringLiteral("padded-icon"));
    QVERIFY(ThemeIconCache::render(QStringLiteral("LerpTest"), QStringLiteral("padded-icon"), 100, paddedPng, paddedMeta));
    const QImage paddedOut(paddedPng);
    QCOMPARE(paddedOut.size(), QSize(100, 100));
    QCOMPARE(qAlpha(paddedOut.pixel(2, 2)), 0);
    QVERIFY(qAlpha(paddedOut.pixel(8, 50)) > 200);

    // Full-bleed 100% opaque PNG passed by absolute path is scaled down to ~87% and centered.
    const QString rawPath = m_home.filePath(QStringLiteral("fullbleed.png"));
    QImage raw(128, 128, QImage::Format_ARGB32);
    raw.fill(QColor(15, 23, 42));
    QVERIFY(raw.save(rawPath, "PNG"));

    const QString absPng = ThemeIconCache::pngPath(QStringLiteral("LerpTest"), 100, rawPath);
    const QString absMeta = ThemeIconCache::metaPath(QStringLiteral("LerpTest"), 100, rawPath);
    QString error;
    QVERIFY2(ThemeIconCache::render(QStringLiteral("LerpTest"), rawPath, 100, absPng, absMeta, &error),
             qPrintable(error));
    QVERIFY(ThemeIconCache::fresh(absPng, absMeta, QStringLiteral("LerpTest"), rawPath, 100));

    const QImage absOut(absPng);
    QCOMPARE(absOut.size(), QSize(100, 100));
    QCOMPARE(qAlpha(absOut.pixel(2, 2)), 0);
    QCOMPARE(qAlpha(absOut.pixel(97, 97)), 0);
    QVERIFY(qAlpha(absOut.pixel(50, 50)) > 200);
}

void TestIconCache::normalizesOverpaddedIconsAndPreservesTranslucentPlates()
{
    // Over-padded 512x512 icon whose opaque graphic fills only 60% of the canvas
    // must scale up cleanly to ~87.5% (within [85, 90] at 100px).
    const QString paddedPath = m_home.filePath(QStringLiteral("overpadded.png"));
    QImage overpadded(512, 512, QImage::Format_ARGB32);
    overpadded.fill(Qt::transparent);
    {
        QPainter p(&overpadded);
        p.fillRect(102, 102, 308, 308, QColor(10, 132, 255));
    }
    QVERIFY(overpadded.save(paddedPath, "PNG"));

    const QString outPng = ThemeIconCache::pngPath(QStringLiteral("LerpTest"), 100, paddedPath);
    const QString outMeta = ThemeIconCache::metaPath(QStringLiteral("LerpTest"), 100, paddedPath);
    QVERIFY(ThemeIconCache::render(QStringLiteral("LerpTest"), paddedPath, 100, outPng, outMeta));
    const QImage out(outPng);
    QCOMPARE(out.size(), QSize(100, 100));
    int minX = 100, maxX = -1, minY = 100, maxY = -1;
    for (int y = 0; y < 100; ++y) {
        for (int x = 0; x < 100; ++x) {
            if (qAlpha(out.pixel(x, y)) >= 128) {
                minX = std::min(minX, x);
                maxX = std::max(maxX, x);
                minY = std::min(minY, y);
                maxY = std::max(maxY, y);
            }
        }
    }
    const int span = std::max(maxX - minX + 1, maxY - minY + 1);
    QVERIFY2(span >= 85 && span <= 90, qPrintable(QStringLiteral("expected normalized span ~88, got %1").arg(span)));

    // Translucent glass-plate icon (88% translucent plate + 48% opaque glyph) must NOT blow up.
    const QString glassPath = m_home.filePath(QStringLiteral("glassplate.png"));
    QImage glass(200, 200, QImage::Format_ARGB32);
    glass.fill(Qt::transparent);
    {
        QPainter p(&glass);
        p.fillRect(12, 12, 176, 176, QColor(255, 255, 255, 70));
        p.fillRect(52, 52, 96, 96, QColor(255, 255, 255, 255));
    }
    QVERIFY(glass.save(glassPath, "PNG"));

    const QString glassPng = ThemeIconCache::pngPath(QStringLiteral("LerpTest"), 100, glassPath);
    const QString glassMeta = ThemeIconCache::metaPath(QStringLiteral("LerpTest"), 100, glassPath);
    QVERIFY(ThemeIconCache::render(QStringLiteral("LerpTest"), glassPath, 100, glassPng, glassMeta));
    const QImage glassOut(glassPng);
    // Outer margin stays transparent, plate stays translucent, and center glyph stays ~48px (not expanded to 88px).
    QCOMPARE(qAlpha(glassOut.pixel(2, 2)), 0);
    QVERIFY(qAlpha(glassOut.pixel(12, 50)) >= 40 && qAlpha(glassOut.pixel(12, 50)) < 120);
    QVERIFY(qAlpha(glassOut.pixel(50, 50)) > 200);
}

void TestIconCache::rerendersWhenSourceFileMtimeChanges()
{
    const QString helper = QCoreApplication::applicationDirPath() + QStringLiteral("/qml/Lerp/Files/lerp-icon-cache");
    if (!QFileInfo(helper).isExecutable())
        QSKIP("lerp-icon-cache helper not built alongside test binary");
    qputenv("LERP_ICON_CACHE_BIN", QFile::encodeName(helper));

    const QString iconPath = m_home.filePath(QStringLiteral("dynamic.png"));
    QImage first(128, 128, QImage::Format_ARGB32);
    first.fill(QColor(20, 20, 20));
    QVERIFY(first.save(iconPath, "PNG"));

    IconCache cache;
    cache.setTheme(QStringLiteral("LerpTest"));
    // Cold miss queues the helper and renders the normalized PNG.
    QCOMPARE(cache.url(iconPath, 100), QString());
    QTRY_VERIFY_WITH_TIMEOUT(!cache.url(iconPath, 100).isEmpty(), 5000);

    // Rewriting the source icon on disk (new mtime) must trigger a re-render instead of
    // sticking permanently on the unnormalized raw fallback.
    QImage updated(128, 128, QImage::Format_ARGB32);
    updated.fill(QColor(220, 40, 40));
    QVERIFY(updated.save(iconPath, "PNG"));
    QFile f(iconPath);
    QVERIFY(f.open(QIODevice::ReadWrite));
    QVERIFY(f.setFileTime(QFileInfo(iconPath).lastModified().addSecs(5), QFileDevice::FileModificationTime));
    f.close();

    QCOMPARE(cache.url(iconPath, 100), QString());
    QTRY_VERIFY_WITH_TIMEOUT(!cache.url(iconPath, 100).isEmpty(), 5000);
    const QImage rendered(ThemeIconCache::pngPath(QStringLiteral("LerpTest"), 100, iconPath));
    QCOMPARE(rendered.size(), QSize(100, 100));
    QCOMPARE(qAlpha(rendered.pixel(2, 2)), 0);
    QVERIFY(qRed(rendered.pixel(50, 50)) > 180);
}

QTEST_MAIN(TestIconCache)
#include "tst_iconcache.moc"
