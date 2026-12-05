#include "plugin.h"
#include "plugin_internal.h"

#include "io.h"
#include "jsonutil.h"
#include "util.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QVariantList>

#include <algorithm>

using namespace plugin_detail;

namespace {

QJsonObject diagnostic(const QString &path, int line, const QString &code,
                       const QString &message, const QJsonObject &extra = {})
{
    QJsonObject item{
        {QStringLiteral("severity"), QStringLiteral("error")},
        {QStringLiteral("file"), path},
        {QStringLiteral("line"), line},
        {QStringLiteral("column"), 1},
        {QStringLiteral("code"), code},
        {QStringLiteral("message"), message},
    };
    for (auto it = extra.begin(); it != extra.end(); ++it)
        item.insert(it.key(), it.value());
    return item;
}

QList<QPair<int, QString>> codeLines(const QString &text)
{
    QList<QPair<int, QString>> result;
    const QStringList lines = maskQml(text).split(QLatin1Char('\n'));
    result.reserve(lines.size());
    for (int i = 0; i < lines.size(); ++i)
        result.append({i + 1, lines.at(i)});
    return result;
}

bool underPath(const QString &path, const QString &root)
{
    const QString absolute = QFileInfo(path).canonicalFilePath();
    const QString base = QFileInfo(root).canonicalFilePath();
    return absolute == base || absolute.startsWith(base + QLatin1Char('/'));
}

QSet<QString> capabilityFor(const QString &ref, QString *display)
{
    static const QHash<QString, QSet<QString>> modules = {
        {QStringLiteral("Quickshell.Io"),
         {QStringLiteral("exec"), QStringLiteral("files"), QStringLiteral("network"),
          QStringLiteral("clipboard"), QStringLiteral("ipc")}},
        {QStringLiteral("Quickshell.Hyprland"), {QStringLiteral("hyprland")}},
        {QStringLiteral("Quickshell.Wayland"), {QStringLiteral("capture")}},
        {QStringLiteral("Quickshell.execDetached"), {QStringLiteral("exec")}},
    };
    static const QHash<QString, QString> services = {
        {QStringLiteral("Audio"), QStringLiteral("audio")},
        {QStringLiteral("Pipewire"), QStringLiteral("audio")},
        {QStringLiteral("Mpris"), QStringLiteral("audio")},
        {QStringLiteral("Media"), QStringLiteral("audio")},
        {QStringLiteral("Bluetooth"), QStringLiteral("bluetooth")},
        {QStringLiteral("Power"), QStringLiteral("power")},
        {QStringLiteral("UPower"), QStringLiteral("power")},
        {QStringLiteral("Battery"), QStringLiteral("power")},
        {QStringLiteral("Idle"), QStringLiteral("power")},
        {QStringLiteral("Logind"), QStringLiteral("power")},
        {QStringLiteral("Notifications"), QStringLiteral("notifications")},
        {QStringLiteral("Network"), QStringLiteral("network")},
        {QStringLiteral("NetworkManager"), QStringLiteral("network")},
        {QStringLiteral("Clipboard"), QStringLiteral("clipboard")},
        {QStringLiteral("Hyprland"), QStringLiteral("hyprland")},
    };
    if (ref == QLatin1String("Quickshell.execDetached")
        || ref.startsWith(QLatin1String("Quickshell.execDetached."))) {
        *display = QStringLiteral("Quickshell.execDetached");
        return modules.value(QStringLiteral("Quickshell.execDetached"));
    }
    const QStringList parts = ref.split(QLatin1Char('.'));
    if (parts.size() >= 3 && parts.at(1) == QLatin1String("Services")) {
        const QString service = parts.at(2);
        *display = QStringLiteral("Quickshell.Services.") + service;
        const QSet<QString> never = {QStringLiteral("Pam"), QStringLiteral("Secret"),
                                     QStringLiteral("Secrets"), QStringLiteral("Polkit"),
                                     QStringLiteral("Keyring")};
        if (never.contains(service))
            return {};
        if (services.contains(service))
            return {services.value(service)};
        QSet<QString> all;
        for (const QString &c : capabilities())
            all.insert(c);
        return all;
    }
    for (const QString &module : {QStringLiteral("Quickshell.Io"),
                                  QStringLiteral("Quickshell.Hyprland"),
                                  QStringLiteral("Quickshell.Wayland")}) {
        if (ref == module || ref.startsWith(module + QLatin1Char('.'))) {
            *display = module;
            return modules.value(module);
        }
    }
    if (ref == QLatin1String("Quickshell.Services")) {
        *display = ref;
        QSet<QString> all;
        for (const QString &c : capabilities())
            all.insert(c);
        return all;
    }
    display->clear();
    return {};
}

QList<QJsonObject> lintPlugin(const QString &directory, bool builtin, QJsonObject *info)
{
    QList<QJsonObject> diagnostics;
    const QString manifestPath = directory + QStringLiteral("/manifest.json");
    QJsonValue raw;
    QString error;
    readManifest(directory, &raw, &error);
    if (!error.isEmpty()) {
        diagnostics << diagnostic(manifestPath, 1, QStringLiteral("manifest"),
                                  QStringLiteral("cannot read manifest.json: ") + error);
        *info = QJsonObject{{QStringLiteral("dir"), directory},
                            {QStringLiteral("builtin"), builtin},
                            {QStringLiteral("id"), QJsonValue(QJsonValue::Null)},
                            {QStringLiteral("version"), QJsonValue(QJsonValue::Null)},
                            {QStringLiteral("manifestOk"), false},
                            {QStringLiteral("ipc"), QJsonArray()}};
        return diagnostics;
    }
    const QJsonObject manifest = raw.toObject();
    const QStringList errors = validateManifest(raw, builtin);
    for (const QString &item : errors)
        diagnostics << diagnostic(manifestPath, 1, QStringLiteral("manifest"), item);
    const QJsonObject entryPoints = manifest.value(QStringLiteral("entryPoints")).toObject();
    for (auto it = entryPoints.begin(); it != entryPoints.end(); ++it) {
        const QString relative = it.value().toString();
        if (relative.isEmpty() || !safeRelative(relative))
            continue;
        const QString target = directory + QLatin1Char('/') + relative;
        const QString label = QStringLiteral("entryPoints.%1=%2").arg(it.key(), relative);
        QString current = directory;
        bool symlink = false;
        for (const QString &part : relative.split(QLatin1Char('/'))) {
            current += QLatin1Char('/') + part;
            if (QFileInfo(current).isSymLink())
                symlink = true;
        }
        if (!QFileInfo::exists(target))
            diagnostics << diagnostic(manifestPath, 1, QStringLiteral("entry-missing"),
                                      QStringLiteral("entry point not found: ") + label);
        else if (symlink)
            diagnostics << diagnostic(manifestPath, 1, QStringLiteral("entry-symlink"),
                                      QStringLiteral("entry point path contains a symlink: ") + label);
        else if (!QFileInfo(target).isFile())
            diagnostics << diagnostic(manifestPath, 1, QStringLiteral("entry-not-file"),
                                      QStringLiteral("entry point is not a regular file: ") + label);
        else if (!underPath(target, directory))
            diagnostics << diagnostic(manifestPath, 1, QStringLiteral("entry-escape"),
                                      QStringLiteral("entry point escapes the plugin folder: ") + label);
    }
    for (const QString &link : folderSymlinks(directory))
        diagnostics << diagnostic(link, 1, QStringLiteral("symlink"),
                                  QStringLiteral("symlink in plugin folder: ")
                                      + QDir(directory).relativeFilePath(link));

    QStringList caps;
    for (const QJsonValue &value : manifest.value(QStringLiteral("capabilities")).toArray())
        if (value.isString())
            caps << value.toString();
    static const QRegularExpression refRe(
        QStringLiteral("\\bQuickshell(?:\\.[A-Za-z_][A-Za-z0-9_]*)+"));
    QStringList paths;
    QDirIterator it(directory, {QStringLiteral("*.qml"), QStringLiteral("*.js")},
                    QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        if (path.contains(QStringLiteral("/.git/"))
            || path.contains(QStringLiteral("/node_modules/"))
            || path.contains(QStringLiteral("/__pycache__/")))
            continue;
        paths << path;
    }
    std::sort(paths.begin(), paths.end());
    for (const QString &path : paths) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            diagnostics << diagnostic(path, 1, QStringLiteral("read-error"),
                                      QStringLiteral("cannot read file: ") + file.errorString());
            continue;
        }
        const QString text = QString::fromUtf8(file.readAll());
        for (const auto &line : codeLines(text)) {
            QSet<QString> refs;
            auto matches = refRe.globalMatch(line.second);
            while (matches.hasNext())
                refs.insert(matches.next().captured(0));
            QStringList sorted = refs.values();
            std::sort(sorted.begin(), sorted.end());
            for (const QString &ref : sorted) {
                QString display;
                const QSet<QString> required = capabilityFor(ref, &display);
                if (display.isEmpty())
                    continue;
                if (required.isEmpty()) {
                    diagnostics << diagnostic(path, line.first, QStringLiteral("capability"),
                        QStringLiteral("imports %1; authentication/secret services are not "
                                       "exposed to plugins; remove this import").arg(display),
                        QJsonObject{{QStringLiteral("ref"), display},
                                    {QStringLiteral("required"), QJsonArray()},
                                    {QStringLiteral("declared"), QJsonArray::fromStringList(caps)}});
                    continue;
                }
                bool satisfied = false;
                for (const QString &capability : required)
                    if (caps.contains(capability))
                        satisfied = true;
                if (satisfied)
                    continue;
                QStringList assistants;
                for (const QString &candidate : capabilities())
                    if (required.contains(candidate))
                        assistants << candidate;
                const QString hint = assistants.isEmpty()
                    ? required.values().first() : assistants.first();
                QString message = QStringLiteral("imports %1; add capability %2 or avoid this import")
                                      .arg(display, hint);
                if (assistants.size() > 1)
                    message += QStringLiteral(" (alternatives: ")
                        + assistants.mid(1).join(QStringLiteral(", ")) + QLatin1Char(')');
                diagnostics << diagnostic(path, line.first, QStringLiteral("capability"), message,
                    QJsonObject{{QStringLiteral("ref"), display},
                                {QStringLiteral("capability"), hint},
                                {QStringLiteral("required"), QJsonArray::fromStringList(required.values())},
                                {QStringLiteral("declared"), QJsonArray::fromStringList(caps)}});
            }
        }
    }
    const QJsonArray ipcList = ipcTargetDetails(directory, manifest);
    *info = QJsonObject{
        {QStringLiteral("dir"), directory},
        {QStringLiteral("builtin"), builtin},
        {QStringLiteral("id"), manifest.value(QStringLiteral("id")).isString()
             ? manifest.value(QStringLiteral("id")) : QJsonValue(QJsonValue::Null)},
        {QStringLiteral("version"), manifest.value(QStringLiteral("version")).isString()
             ? manifest.value(QStringLiteral("version")) : QJsonValue(QJsonValue::Null)},
        {QStringLiteral("manifestOk"), errors.isEmpty()},
        {QStringLiteral("ipc"), ipcList},
    };
    return diagnostics;
}

} // namespace

