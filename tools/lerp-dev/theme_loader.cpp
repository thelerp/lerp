#include "theme_internal.h"

#include "io.h"
#include "util.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>

namespace theme_detail {

const QString &programName()
{
    static const QString value = QStringLiteral("lerp-theme");
    return value;
}

const QStringList &paletteKeys()
{
    static const QStringList value = {
        QStringLiteral("accent"), QStringLiteral("background"), QStringLiteral("surface"),
        QStringLiteral("foreground"), QStringLiteral("muted"), QStringLiteral("red"),
        QStringLiteral("green"), QStringLiteral("yellow"), QStringLiteral("blue"),
        QStringLiteral("magenta"), QStringLiteral("cyan"),
    };
    return value;
}

[[noreturn]] void fail(const QString &message)
{
    throw ThemeError{message};
}

void warn(const QString &message)
{
    err() << programName() << ": warning: " << message << '\n';
}

QString stateFile() { return stateHome() + QStringLiteral("/lerp/theme.json"); }
QString generatedStateDir() { return stateHome() + QStringLiteral("/lerp/theme"); }

QString readText(const QString &path, const QString &kind, bool limit)
{
    const QFileInfo info(path);
    if (info.isSymLink())
        fail(QStringLiteral("refusing symlink %1: %2").arg(kind, path));
    if (!info.isFile())
        fail(QStringLiteral("%1 is not a regular file: %2").arg(kind, path));
    if (limit && info.size() > 512 * 1024)
        fail(QStringLiteral("%1 is too large: %2").arg(kind, path));
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        fail(QStringLiteral("cannot read %1 %2: %3").arg(kind, path, file.errorString()));
    return QString::fromUtf8(file.readAll());
}

QString selfPath()
{
    const QString raw = qEnvironmentVariable("LERP_THEME_SELF");
    if (!raw.isEmpty())
        return QFileInfo(raw).absoluteFilePath();
    return QCoreApplication::applicationFilePath();
}

QString repoRoot()
{
    const QStringList starts = {
        QFileInfo(selfPath()).absolutePath(),
        QDir::currentPath(),
    };
    for (const QString &start : starts) {
        QDir dir(start);
        for (int depth = 0; depth < 16; ++depth) {
            const QString path = dir.absolutePath();
            if (QFileInfo(path + QStringLiteral("/config/themes")).isDir())
                return path;
            if (!dir.cdUp())
                break;
        }
    }
    return {};
}

QStringList themeRoots()
{
    QStringList roots;
    const QString env = qEnvironmentVariable("LERP_THEME_DIR");
    if (!env.isEmpty())
        for (const QString &part : env.split(QLatin1Char(':'), Qt::SkipEmptyParts))
            roots << part;
    roots << configHome() + QStringLiteral("/lerp/themes");
    roots << dataHome() + QStringLiteral("/lerp/themes");
    const QString repo = repoRoot();
    if (!repo.isEmpty())
        roots << repo + QStringLiteral("/config/themes");
    roots << configHome() + QStringLiteral("/quickshell/Lerp/themes");
    QStringList deduped;
    QSet<QString> seen;
    for (const QString &root : roots) {
        const QString absolute = QDir::cleanPath(QFileInfo(root).absoluteFilePath());
        const QString key = absolute.toLower();
        if (!seen.contains(key)) {
            seen.insert(key);
            deduped << absolute;
        }
    }
    return deduped;
}

bool validId(const QString &value)
{
    static const QRegularExpression id(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]*$"));
    return id.match(value).hasMatch();
}

QString validateDisplayName(const QJsonValue &value, const QString &where)
{
    if (!value.isString() || value.toString().trimmed().isEmpty())
        fail(QStringLiteral("%1: 'name' must be a non-empty string").arg(where));
    const QString name = value.toString();
    if (name.size() > 80)
        fail(QStringLiteral("%1: 'name' is too long").arg(where));
    const QString safe = QStringLiteral(" ._+-(),'&");
    for (const QChar c : name) {
        if (c.unicode() < 32 || c.unicode() == 127)
            fail(QStringLiteral("%1: 'name' contains control characters").arg(where));
        if (!c.isLetterOrNumber() && !safe.contains(c))
            fail(QStringLiteral("%1: 'name' contains unsafe characters").arg(where));
    }
    return name;
}

QJsonObject loadThemeFile(const QString &path, const QString &themeId)
{
    const QFileInfo info(path);
    if (info.isSymLink())
        fail(QStringLiteral("refusing symlink theme file: %1").arg(path));
    if (!info.isFile())
        fail(QStringLiteral("theme is not a regular file: %1").arg(path));
    if (info.size() > 512 * 1024)
        fail(QStringLiteral("theme file is too large: %1").arg(path));
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        fail(QStringLiteral("invalid theme JSON in %1: %2").arg(path, file.errorString()));
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        fail(QStringLiteral("invalid theme JSON in %1: %2").arg(path, error.errorString()));
    const QJsonObject data = document.object();
    QStringList required = {QStringLiteral("name"), QStringLiteral("dark")};
    required += paletteKeys();
    QStringList missing;
    for (const QString &key : required)
        if (!data.contains(key))
            missing << key;
    if (!missing.isEmpty())
        fail(QStringLiteral("%1: missing required key(s): %2").arg(path, missing.join(QStringLiteral(", "))));
    if (!data.value(QStringLiteral("dark")).isBool())
        fail(QStringLiteral("%1: 'dark' must be true or false").arg(path));
    QJsonObject theme;
    theme.insert(QStringLiteral("id"), themeId);
    theme.insert(QStringLiteral("name"), validateDisplayName(data.value(QStringLiteral("name")), path));
    theme.insert(QStringLiteral("dark"), data.value(QStringLiteral("dark")).toBool());
    for (const QString &key : paletteKeys())
        theme.insert(key, normalizeHex(data.value(key), key, path));
    return theme;
}

QList<ThemeEntry> themeEntries()
{
    QList<ThemeEntry> entries;
    QSet<QString> seen;
    for (const QString &root : themeRoots()) {
        if (QFileInfo(root).isSymLink()) {
            warn(QStringLiteral("ignoring symlinked theme directory: %1").arg(root));
            continue;
        }
        for (const QString &sub : {QString(), QStringLiteral("palettes")}) {
            const QString directory = sub.isEmpty() ? root : root + QLatin1Char('/') + sub;
            const QFileInfo dirInfo(directory);
            if (!dirInfo.isDir() || dirInfo.isSymLink())
                continue;
            QStringList names = QDir(directory).entryList({QStringLiteral("*.json")},
                                                          QDir::Files, QDir::Name);
            for (const QString &name : names) {
                const QString stem = QFileInfo(name).completeBaseName();
                if (!validId(stem)) {
                    warn(QStringLiteral("ignoring theme with unsafe file name: %1").arg(name));
                    continue;
                }
                if (seen.contains(stem))
                    continue;
                seen.insert(stem);
                entries.append({stem, directory + QLatin1Char('/') + name});
            }
        }
    }
    return entries;
}

QJsonObject findTheme(const QString &rawName)
{
    QString name = rawName;
    if (!validId(name) || name == QLatin1String(".") || name == QLatin1String(".."))
        fail(QStringLiteral("invalid theme name: '%1'").arg(rawName));
    for (const ThemeEntry &entry : themeEntries())
        if (entry.id == name)
            return loadThemeFile(entry.path, entry.id);
    QStringList searched;
    for (const QString &root : themeRoots())
        searched << root;
    fail(QStringLiteral("theme not found: %1 (searched: %2)")
             .arg(name, searched.join(QStringLiteral(", "))));
}

QString configWallpaper()
{
    const QString path = configHome() + QStringLiteral("/lerp/config.json");
    if (!QFileInfo(path).isFile() || QFileInfo(path).size() > 4 * 1024 * 1024)
        return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject())
        return {};
    for (const QString &section : {QStringLiteral("bar"), QStringLiteral("dock")}) {
        const QJsonObject block = document.object().value(section).toObject();
        const QString value = block.value(QStringLiteral("wallpaperPath")).toString().trimmed();
        if (!value.isEmpty())
            return value;
    }
    return {};
}

