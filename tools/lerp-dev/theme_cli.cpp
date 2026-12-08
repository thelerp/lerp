#include "theme.h"
#include "theme_internal.h"

#include "io.h"
#include "jsonutil.h"
#include "util.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>

#include <unistd.h>

#include <algorithm>

using namespace theme_detail;

namespace {

QString swatch(const QString &value)
{
    if (!isatty(STDOUT_FILENO) || !qEnvironmentVariableIsEmpty("NO_COLOR"))
        return {};
    const Rgb rgb = hexToRgb(value);
    return QStringLiteral("  \033[48;2;%1;%2;%3m    \033[0m")
        .arg(int(rgb.r)).arg(int(rgb.g)).arg(int(rgb.b));
}

int cmdList()
{
    QList<ThemeEntry> entries = themeEntries();
    QList<QPair<QString, QJsonObject>> themes;
    for (const ThemeEntry &entry : entries) {
        try {
            themes.append({entry.id, loadThemeFile(entry.path, entry.id)});
        } catch (const ThemeError &error) {
            warn(error.message);
        }
    }
    std::sort(themes.begin(), themes.end(), [](const auto &a, const auto &b) {
        return a.first < b.first;
    });
    if (themes.isEmpty()) {
        QStringList roots;
        for (const QString &root : themeRoots())
            roots << root;
        err() << programName() << ": no themes found (searched: "
              << roots.join(QStringLiteral(", ")) << ")\n";
        return 1;
    }
    for (const auto &item : themes) {
        const QJsonObject theme = item.second;
        const QString name = theme.value(QStringLiteral("name")).toString();
        const QString suffix = name == item.first ? QString() : QStringLiteral("  ") + name;
        const QString mode = theme.value(QStringLiteral("dark")).toBool()
            ? QStringLiteral("dark") : QStringLiteral("light");
        out() << item.first.leftJustified(12, QLatin1Char(' ')) << ' '
              << mode.leftJustified(5, QLatin1Char(' ')) << ' '
              << theme.value(QStringLiteral("accent")).toString() << suffix << '\n';
    }
    return 0;
}

int cmdCurrent(bool json)
{
    const QString path = stateFile();
    if (!QFileInfo(path).isFile()) {
        err() << programName() << ": no theme applied (" << path << " does not exist)\n";
        return 1;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        err() << programName() << ": cannot read " << path << '\n';
        return 1;
    }
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject()) {
        err() << programName() << ": invalid state in " << path << '\n';
        return 1;
    }
    if (json) {
        out() << jsonPretty(document.object()) << '\n';
        return 0;
    }
    const QJsonObject state = document.object();
    out() << "name: " << state.value(QStringLiteral("name")).toString(QStringLiteral("?")) << '\n';
    out() << "mode: " << (state.value(QStringLiteral("dark")).toBool() ? QStringLiteral("dark") : QStringLiteral("light")) << '\n';
    out() << "accent: " << state.value(QStringLiteral("accent")).toString(QStringLiteral("?")) << '\n';
    out() << "source: " << state.value(QStringLiteral("source")).toString(QStringLiteral("?")) << '\n';
    out() << "applied: " << state.value(QStringLiteral("appliedAt")).toString(QStringLiteral("?")) << '\n';
    return 0;
}

int cmdShow(const QString &name, bool json)
{
    const QJsonObject theme = findTheme(name);
    if (json) {
        out() << jsonPretty(theme) << '\n';
        return 0;
    }
    out() << theme.value(QStringLiteral("id")).toString() << " ("
          << theme.value(QStringLiteral("name")).toString() << ")\n";
    out() << "mode: " << (theme.value(QStringLiteral("dark")).toBool() ? QStringLiteral("dark") : QStringLiteral("light")) << '\n';
    for (const QString &key : paletteKeys()) {
        const QString value = theme.value(key).toString();
        out() << key.leftJustified(11, QLatin1Char(' ')) << ' ' << value << swatch(value) << '\n';
    }
    return 0;
}