int pluginLintMain(const QStringList &arguments)
{
    QString builtinRoot = shellDir() + QStringLiteral("/plugins/builtin");
    QString userRoot = userDir();
    bool json = false;
    QStringList dirs;
    for (int i = 0; i < arguments.size(); ++i) {
        const QString &argument = arguments.at(i);
        if (argument == QLatin1String("--json")) json = true;
        else if (i + 1 < arguments.size() && argument == QLatin1String("--builtin-dir"))
            builtinRoot = arguments.at(++i);
        else if (i + 1 < arguments.size() && argument == QLatin1String("--user-dir"))
            userRoot = arguments.at(++i);
        else if (!argument.startsWith(QLatin1Char('-')))
            dirs << argument;
    }
    QList<QPair<QString, bool>> targets;
    if (!dirs.isEmpty()) {
        for (const QString &dir : dirs)
            targets.append({QFileInfo(dir).absoluteFilePath(), underPath(dir, builtinRoot)});
    } else {
        for (const auto &root : {qMakePair(builtinRoot, true), qMakePair(userRoot, false)}) {
            const QDir dir(root.first);
            if (!dir.exists())
                continue;
            for (const QString &name : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
                if (name.startsWith(QLatin1Char('.')) || name == QLatin1String("builtin")
                    || name == QLatin1String("node_modules"))
                    continue;
                const QString path = dir.filePath(name);
                if (QFileInfo(path + QStringLiteral("/manifest.json")).isFile())
                    targets.append({path, root.second});
            }
        }
    }
    QList<QJsonObject> diagnostics;
    QJsonArray plugins;
    for (const auto &target : targets) {
        QJsonObject info;
        diagnostics += lintPlugin(target.first, target.second, &info);
        plugins.append(info);
    }
    QHash<QString, QList<QPair<QJsonObject, QJsonObject>>> owners;
    for (const QJsonValue &infoValue : plugins) {
        const QJsonObject info = infoValue.toObject();
        for (const QJsonValue &detail : info.value(QStringLiteral("ipc")).toArray())
            owners[detail.toObject().value(QStringLiteral("target")).toString()]
                << qMakePair(info, detail.toObject());
    }
    QStringList targetsSorted = owners.keys();
    std::sort(targetsSorted.begin(), targetsSorted.end());
    for (const QString &target : targetsSorted) {
        const auto entries = owners.value(target);
        QStringList ids;
        for (const auto &entry : entries) {
            const QString id = entry.first.value(QStringLiteral("id")).toString();
            ids << (id.isEmpty() ? entry.first.value(QStringLiteral("dir")).toString() : id);
        }
        ids.removeDuplicates();
        std::sort(ids.begin(), ids.end());
        if (reservedIpc().contains(target)) {
            for (const auto &entry : entries) {
                const QJsonObject detail = entry.second;
                diagnostics << diagnostic(
                    entry.first.value(QStringLiteral("dir")).toString() + QLatin1Char('/')
                        + detail.value(QStringLiteral("file")).toString(),
                    detail.value(QStringLiteral("line")).toInt(),
                    QStringLiteral("ipc-reserved"),
                    QStringLiteral("ipc target %1 is reserved by the shell; choose a "
                                   "plugin-specific target").arg(target),
                    QJsonObject{{QStringLiteral("target"), target}});
            }
        }
        if (ids.size() > 1) {
            for (const auto &entry : entries) {
                const QJsonObject detail = entry.second;
                const QString owner = entry.first.value(QStringLiteral("id")).toString().isEmpty()
                    ? entry.first.value(QStringLiteral("dir")).toString()
                    : entry.first.value(QStringLiteral("id")).toString();
                QStringList others;
                for (const QString &id : ids)
                    if (id != owner) others << id;
                diagnostics << diagnostic(
                    entry.first.value(QStringLiteral("dir")).toString() + QLatin1Char('/')
                        + detail.value(QStringLiteral("file")).toString(),
                    detail.value(QStringLiteral("line")).toInt(),
                    QStringLiteral("ipc-collision"),
                    QStringLiteral("ipc target %1 is also declared by %2; Quickshell targets "
                                   "share one global namespace").arg(target, others.join(QStringLiteral(", "))),
                    QJsonObject{{QStringLiteral("target"), target},
                                {QStringLiteral("owners"), QJsonArray::fromStringList(ids)}});
            }
        }
    }
    int errors = 0;
    for (const QJsonObject &item : diagnostics)
        if (item.value(QStringLiteral("severity")).toString() == QLatin1String("error"))
            ++errors;
    QJsonObject result{
        {QStringLiteral("ok"), errors == 0},
        {QStringLiteral("roots"), QJsonObject{
             {QStringLiteral("builtin"), builtinRoot},
             {QStringLiteral("user"), dirs.isEmpty() ? QJsonValue(userRoot)
                                                        : QJsonValue(QJsonValue::Null)}}},
        {QStringLiteral("plugins"), plugins},
        {QStringLiteral("diagnostics"), QJsonArray::fromVariantList(
             [&diagnostics]() { QVariantList list; for (const QJsonObject &d : diagnostics) list << d.toVariantMap(); return list; }())},
        {QStringLiteral("summary"), QJsonObject{
             {QStringLiteral("plugins"), plugins.size()},
             {QStringLiteral("errors"), errors},
             {QStringLiteral("warnings"), diagnostics.size() - errors}}},
    };
    if (json) {
        out() << jsonPretty(result) << '\n';
    } else {
        for (const QJsonObject &item : diagnostics)
            out() << item.value(QStringLiteral("file")).toString() << ':'
                  << item.value(QStringLiteral("line")).toInt() << ": "
                  << item.value(QStringLiteral("message")).toString() << '\n';
        if (!diagnostics.isEmpty())
            out() << "plugin-lint: " << errors << " error(s) in " << plugins.size()
                  << " plugin(s)\n";
        else
            out() << "plugin-lint: ok (" << plugins.size() << " plugin(s))\n";
    }
    return errors == 0 ? 0 : 1;
}
