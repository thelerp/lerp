#include "theme_internal.h"

#include "util.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

namespace theme_detail {

QString qtColors(const QJsonObject &theme, const QString &variant)
{
    QString background = theme.value(QStringLiteral("background")).toString();
    QString surface = theme.value(QStringLiteral("surface")).toString();
    QString foreground = theme.value(QStringLiteral("foreground")).toString();
    const QString accent = theme.value(QStringLiteral("accent")).toString();
    QString high = accent;
    QString highText = readableOn(accent);
    QString text = foreground;
    if (variant == QLatin1String("inactive")) {
        high = mix(accent, background, 0.35);
        highText = foreground;
        text = mix(foreground, background, 0.15);
    } else if (variant == QLatin1String("disabled")) {
        background = mix(background, surface, 0.5);
        surface = mix(surface, background, 0.5);
        text = mix(foreground, background, 0.55);
        high = mix(accent, background, 0.7);
        highText = mix(foreground, background, 0.6);
    }
    const QStringList roles = {
        foreground, surface, mix(surface, QStringLiteral("#ffffff"), 0.25),
        mix(surface, QStringLiteral("#ffffff"), 0.12),
        mix(background, QStringLiteral("#000000"), 0.25),
        mix(background, surface, 0.5), text, readableOn(background), text, surface,
        background, mix(background, QStringLiteral("#000000"), 0.5), high, highText,
        theme.value(QStringLiteral("blue")).toString(),
        theme.value(QStringLiteral("magenta")).toString(), surface, surface, surface,
        foreground, theme.value(QStringLiteral("muted")).toString(), accent,
    };
    QStringList formatted;
    for (const QString &role : roles)
        formatted << QStringLiteral("#ff") + role.mid(1).toLower();
    return formatted.join(QStringLiteral(", "));
}

QHash<QString, QString> buildValues(const QJsonObject &theme)
{
    QHash<QString, QString> values;
    for (const QString &key : paletteKeys())
        values.insert(key, theme.value(key).toString());
    values.insert(QStringLiteral("name"), theme.value(QStringLiteral("name")).toString());
    values.insert(QStringLiteral("id"), theme.value(QStringLiteral("id")).toString());
    const bool dark = theme.value(QStringLiteral("dark")).toBool();
    values.insert(QStringLiteral("mode"), dark ? QStringLiteral("dark") : QStringLiteral("light"));
    values.insert(QStringLiteral("dark"), dark ? QStringLiteral("true") : QStringLiteral("false"));
    values.insert(QStringLiteral("generated_by"), QStringLiteral("lerp-theme"));
    const QString accentForeground = readableOn(theme.value(QStringLiteral("accent")).toString());
    values.insert(QStringLiteral("accent_foreground"), accentForeground);
    values.insert(QStringLiteral("selection_background"), theme.value(QStringLiteral("accent")).toString());
    values.insert(QStringLiteral("selection_foreground"), accentForeground);
    values.insert(QStringLiteral("cursor"), theme.value(QStringLiteral("accent")).toString());
    values.insert(QStringLiteral("cursor_text"), theme.value(QStringLiteral("background")).toString());
    if (dark) {
        values.insert(QStringLiteral("ansi_black"), theme.value(QStringLiteral("background")).toString());
        values.insert(QStringLiteral("ansi_bright_black"), theme.value(QStringLiteral("muted")).toString());
        values.insert(QStringLiteral("ansi_white"), theme.value(QStringLiteral("foreground")).toString());
        values.insert(QStringLiteral("ansi_bright_white"), theme.value(QStringLiteral("foreground")).toString());
    } else {
        values.insert(QStringLiteral("ansi_black"), theme.value(QStringLiteral("foreground")).toString());
        values.insert(QStringLiteral("ansi_bright_black"), theme.value(QStringLiteral("muted")).toString());
        values.insert(QStringLiteral("ansi_white"), theme.value(QStringLiteral("background")).toString());
        values.insert(QStringLiteral("ansi_bright_white"), QStringLiteral("#ffffff"));
    }
    values.insert(QStringLiteral("warning_foreground"), readableOn(theme.value(QStringLiteral("yellow")).toString()));
    values.insert(QStringLiteral("success_foreground"), readableOn(theme.value(QStringLiteral("green")).toString()));
    values.insert(QStringLiteral("error_foreground"), readableOn(theme.value(QStringLiteral("red")).toString()));
    values.insert(QStringLiteral("border"), mix(theme.value(QStringLiteral("surface")).toString(),
                                                theme.value(QStringLiteral("foreground")).toString(), 0.18));
    values.insert(QStringLiteral("border_inactive"), mix(theme.value(QStringLiteral("surface")).toString(),
                                                        theme.value(QStringLiteral("background")).toString(), 0.5));
    values.insert(QStringLiteral("surface_alt"), mix(theme.value(QStringLiteral("surface")).toString(),
                                                    theme.value(QStringLiteral("foreground")).toString(), 0.06));
    values.insert(QStringLiteral("tooltip_background"), theme.value(QStringLiteral("surface")).toString());
    values.insert(QStringLiteral("tooltip_foreground"), theme.value(QStringLiteral("foreground")).toString());
    values.insert(QStringLiteral("qt_active"), qtColors(theme, QStringLiteral("active")));
    values.insert(QStringLiteral("qt_inactive"), qtColors(theme, QStringLiteral("inactive")));
    values.insert(QStringLiteral("qt_disabled"), qtColors(theme, QStringLiteral("disabled")));
    return values;
}

QString renderTemplate(const QString &text, const QHash<QString, QString> &values,
                       const QString &source)
{
    static const QRegularExpression placeholder(
        QStringLiteral("\\{\\{\\s*([A-Za-z0-9_.-]+)\\s*\\}\\}"));
    QString rendered;
    int last = 0;
    auto it = placeholder.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        rendered += text.mid(last, match.capturedStart() - last);
        const QString key = match.captured(1);
        if (!values.contains(key))
            fail(QStringLiteral("%1: unknown placeholder {{{{%2}}}}").arg(source, key));
        const QString value = values.value(key);
        if (value.contains(QLatin1Char('\n')) || value.contains(QLatin1Char('\r'))
            || value.contains(QChar(0))) {
            fail(QStringLiteral("%1: value for {{{{%2}}}} spans lines").arg(source, key));
        }
        rendered += value;
        last = match.capturedEnd();
    }
    rendered += text.mid(last);
    if (rendered.contains(QLatin1String("{{")) || rendered.contains(QLatin1String("}}")))
        fail(QStringLiteral("%1: malformed placeholder (unclosed braces)").arg(source));
    return rendered;
}