int cmdValidate(const QString &name)
{
    QStringList names;
    if (!name.isEmpty()) {
        names << name;
    } else {
        for (const ThemeEntry &entry : themeEntries())
            names << entry.id;
    }
    if (names.isEmpty()) {
        err() << programName() << ": no themes found\n";
        return 1;
    }
    QString templates;
    QString templatesError;
    try {
        templates = findTemplatesDir();
    } catch (const ThemeError &error) {
        templatesError = error.message;
    }
    int failed = 0;
    for (const QString &themeName : names) {
        try {
            const QJsonObject theme = findTheme(themeName);
            if (templates.isEmpty())
                fail(templatesError.isEmpty() ? QStringLiteral("no templates") : templatesError);
            const QHash<QString, QString> values = buildValues(theme);
            for (const auto &entry : appTargets() + infoTargets()) {
                renderTemplate(readText(templates + QLatin1Char('/') + entry.second,
                                        QStringLiteral("template")),
                               values, QStringLiteral("templates/") + entry.second);
            }
        } catch (const ThemeError &error) {
            out() << "FAIL " << themeName << ": " << error.message << '\n';
            ++failed;
            continue;
        }
        const QJsonObject theme = findTheme(themeName);
        out() << "OK   " << themeName << " (" << theme.value(QStringLiteral("name")).toString()
              << ", " << (theme.value(QStringLiteral("dark")).toBool() ? QStringLiteral("dark") : QStringLiteral("light")) << ")\n";
    }
    return failed ? 1 : 0;
}

int cmdApply(const QString &name, bool dryRun, bool noShell, bool noApps,
             const QString &wallpaperPath)
{
    const QJsonObject theme = findTheme(name);
    QJsonObject colors;
    for (const QString &key : paletteKeys())
        colors.insert(key, theme.value(key));
    QString wallpaper;
    if (!wallpaperPath.isEmpty()) {
        const QString path = QFileInfo(wallpaperPath).absoluteFilePath();
        try {
            const DerivedPalette derived = extractPalette(path, theme.value(QStringLiteral("accent")).toString());
            colors.insert(QStringLiteral("accent"), derived.accent);
            wallpaper = path;
        } catch (const ThemeError &error) {
            warn(QStringLiteral("%1; keeping the %2 palette").arg(error.message, theme.value(QStringLiteral("name")).toString()));
        }
    }
    return applyPalette(theme.value(QStringLiteral("id")).toString(),
                        theme.value(QStringLiteral("name")).toString(), colors,
                        theme.value(QStringLiteral("dark")).toBool(), QStringLiteral("theme"),
                        wallpaper, dryRun, noShell, noApps);
}

int cmdFromWallpaper(const QString &explicitPath, const QString &displayName, bool dryRun,
                     bool noShell, bool noApps)
{
    const CurrentPalette fallback = currentPalette();
    QString wallpaper = explicitPath.isEmpty() ? configWallpaper() : explicitPath;
    const QString name = displayName.isEmpty() ? QStringLiteral("Wallpaper") : displayName;
    validateDisplayName(QJsonValue(name), QStringLiteral("from-wallpaper"));
    if (!explicitPath.isEmpty() && !QFileInfo::exists(explicitPath))
        fail(QStringLiteral("wallpaper not found: %1").arg(explicitPath));
    if (wallpaper.isEmpty()) {
        warn(QStringLiteral("no wallpaper given and bar.wallpaperPath is empty; using the current palette"));
        return applyPalette(fallback.id, name, fallback.colors, fallback.dark,
                            QStringLiteral("wallpaper-fallback"), QString(),
                            dryRun, noShell, noApps);
    }
    const QString path = QFileInfo(wallpaper).absoluteFilePath();
    try {
        const DerivedPalette derived = extractPalette(path, fallback.colors.value(QStringLiteral("accent")).toString());
        return applyPalette(slugify(name, QStringLiteral("wallpaper"), 48), name, derived.colors, derived.dark,
                            QStringLiteral("wallpaper"), path, dryRun, noShell, noApps);
    } catch (const ThemeError &error) {
        warn(QStringLiteral("%1; using the current palette (%2)").arg(error.message, fallback.name));
        return applyPalette(slugify(name, QStringLiteral("wallpaper"), 48), name, fallback.colors, fallback.dark,
                            QStringLiteral("wallpaper-fallback"), path, dryRun, noShell, noApps);
    }
}

QString usage()
{
    return QStringLiteral(
        "usage: lerp-theme <command>\n"
        "  list\n"
        "  current [--json]\n"
        "  show <name> [--json]\n"
        "  validate [<name>]\n"
        "  apply <name> [--dry-run] [--no-shell] [--no-apps] [--wallpaper PATH]\n"
        "  from-wallpaper [PATH] [--dry-run] [--name NAME] [--no-shell] [--no-apps]");
}

