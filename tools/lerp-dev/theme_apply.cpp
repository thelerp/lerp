#include "theme_internal.h"

#include "io.h"
#include "jsonutil.h"
#include "util.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>

namespace theme_detail {

void assertInside(const QString &root, const QString &target)
{
    const QString rootAbs = QDir::cleanPath(QFileInfo(root).absoluteFilePath());
    const QString targetAbs = QDir::cleanPath(QFileInfo(target).absoluteFilePath());
    if (targetAbs != rootAbs && !targetAbs.startsWith(rootAbs + QLatin1Char('/')))
        fail(QStringLiteral("refusing path outside %1: %2").arg(root, target));
}

void assertNoSymlinks(const QString &root, const QString &target)
{
    assertInside(root, target);
    const QString rootAbs = QDir::cleanPath(QFileInfo(root).absoluteFilePath());
    const QString relative = QDir(rootAbs).relativeFilePath(QFileInfo(target).absoluteFilePath());
    QString current = rootAbs;
    for (const QString &part : relative.split(QLatin1Char('/'))) {
        if (part.isEmpty())
            continue;
        current += QLatin1Char('/') + part;
        if (QFileInfo(current).isSymLink())
            fail(QStringLiteral("refusing symlinked generated path: %1").arg(current));
    }
}

QByteArray readExisting(const QString &path)
{
    if (QFileInfo(path).isSymLink())
        fail(QStringLiteral("refusing symlinked target: %1").arg(path));
    if (!QFileInfo::exists(path))
        return QByteArray();
    if (!QFileInfo(path).isFile())
        fail(QStringLiteral("target exists but is not a regular file: %1").arg(path));
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        fail(QStringLiteral("cannot read target %1: %2").arg(path, file.errorString()));
    return file.readAll();
}

QString backupPath(const QString &path) { return path + QStringLiteral(".lerp-backup"); }

void backupOnce(const QString &path)
{
    const QString backup = backupPath(path);
    if (QFileInfo(backup).isSymLink())
        fail(QStringLiteral("refusing symlinked backup path: %1").arg(backup));
    if (QFileInfo::exists(backup)) {
        if (!QFileInfo(backup).isFile())
            fail(QStringLiteral("backup path is not a regular file: %1").arg(backup));
        return;
    }
    QFile::copy(path, backup);
}

QString writeAtomic(const QString &path, const QString &content, const QString &root, bool backup)
{
    const QByteArray data = content.toUtf8();
    assertNoSymlinks(root, path);
    const bool exists = QFileInfo::exists(path);
    const QByteArray existing = readExisting(path);
    if (exists && existing == data)
        return QStringLiteral("unchanged");
    if (exists && backup)
        backupOnce(path);
    QDir().mkpath(QFileInfo(path).absolutePath());
    assertNoSymlinks(root, path);
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        fail(QStringLiteral("cannot write %1: %2").arg(path, file.errorString()));
    if (file.write(data) != data.size()) {
        file.cancelWriting();
        fail(QStringLiteral("cannot write %1: %2").arg(path, file.errorString()));
    }
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner
                        | QFileDevice::ReadGroup | QFileDevice::ReadOther);
    if (!file.commit())
        fail(QStringLiteral("cannot write %1: %2").arg(path, file.errorString()));
    return QStringLiteral("changed");
}

Plan planStatus(const QString &path, const QString &content, const QString &root)
{
    assertNoSymlinks(root, path);
    const bool exists = QFileInfo::exists(path);
    const QByteArray existing = readExisting(path);
    if (!exists)
        return {QStringLiteral("changed"), false};
    if (existing == content.toUtf8())
        return {QStringLiteral("unchanged"), false};
    const QString backup = backupPath(path);
    if (QFileInfo(backup).isSymLink())
        fail(QStringLiteral("refusing symlinked backup path: %1").arg(backup));
    if (QFileInfo::exists(backup) && !QFileInfo(backup).isFile())
        fail(QStringLiteral("backup path is not a regular file: %1").arg(backup));
    return {QStringLiteral("changed"), !QFileInfo::exists(backup)};
}

int syncShell(const QJsonObject &theme)
{
    const QString qs = qEnvironmentVariable("LERP_THEME_QS", QStringLiteral("qs"));
    if (QStandardPaths::findExecutable(qs).isEmpty()) {
        warn(QStringLiteral("%1 not found; skipped the Lerp accent update (app themes were written)").arg(qs));
        return 0;
    }
    QProcess probe;
    probe.start(qs, {QStringLiteral("-c"), QStringLiteral("Lerp"), QStringLiteral("ipc"),
                     QStringLiteral("show")});
    if (!probe.waitForFinished(4000)) {
        probe.kill();
        warn(QStringLiteral("could not query Lerp IPC; app themes were written"));
        return 0;
    }
    if (probe.exitCode() != 0) {
        warn(QStringLiteral("Lerp is not running or IPC is unavailable; app themes were written"));
        return 0;
    }
    const QString mode = theme.value(QStringLiteral("dark")).toBool() ? QStringLiteral("dark")
                                                                     : QStringLiteral("light");
    const QString accent = theme.value(QStringLiteral("accent")).toString();
    const QList<QStringList> calls = {
        {QStringLiteral("bar"), QStringLiteral("accent"), accent},
        {QStringLiteral("bar"), QStringLiteral("appearanceMode"), mode},
        {QStringLiteral("bar"), QStringLiteral("darkMode"), theme.value(QStringLiteral("dark")).toBool() ? QStringLiteral("true") : QStringLiteral("false")},
        {QStringLiteral("dock"), QStringLiteral("accent"), accent},
        {QStringLiteral("dock"), QStringLiteral("appearanceMode"), mode},
        {QStringLiteral("dock"), QStringLiteral("darkMode"), theme.value(QStringLiteral("dark")).toBool() ? QStringLiteral("true") : QStringLiteral("false")},
    };
    for (const QStringList &call : calls) {
        QProcess process;
        QStringList arguments = {QStringLiteral("-c"), QStringLiteral("Lerp"),
                                 QStringLiteral("ipc"), QStringLiteral("call"),
                                 QStringLiteral("config"), QStringLiteral("set")};
        arguments += call;
        process.start(qs, arguments);
        if (!process.waitForFinished(4000)) {
            process.kill();
            warn(QStringLiteral("Lerp IPC failed; app themes were written"));
            return 0;
        }
        const QString reply = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
        if (process.exitCode() != 0 || reply.toLower() == QLatin1String("false")) {
            warn(QStringLiteral("Lerp rejected config set %1 %2; app themes were written")
                     .arg(call.at(0), call.at(1)));
            return 0;
        }
    }
    out() << programName() << ": shell accent synced over IPC (" << accent << ", " << mode << ")\n";
    return 0;
}