QStringList templateDirs()
{
    const QString override = qEnvironmentVariable("LERP_THEME_TEMPLATE_DIR");
    if (!override.isEmpty()) {
        const QString path = QDir::cleanPath(QFileInfo(override).absoluteFilePath());
        if (QFileInfo(path).isSymLink() || !QFileInfo(path).isDir())
            fail(QStringLiteral("LERP_THEME_TEMPLATE_DIR is not a real directory: %1").arg(path));
        return {path};
    }
    QStringList dirs;
    dirs << dataHome() + QStringLiteral("/lerp/themes/templates");
    const QString repo = repoRoot();
    if (!repo.isEmpty())
        dirs << repo + QStringLiteral("/config/themes/templates");
    dirs << configHome() + QStringLiteral("/quickshell/Lerp/themes/templates");
    QStringList deduped;
    QSet<QString> seen;
    for (const QString &dir : dirs) {
        const QString key = QDir::cleanPath(dir).toLower();
        if (!seen.contains(key)) {
            seen.insert(key);
            deduped << dir;
        }
    }
    return deduped;
}

QString findTemplatesDir()
{
    for (const QString &directory : templateDirs()) {
        if (QFileInfo(directory).isSymLink() || !QFileInfo(directory).isDir())
            continue;
        if (QFileInfo(directory + QStringLiteral("/gtk-3.0.css.tpl")).isFile())
            return directory;
    }
    QStringList searched;
    for (const QString &path : templateDirs())
        searched << path;
    fail(QStringLiteral("no template directory found (looked in: %1)")
             .arg(searched.join(QStringLiteral(", "))));
}

QList<QPair<QString, QString>> appTargets()
{
    return {
        {QStringLiteral("gtk-3.0/gtk.css"), QStringLiteral("gtk-3.0.css.tpl")},
        {QStringLiteral("gtk-4.0/gtk.css"), QStringLiteral("gtk-4.0.css.tpl")},
        {QStringLiteral("kitty/lerp-theme.conf"), QStringLiteral("kitty.conf.tpl")},
        {QStringLiteral("foot/lerp-theme.ini"), QStringLiteral("foot.ini.tpl")},
        {QStringLiteral("alacritty/lerp-theme.toml"), QStringLiteral("alacritty.toml.tpl")},
        {QStringLiteral("btop/themes/lerp.theme"), QStringLiteral("btop.theme.tpl")},
        {QStringLiteral("qt6ct/colors/lerp.conf"), QStringLiteral("qt6ct.conf.tpl")},
    };
}

QList<QPair<QString, QString>> infoTargets()
{
    return {{QStringLiteral("lerp/theme/colors.json"), QStringLiteral("colors.json.tpl")},
            {QStringLiteral("lerp/theme/README.md"), QStringLiteral("README.md.tpl")}};
}

QList<Target> userTemplateTargets(const QHash<QString, QString> &values)
{
    const QString directory = configHome() + QStringLiteral("/lerp/templates");
    QList<Target> targets;
    if (!QFileInfo::exists(directory))
        return targets;
    if (QFileInfo(directory).isSymLink())
        fail(QStringLiteral("refusing symlinked template directory: %1").arg(directory));
    if (!QFileInfo(directory).isDir())
        fail(QStringLiteral("template path is not a directory: %1").arg(directory));
    QStringList names = QDir(directory).entryList(QDir::Files | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &name : names) {
        if (!name.endsWith(QLatin1String(".tpl")))
            continue;
        const QString path = directory + QLatin1Char('/') + name;
        if (QFileInfo(path).isSymLink())
            fail(QStringLiteral("refusing symlink template: %1").arg(path));
        if (!QFileInfo(path).isFile())
            fail(QStringLiteral("template is not a regular file: %1").arg(path));
        QString output = name;
        output.chop(4);
        if (output.isEmpty() || !validId(output))
            fail(QStringLiteral("unsafe template output name: %1").arg(name));
        const QString text = readText(path, QStringLiteral("template"));
        targets.append({generatedStateDir() + QLatin1Char('/') + output,
                        renderTemplate(text, values, path), QStringLiteral("state:") + output,
                        stateHome()});
    }
    return targets;
}

} // namespace theme_detail