struct ParsedThemeArgs {
    QString positional;
    QString optValue;
    bool json = false;
    bool dryRun = false;
    bool noShell = false;
    bool noApps = false;
};

bool parseThemeArgs(const QString &command, const QStringList &rest, bool allowJson,
                    bool allowApplyFlags, const QString &valueOpt, const QString &valueLabel,
                    ParsedThemeArgs *parsed)
{
    const QString valuePrefix = valueOpt.isEmpty() ? QString() : valueOpt + QLatin1Char('=');
    bool endOfFlags = false;
    for (int i = 0; i < rest.size(); ++i) {
        const QString &arg = rest.at(i);
        if (!endOfFlags && arg == QLatin1String("--")) {
            endOfFlags = true;
        } else if (!endOfFlags && allowJson && arg == QLatin1String("--json")) {
            parsed->json = true;
        } else if (!endOfFlags && allowApplyFlags && arg == QLatin1String("--dry-run")) {
            parsed->dryRun = true;
        } else if (!endOfFlags && allowApplyFlags && arg == QLatin1String("--no-shell")) {
            parsed->noShell = true;
        } else if (!endOfFlags && allowApplyFlags && arg == QLatin1String("--no-apps")) {
            parsed->noApps = true;
        } else if (!endOfFlags && !valueOpt.isEmpty() && arg == valueOpt) {
            if (i + 1 >= rest.size()) {
                err() << programName() << ": error: " << valueOpt << " requires a " << valueLabel << '\n';
                return false;
            }
            parsed->optValue = rest.at(++i);
        } else if (!endOfFlags && !valuePrefix.isEmpty() && arg.startsWith(valuePrefix)) {
            parsed->optValue = arg.mid(valuePrefix.size());
        } else if (!endOfFlags && arg.startsWith(QLatin1Char('-'))) {
            err() << programName() << ": error: unknown option for " << command << ": " << arg << '\n';
            return false;
        } else if (parsed->positional.isEmpty()) {
            parsed->positional = arg;
        }
    }
    return true;
}

} // namespace

int themeMain(const QStringList &arguments)
{
    try {
        if (arguments.isEmpty()) {
            err() << usage() << '\n';
            return 2;
        }
        if (arguments.first() == QLatin1String("-h") || arguments.first() == QLatin1String("--help")) {
            out() << usage() << '\n';
            return 0;
        }
        const QString command = arguments.first();
        const QStringList rest = arguments.mid(1);
        if (command == QLatin1String("list"))
            return cmdList();
        if (command == QLatin1String("current"))
            return cmdCurrent(rest.contains(QStringLiteral("--json")));
        if (command == QLatin1String("show")) {
            ParsedThemeArgs parsed;
            if (!parseThemeArgs(command, rest, true, false, {}, {}, &parsed))
                return 2;
            if (parsed.positional.isEmpty()) {
                err() << programName() << ": error: show needs a theme name\n";
                return 2;
            }
            return cmdShow(parsed.positional, parsed.json);
        }
        if (command == QLatin1String("validate")) {
            ParsedThemeArgs parsed;
            if (!parseThemeArgs(command, rest, false, false, {}, {}, &parsed))
                return 2;
            return cmdValidate(parsed.positional);
        }
        if (command == QLatin1String("apply")) {
            ParsedThemeArgs parsed;
            if (!parseThemeArgs(command, rest, false, true, QStringLiteral("--wallpaper"),
                                QStringLiteral("path"), &parsed))
                return 2;
            if (parsed.positional.isEmpty()) {
                err() << programName() << ": error: apply needs a theme name\n";
                return 2;
            }
            return cmdApply(parsed.positional, parsed.dryRun, parsed.noShell, parsed.noApps,
                            parsed.optValue);
        }
        if (command == QLatin1String("from-wallpaper")) {
            ParsedThemeArgs parsed;
            if (!parseThemeArgs(command, rest, false, true, QStringLiteral("--name"),
                                QStringLiteral("value"), &parsed))
                return 2;
            return cmdFromWallpaper(parsed.positional, parsed.optValue, parsed.dryRun,
                                    parsed.noShell, parsed.noApps);
        }
        err() << programName() << ": error: unknown command: " << command << '\n';
        err() << usage() << '\n';
        return 2;
    } catch (const ThemeError &error) {
        err() << programName() << ": error: " << error.message << '\n';
        return 2;
    }
}