CurrentPalette currentPalette()
{
    const QString path = stateFile();
    if (QFileInfo(path).isFile() && !QFileInfo(path).isSymLink()) {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly)) {
            const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
            const QJsonObject state = document.object();
            const QJsonObject palette = state.value(QStringLiteral("palette")).toObject();
            QJsonObject colors;
            for (const QString &key : paletteKeys())
                if (palette.contains(key))
                    colors.insert(key, normalizeHex(palette.value(key), key, path));
            if (colors.size() == paletteKeys().size()) {
                const QString name = state.value(QStringLiteral("name")).isString()
                    ? state.value(QStringLiteral("name")).toString() : QStringLiteral("current");
                bool dark = state.value(QStringLiteral("dark")).isBool()
                    ? state.value(QStringLiteral("dark")).toBool()
                    : relativeLuminance(colors.value(QStringLiteral("background")).toString()) < 0.5;
                return {slugify(name, QStringLiteral("wallpaper"), 48), name, colors, dark};
            }
        }
    }
    const QJsonObject theme = findTheme(QStringLiteral("lerp"));
    QJsonObject colors;
    for (const QString &key : paletteKeys())
        colors.insert(key, theme.value(key));
    return {theme.value(QStringLiteral("id")).toString(),
            theme.value(QStringLiteral("name")).toString(), colors,
            theme.value(QStringLiteral("dark")).toBool()};
}

} // namespace theme_detail