int applyPalette(const QString &themeId, const QString &displayName, const QJsonObject &colors,
                 bool dark, const QString &source, const QString &wallpaper, bool dryRun,
                 bool noShell, bool noApps)
{
    QJsonObject theme;
    theme.insert(QStringLiteral("id"), slugify(themeId, QStringLiteral("wallpaper"), 48));
    theme.insert(QStringLiteral("name"), displayName);
    theme.insert(QStringLiteral("dark"), dark);
    validateDisplayName(QJsonValue(displayName), QStringLiteral("generated palette"));
    QStringList missing;
    for (const QString &key : paletteKeys())
        if (!colors.contains(key))
            missing << key;
    if (!missing.isEmpty())
        fail(QStringLiteral("generated palette is missing: %1").arg(missing.join(QStringLiteral(", "))));
    for (const QString &key : paletteKeys())
        theme.insert(key, normalizeHex(colors.value(key), key, QStringLiteral("generated palette")));
    const QHash<QString, QString> values = buildValues(theme);
    const QString templates = findTemplatesDir();
    const QString configRoot = configHome();
    QList<Target> targets;
    QList<QPair<QString, QString>> selected = infoTargets();
    if (!noApps) {
        selected = appTargets();
        selected += infoTargets();
    }
    for (const auto &entry : selected) {
        const QString content = renderTemplate(
            readText(templates + QLatin1Char('/') + entry.second, QStringLiteral("template")),
            values, QStringLiteral("templates/") + entry.second);
        targets.append({configRoot + QLatin1Char('/') + entry.first, content, entry.first, configRoot});
    }
    if (!noApps)
        targets += userTemplateTargets(values);

    QJsonObject palette;
    for (const QString &key : paletteKeys())
        palette.insert(key, theme.value(key));
    QJsonObject state;
    state.insert(QStringLiteral("version"), 1);
    state.insert(QStringLiteral("name"), displayName);
    state.insert(QStringLiteral("source"), source);
    state.insert(QStringLiteral("dark"), dark);
    state.insert(QStringLiteral("accent"), theme.value(QStringLiteral("accent")));
    state.insert(QStringLiteral("palette"), palette);
    state.insert(QStringLiteral("wallpaper"), wallpaper.isEmpty() ? QJsonValue(QJsonValue::Null)
                                                                  : QJsonValue(wallpaper));
    state.insert(QStringLiteral("appliedAt"),
                 QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyy-MM-dd'T'HH:mm:ss'Z'")));
    QStringList relatives;
    for (const Target &target : targets)
        relatives << target.relative;
    state.insert(QStringLiteral("targets"), QJsonArray::fromStringList(relatives));
    const QString stateText = jsonPretty(state) + QLatin1Char('\n');
    const QString statePath = stateFile();

    if (dryRun) {
        for (const Target &target : targets) {
            const Plan plan = planStatus(target.path, target.content, target.root);
            out() << plan.status.leftJustified(9, QLatin1Char(' ')) << ' ' << target.path << '\n';
            if (plan.wouldBackup)
                out() << QStringLiteral("backup    ") << backupPath(target.path)
                      << QStringLiteral(" (would be created)\n");
        }
        const Plan plan = planStatus(statePath, stateText, stateHome());
        out() << plan.status.leftJustified(9, QLatin1Char(' ')) << ' ' << statePath << '\n';
        out() << "dry-run: no files written\n";
        return 0;
    }
    for (const Target &target : targets)
        planStatus(target.path, target.content, target.root);
    planStatus(statePath, stateText, stateHome());

    int changed = 0;
    for (const Target &target : targets) {
        const QString status = writeAtomic(target.path, target.content, target.root);
        if (status == QLatin1String("changed"))
            ++changed;
        out() << status.leftJustified(9, QLatin1Char(' ')) << ' ' << target.path << '\n';
    }
    assertNoSymlinks(stateHome(), statePath);
    const QString stateStatus = writeAtomic(statePath, stateText, stateHome(), false);
    out() << stateStatus.leftJustified(9, QLatin1Char(' ')) << ' ' << statePath << '\n';
    out() << programName() << ": applied " << displayName << " ("
          << (dark ? QStringLiteral("dark") : QStringLiteral("light")) << "), "
          << theme.value(QStringLiteral("accent")).toString() << "; " << changed
          << " file(s) changed\n";
    if (!noShell)
        syncShell(theme);
    return 0;
}

} // namespace theme_detail
