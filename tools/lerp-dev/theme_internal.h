#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

namespace theme_detail {

struct ThemeError {
    QString message;
};

struct Rgb {
    double r, g, b;
};

struct Hls {
    double h, l, s;
};

struct ThemeEntry {
    QString id;
    QString path;
};

struct Target {
    QString path;
    QString content;
    QString relative;
    QString root;
};

struct Plan {
    QString status;
    bool wouldBackup = false;
};

struct WeightedColor {
    int count = 0;
    Rgb rgb{};
};

struct DerivedPalette {
    QJsonObject colors;
    bool dark = true;
    QString accent;
};

struct CurrentPalette {
    QString id;
    QString name;
    QJsonObject colors;
    bool dark = true;
};

const QString &programName();
const QStringList &paletteKeys();
[[noreturn]] void fail(const QString &message);
void warn(const QString &message);
QString stateFile();
QString generatedStateDir();
QString readText(const QString &path, const QString &kind, bool limit = true);

// Colour maths (theme_color.cpp)
bool validHex(const QString &value);
QString normalizeHex(const QJsonValue &value, const QString &key, const QString &where);
Rgb hexToRgb(const QString &value);
QString rgbToHex(const Rgb &rgb);
QString mix(const QString &a, const QString &b, double t);
double relativeLuminance(const QString &value);
double contrastRatio(const QString &a, const QString &b);
QString readableOn(const QString &background);
Hls rgbToHls(const Rgb &rgb);
Rgb hlsToRgb(const Hls &hls);
QString ensureContrast(const QString &foreground, const QString &background, double minimum = 4.5);
QString adjustedAccent(const QString &accent, const QString &background, const QString &fallback);
QString hueColor(double hue, double saturation, double lightness, const QString &background);

// Theme discovery & loading (theme_loader.cpp)
QString selfPath();
QString repoRoot();
QStringList themeRoots();
bool validId(const QString &value);
QString validateDisplayName(const QJsonValue &value, const QString &where);
QJsonObject loadThemeFile(const QString &path, const QString &themeId);
QList<ThemeEntry> themeEntries();
QJsonObject findTheme(const QString &rawName);
QString configWallpaper();
CurrentPalette currentPalette();

// Template rendering & targets (theme_render.cpp)
QString qtColors(const QJsonObject &theme, const QString &variant);
QHash<QString, QString> buildValues(const QJsonObject &theme);
QString renderTemplate(const QString &text, const QHash<QString, QString> &values,
                       const QString &source);
QStringList templateDirs();
QString findTemplatesDir();
QList<QPair<QString, QString>> appTargets();
QList<QPair<QString, QString>> infoTargets();
QList<Target> userTemplateTargets(const QHash<QString, QString> &values);

// Atomic file writes & shell sync (theme_apply.cpp)
void assertInside(const QString &root, const QString &target);
void assertNoSymlinks(const QString &root, const QString &target);
QByteArray readExisting(const QString &path);
QString backupPath(const QString &path);
void backupOnce(const QString &path);
QString writeAtomic(const QString &path, const QString &content, const QString &root,
                    bool backup = true);
Plan planStatus(const QString &path, const QString &content, const QString &root);
int syncShell(const QJsonObject &theme);
int applyPalette(const QString &themeId, const QString &displayName, const QJsonObject &colors,
                 bool dark, const QString &source, const QString &wallpaper, bool dryRun,
                 bool noShell, bool noApps);

// Wallpaper palette extraction (theme_wallpaper.cpp)
QList<WeightedColor> ffmpegWeighted(const QString &path);
DerivedPalette derivePalette(const QList<WeightedColor> &raw, const QString &fallbackAccent);
DerivedPalette extractPalette(const QString &path, const QString &fallbackAccent);

} // namespace theme_detail
