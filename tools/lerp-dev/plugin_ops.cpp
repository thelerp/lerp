#include "plugin_internal.h"

#include "io.h"
#include "jsonutil.h"
#include "util.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTextStream>
#include <QUrl>

namespace plugin_detail {

namespace {

QProcessEnvironment gitEnv()
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    return env;
}

QStringList gitSymlinkEntries(const QString &repoDir)
{
    QProcess ls;
    ls.setProcessEnvironment(gitEnv());
    ls.start(QStringLiteral("git"),
             gitSafeArgs(true)
                 + QStringList{QStringLiteral("-C"), repoDir, QStringLiteral("ls-files"),
                               QStringLiteral("-s")});
    ls.waitForFinished(10000);
    if (ls.exitCode() != 0)
        return {};
    QStringList symlinks;
    const QString text = QString::fromUtf8(ls.readAllStandardOutput());
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        if (!line.startsWith(QLatin1String("120000 ")))
            continue;
        const int tab = line.indexOf(QLatin1Char('\t'));
        symlinks << (tab >= 0 ? line.mid(tab + 1) : line);
    }
    return symlinks;
}

QStringList lintErrorMessages(const QString &directory)
{
    QStringList errs;
    for (const QJsonObject &diag : lintPluginDir(directory, false)) {
        if (diag.value(QStringLiteral("severity")).toString() != QLatin1String("error"))
            continue;
        errs << QStringLiteral("[%1] %2:%3: %4")
                    .arg(diag.value(QStringLiteral("code")).toString(),
                         QDir(directory).relativeFilePath(diag.value(QStringLiteral("file")).toString()))
                    .arg(diag.value(QStringLiteral("line")).toInt())
                    .arg(diag.value(QStringLiteral("message")).toString());
    }
    return errs;
}

} // namespace

QStringList gitSafeArgs(bool allowLocal)
{
    QStringList args = {
        QStringLiteral("-c"), QStringLiteral("protocol.ext.allow=never"),
        QStringLiteral("-c"), QStringLiteral("core.fsmonitor=false"),
        QStringLiteral("-c"), QStringLiteral("core.hooksPath=/dev/null"),
        QStringLiteral("-c"), QStringLiteral("core.symlinks=false"),
        QStringLiteral("-c"), QStringLiteral("submodule.recurse=false"),
        QStringLiteral("-c"), QStringLiteral("credential.helper="),
    };
    if (!allowLocal)
        args << QStringLiteral("-c") << QStringLiteral("protocol.file.allow=never");
    return args;
}

bool validGitRev(const QString &rev)
{
    if (rev.isEmpty() || rev.startsWith(QLatin1Char('-')) || rev.contains(QStringLiteral("..")))
        return false;
    static const QRegularExpression revRe(QStringLiteral("^[A-Za-z0-9._/-]+$"));
    return revRe.match(rev).hasMatch();
}

bool validPluginUrl(const QString &url, bool allowLocal, QString *error)
{
    if (url.isEmpty() || url.startsWith(QLatin1Char('-'))) {
        *error = QStringLiteral("invalid plugin URL: must not be empty or start with '-'");
        return false;
    }
    for (const QChar c : url) {
        if (c.unicode() < 32 || c.unicode() == 127) {
            *error = QStringLiteral("invalid plugin URL: contains control characters");
            return false;
        }
    }
    const QUrl parsed(url);
    if (!parsed.userInfo().isEmpty()) {
        *error = QStringLiteral("refusing plugin URL with embedded credentials");
        return false;
    }
    const QString scheme = parsed.scheme().toLower();
    if (scheme == QLatin1String("https")) {
        if (!parsed.isValid() || parsed.host().isEmpty()) {
            *error = QStringLiteral("invalid https plugin URL: ") + url;
            return false;
        }
        return true;
    }
    if (allowLocal) {
        if (scheme == QLatin1String("file")) {
            if (!parsed.host().isEmpty() && parsed.host() != QLatin1String("localhost")) {
                *error = QStringLiteral("unsupported file URL host: ") + parsed.host();
                return false;
            }
            if (parsed.toLocalFile().isEmpty()) {
                *error = QStringLiteral("invalid file plugin URL: ") + url;
                return false;
            }
            return true;
        }
        if (scheme.isEmpty())
            return true;
    }
    *error = QStringLiteral("refusing non-https plugin URL (pass --allow-local or set "
                            "LERP_PLUGIN_ALLOW_LOCAL=1 for local repositories): ")
        + url;
    return false;
}

void stripGitHooks(const QString &repoDir)
{
    const QString hooksPath = repoDir + QStringLiteral("/.git/hooks");
    const QFileInfo info(hooksPath);
    if (info.isSymLink() || info.isFile())
        QFile::remove(hooksPath);
    else if (info.isDir())
        QDir(hooksPath).removeRecursively();
}

QString gitHead(const QString &path)
{
    QProcess process;
    process.start(QStringLiteral("git"),
                  gitSafeArgs()
                      + QStringList{QStringLiteral("-C"), path, QStringLiteral("rev-parse"),
                                    QStringLiteral("HEAD")});
    process.waitForFinished(10000);
    return process.exitCode() == 0 ? QString::fromUtf8(process.readAllStandardOutput()).trimmed()
                                   : QString();
}

bool copyTree(const QString &source, const QString &destination, QString *error)
{
    const QString sourceRoot = QFileInfo(source).canonicalFilePath();
    if (sourceRoot.isEmpty()) {
        *error = QStringLiteral("cannot resolve source directory: ") + source;
        return false;
    }
    if (!QDir().mkpath(destination)) {
        *error = QStringLiteral("cannot create ") + destination;
        return false;
    }
    QDirIterator it(source, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        const QString relative = QDir(source).relativeFilePath(path);
        if (relative == QLatin1String(".git/hooks")
            || relative.startsWith(QLatin1String(".git/hooks/")))
            continue;
        const QFileInfo info(path);
        if (info.isSymLink()) {
            *error = QStringLiteral("refusing symlink in plugin tree: ") + relative;
            return false;
        }
        const QString canonical = info.canonicalFilePath();
        if (canonical != sourceRoot && !canonical.startsWith(sourceRoot + QLatin1Char('/'))) {
            *error = QStringLiteral("refusing path escaping plugin tree: ") + relative;
            return false;
        }
        const QString target = destination + QLatin1Char('/') + relative;
        if (info.isDir()) {
            if (!QDir().mkpath(target)) {
                *error = QStringLiteral("cannot create ") + target;
                return false;
            }
        } else if (info.isFile()) {
            if (!QFile::copy(path, target)) {
                *error = QStringLiteral("cannot copy ") + path;
                return false;
            }
        } else {
            *error = QStringLiteral("refusing special file in plugin tree: ") + relative;
            return false;
        }
    }
    return true;
}

int pluginAdd(const QString &url, bool enable, bool assumeYes, const QString &rev,
              const QString &expectId, bool allowLocal)
{
    const bool localAllowed = allowLocal
        || qEnvironmentVariable("LERP_PLUGIN_ALLOW_LOCAL") == QLatin1String("1");
    QString urlError;
    if (!validPluginUrl(url, localAllowed, &urlError)) {
        out() << urlError << '\n';
        return 1;
    }
    if (!rev.isEmpty() && !validGitRev(rev)) {
        out() << "invalid git revision: " << rev << '\n';
        return 1;
    }
    if (!assumeYes) {
        out() << "Plugins are unsandboxed QML that runs inside the shell with your user rights.\n";
        out() << "Source: " << url << '\n';
        out() << "Continue? [y/N] ";
        out().flush();
        QTextStream input(stdin);
        const QString answer = input.readLine().trimmed().toLower();
        if (answer != QLatin1String("y") && answer != QLatin1String("yes")) {
            out() << "aborted\n";
            return 1;
        }
    }
    if (!QDir().mkpath(userDir())) {
        out() << "cannot create " << userDir() << '\n';
        return 1;
    }
    QTemporaryDir staging(userDir() + QStringLiteral("/.staging-XXXXXX"));
    if (!staging.isValid()) {
        out() << "cannot create staging directory: " << staging.errorString() << '\n';
        return 1;
    }
    const auto abort = [](const QString &message) {
        out() << message << '\n';
        return 1;
    };
    const QString target = staging.filePath(QStringLiteral("clone"));
    QProcess clone;
    clone.setProcessEnvironment(gitEnv());
    clone.start(QStringLiteral("git"),
                gitSafeArgs(localAllowed)
                    + QStringList{QStringLiteral("clone"), QStringLiteral("--depth"),
                                  QStringLiteral("1"), QStringLiteral("--"), url, target});
    clone.waitForFinished(-1);
    if (clone.exitCode() != 0)
        return abort(QString::fromUtf8(clone.readAllStandardError()).trimmed());
    if (!rev.isEmpty()) {
        QProcess fetch;
        fetch.setProcessEnvironment(gitEnv());
        fetch.start(QStringLiteral("git"),
                    gitSafeArgs(localAllowed)
                        + QStringList{QStringLiteral("-C"), target, QStringLiteral("fetch"),
                                      QStringLiteral("--depth"), QStringLiteral("1"),
                                      QStringLiteral("origin"), QStringLiteral("--"), rev});
        fetch.waitForFinished(-1);
        if (fetch.exitCode() != 0)
            return abort(QString::fromUtf8(fetch.readAllStandardError()).trimmed());
        QProcess checkout;
        checkout.setProcessEnvironment(gitEnv());
        checkout.start(QStringLiteral("git"),
                       gitSafeArgs(localAllowed)
                           + QStringList{QStringLiteral("-C"), target, QStringLiteral("checkout"),
                                         QStringLiteral("--detach"), QStringLiteral("FETCH_HEAD")});
        checkout.waitForFinished(-1);
        if (checkout.exitCode() != 0)
            return abort(QString::fromUtf8(checkout.readAllStandardError()).trimmed());
    }
    stripGitHooks(target);
    QJsonValue raw;
    QString error;
    const QJsonObject manifest = readManifest(target, &raw, &error);
    if (!error.isEmpty())
        return abort(QStringLiteral("not a plugin (manifest.json): ") + error);
    if (manifest.contains(QStringLiteral("clonedFrom"))
        || manifest.contains(QStringLiteral("cloneRestoresSource")))
        return abort(QStringLiteral("refusing remote plugin declaring reserved clone provenance fields (clonedFrom/cloneRestoresSource)"));
    QStringList caps;
    for (const QJsonValue &cap : manifest.value(QStringLiteral("capabilities")).toArray())
        if (cap.isString()) caps << cap.toString();
    out() << "Requested capabilities: "
          << (caps.isEmpty() ? QStringLiteral("none") : caps.join(QStringLiteral(", "))) << '\n';
    out() << "Capabilities are declarations, not a sandbox; review the repository before enabling.\n";
    QStringList errors = validateDir(target, false, true, false);
    for (const QString &link : gitSymlinkEntries(target))
        errors << QStringLiteral("symlink in plugin folder: ") + link;
    errors += lintErrorMessages(target);
    if (!errors.isEmpty())
        return abort(QStringLiteral("invalid:\n  ") + errors.join(QStringLiteral("\n  ")));
    const QString id = manifest.value(QStringLiteral("id")).toString();
    if (!expectId.isEmpty() && id != expectId)
        return abort(QStringLiteral("manifest id %1 does not match the expected id %2; nothing installed")
                         .arg(id, expectId));
    const QString destination = userDir() + QLatin1Char('/') + id;
    if (QFileInfo::exists(destination))
        return abort(QStringLiteral("already installed: ") + id);
    QString copyError;
    if (!copyTree(target, destination, &copyError)) {
        QDir(destination).removeRecursively();
        return abort(copyError);
    }
    staging.remove();
    const QString head = gitHead(destination);
    writePin(destination, url, rev.isEmpty() ? head : rev);
    out() << "installed " << id << " -> " << destination;
    if (!head.isEmpty())
        out() << " @" << (rev.isEmpty() ? head : rev).left(12);
    out() << '\n';
    if (enable)
        setEnabledState(id, true);
    return 0;
}

int pluginRemove(const QString &id)
{
    if (id.isEmpty() || id == QLatin1String(".") || id == QLatin1String("..")
        || QFileInfo(id).fileName() != id || id.contains(QLatin1Char('\\'))) {
        out() << "invalid plugin directory name: " << quoteValue(QJsonValue(id)) << '\n';
        return 1;
    }
    const QString directory = userDir() + QLatin1Char('/') + id;
    if (QFileInfo(directory).isSymLink() || !QFileInfo(directory).isDir()) {
        out() << "not a user plugin: " << id << '\n';
        return 1;
    }
    QJsonValue raw;
    QString error;
    const QJsonObject manifest = readManifest(directory, &raw, &error);
    const bool isGitRepo = QFileInfo(directory + QStringLiteral("/.git")).isDir();
    const QString manifestPluginId = manifest.value(QStringLiteral("id")).toString();
    const bool allowRestore = !isGitRepo || isTrustedClone(id)
        || (!manifestPluginId.isEmpty() && isTrustedClone(manifestPluginId));
    setEnabledState(id, false);
    removeTrustedClone(id);
    if (!manifestPluginId.isEmpty() && manifestPluginId != id) {
        setEnabledState(manifestPluginId, false);
        removeTrustedClone(manifestPluginId);
    }
    if (allowRestore
        && manifest.value(QStringLiteral("clonedFrom")).isString()
        && manifest.value(QStringLiteral("cloneRestoresSource")).toBool()) {
        const QString source = manifest.value(QStringLiteral("clonedFrom")).toString();
        setEnabledState(source, true);
        out() << "restored " << source << '\n';
    }
    if (isGitRepo) {
        QDir(directory).removeRecursively();
        out() << "removed " << id << '\n';
    } else {
        const QString backup = userDir() + QStringLiteral("/.") + id
            + QStringLiteral(".removed-")
            + QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss"));
        QDir().rename(directory, backup);
        out() << "moved to " << backup << '\n';
    }
    return 0;
}

int pluginClone(const QString &sourceId)
{
    Descriptor source;
    bool found = false;
    for (const Descriptor &descriptor : scan())
        if (manifestId(descriptor) == sourceId) {
            if (!descriptor.builtin) {
                out() << "not a built-in plugin: " << sourceId << '\n';
                return 1;
            }
            source = descriptor;
            found = true;
            break;
        }
    if (!found) {
        out() << "no built-in plugin " << sourceId << '\n';
        return 1;
    }
    const QJsonObject plugins = currentPlugins();
    const QStringList enabled = stringArray(plugins.value(QStringLiteral("enabled")));
    const QStringList disabled = stringArray(plugins.value(QStringLiteral("disabled")));
    const bool sourceEnabled = isEnabled(source, enabled, disabled);
    const QString user = qEnvironmentVariable("USER").isEmpty()
        ? QStringLiteral("user") : qEnvironmentVariable("USER");
    const QString shortName = sourceId.split(QLatin1Char('.')).last();
    const QString newId = slugify(user, QStringLiteral("user")) + QLatin1Char('.')
        + slugify(shortName, QStringLiteral("user"));
    const QString destination = userDir() + QLatin1Char('/') + newId;
    if (QFileInfo::exists(destination)) {
        out() << "already exists: " << destination << '\n';
        return 1;
    }
    QDir().mkpath(userDir());
    QString error;
    if (!copyTree(source.dir, destination, &error)) {
        out() << error << '\n';
        return 1;
    }
    const QString manifestPath = destination + QStringLiteral("/manifest.json");
    QJsonValue raw;
    QJsonObject manifest = readManifest(destination, &raw, &error);
    manifest.insert(QStringLiteral("id"), newId);
    manifest.insert(QStringLiteral("name"),
                    manifest.value(QStringLiteral("name")).toString(shortName)
                        + QStringLiteral(" (my copy)"));
    manifest.insert(QStringLiteral("defaultEnabled"), true);
    manifest.insert(QStringLiteral("clonedFrom"), sourceId);
    if (sourceEnabled)
        manifest.insert(QStringLiteral("cloneRestoresSource"), true);
    QFile file(manifestPath);
    if (file.open(QIODevice::WriteOnly))
        file.write((jsonPretty(manifest) + QLatin1Char('\n')).toUtf8());
    out() << "cloned " << sourceId << " -> " << newId << '\n';
    recordTrustedClone(newId);
    setEnabledState(newId, true);
    clonePlacement(sourceId, newId);
    if (sourceEnabled) {
        setEnabledState(sourceId, false);
        out() << "disabled " << sourceId << " (now provided by " << newId << ")\n";
    }
    return 0;
}

int pluginUpdate(const QString &id, const QString &rev)
{
    if (!rev.isEmpty() && !validGitRev(rev)) {
        out() << "invalid git revision: " << rev << '\n';
        return 1;
    }
    int code = 0;
    bool any = false;
    for (const Descriptor &descriptor : scan()) {
        if (descriptor.builtin || QFileInfo(descriptor.dir).isSymLink()
            || !QFileInfo(descriptor.dir + QStringLiteral("/.git")).isDir())
            continue;
        const QString pluginId = manifestId(descriptor);
        if (!id.isEmpty() && pluginId != id)
            continue;
        any = true;
        QProcess status;
        status.start(QStringLiteral("git"),
                     gitSafeArgs()
                         + QStringList{QStringLiteral("-C"), descriptor.dir,
                                       QStringLiteral("status"), QStringLiteral("--porcelain"),
                                       QStringLiteral("--untracked-files=no")});
        status.waitForFinished(-1);
        if (status.exitCode() != 0
            || !QString::fromUtf8(status.readAllStandardOutput()).trimmed().isEmpty()) {
            out() << pluginId << ": update skipped (working tree is dirty or unreadable)\n";
            code = 1;
            continue;
        }
        // Stage git updates in a temp copy so live plugins are never mutated before validation.
        QTemporaryDir staging(userDir() + QStringLiteral("/.staging-update-XXXXXX"));
        if (!staging.isValid()) {
            out() << pluginId << ": cannot create staging directory: " << staging.errorString() << '\n';
            code = 1;
            continue;
        }
        const QString staged = staging.filePath(QStringLiteral("repo"));
        QString copyError;
        if (!copyTree(descriptor.dir, staged, &copyError)) {
            out() << pluginId << ": staging copy failed: " << copyError << '\n';
            code = 1;
            continue;
        }

        QProcess update;
        update.setProcessEnvironment(gitEnv());
        if (!rev.isEmpty()) {
            update.start(QStringLiteral("git"),
                         gitSafeArgs(true)
                             + QStringList{QStringLiteral("-C"), staged,
                                           QStringLiteral("fetch"), QStringLiteral("origin"),
                                           QStringLiteral("--"), rev});
            update.waitForFinished(-1);
            if (update.exitCode() == 0) {
                update.start(QStringLiteral("git"),
                             gitSafeArgs(true)
                                 + QStringList{QStringLiteral("-C"), staged,
                                               QStringLiteral("checkout"), QStringLiteral("--detach"),
                                               QStringLiteral("FETCH_HEAD")});
                update.waitForFinished(-1);
            }
        } else {
            update.start(QStringLiteral("git"),
                         gitSafeArgs(true)
                             + QStringList{QStringLiteral("-C"), staged,
                                           QStringLiteral("pull"), QStringLiteral("--ff-only")});
            update.waitForFinished(-1);
        }
        if (update.exitCode() != 0) {
            out() << pluginId << ": " << QString::fromUtf8(update.readAllStandardError()).trimmed() << '\n';
            code = 1;
            continue;
        }
        stripGitHooks(staged);
        QStringList errors = validateDir(staged, false, true, true, descriptor.dir);
        for (const QString &link : gitSymlinkEntries(staged))
            errors << QStringLiteral("symlink in plugin folder: ") + link;
        QJsonValue updatedRaw;
        QString updatedErr;
        const QJsonObject updatedManifest = readManifest(staged, &updatedRaw, &updatedErr);
        if (updatedErr.isEmpty()) {
            const QString updatedId = updatedManifest.value(QStringLiteral("id")).toString();
            if (updatedId != pluginId) {
                errors << QStringLiteral("manifest id changed during update (expected %1, got %2)")
                              .arg(pluginId, updatedId);
            }
            if (updatedManifest.contains(QStringLiteral("clonedFrom"))
                || updatedManifest.contains(QStringLiteral("cloneRestoresSource"))) {
                errors << QStringLiteral("remote plugin declares reserved clone provenance fields");
            }
        }
        errors += lintErrorMessages(staged);
        if (!errors.isEmpty()) {
            out() << pluginId << ": update rejected (" << errors.join(QStringLiteral("; ")) << ")\n";
            code = 1;
            continue;
        }

        const QJsonObject pin = installedPin(descriptor.dir);
        const QString head = gitHead(staged);
        writePin(staged, pin.value(QStringLiteral("url")).toString(),
                 rev.isEmpty() ? head : rev);

        const QString backupDir = staging.filePath(QStringLiteral("old"));
        if (!QDir().rename(descriptor.dir, backupDir)) {
            out() << pluginId << ": cannot move aside live plugin directory\n";
            code = 1;
            continue;
        }
        if (!QDir().rename(staged, descriptor.dir)) {
            QDir().rename(backupDir, descriptor.dir);
            out() << pluginId << ": cannot swap staged update into place\n";
            code = 1;
            continue;
        }
        out() << "updated " << pluginId;
        if (!head.isEmpty())
            out() << " @" << (rev.isEmpty() ? head : rev).left(12);
        out() << '\n';
    }
    if (!any) {
        out() << "no git-managed plugins\n";
        return 1;
    }
    return code;
}

int pluginCreate(const QString &id, const QString &kindArg, const QString &nameArg,
                 const QString &destDir)
{
    static const QRegularExpression idRe(QStringLiteral("^[a-z0-9]+(\\.[a-z0-9-]+)+$"));
    if (!idRe.match(id).hasMatch()) {
        out() << "invalid plugin id (expected org.example.name): " << id << '\n';
        return 1;
    }
    if (id.startsWith(QLatin1String("lerp."))) {
        out() << "id uses reserved lerp. namespace: " << id << '\n';
        return 1;
    }
    const QString kind = kindArg.isEmpty() ? QStringLiteral("bar-widget") : kindArg;
    static const QHash<QString, QString> templateFiles = {
        {QStringLiteral("bar-widget"), QStringLiteral("BarWidget.qml")},
        {QStringLiteral("panel"), QStringLiteral("Panel.qml")},
        {QStringLiteral("control-tile"), QStringLiteral("ControlTile.qml")},
        {QStringLiteral("search-provider"), QStringLiteral("SearchProvider.qml")},
        {QStringLiteral("command"), QStringLiteral("Commands.qml")},
        {QStringLiteral("service"), QStringLiteral("Service.qml")},
        {QStringLiteral("desktop-widget"), QStringLiteral("DesktopWidget.qml")},
    };
    if (!templateFiles.contains(kind)) {
        out() << "unsupported template kind: " << kind
              << " (choose: bar-widget, panel, control-tile, search-provider, command, service, desktop-widget)\n";
        return 1;
    }

    const QString shortName = id.split(QLatin1Char('.')).last();
    QString displayName = nameArg.trimmed();
    if (displayName.isEmpty()) {
        displayName = shortName;
        if (!displayName.isEmpty())
            displayName[0] = displayName[0].toUpper();
    }
    const QString targetDir = destDir.isEmpty()
        ? (userDir() + QLatin1Char('/') + id)
        : QFileInfo(destDir).absoluteFilePath();
    if (QFileInfo::exists(targetDir)) {
        out() << "already exists: " << targetDir << '\n';
        return 1;
    }
    if (!QDir().mkpath(targetDir + QStringLiteral("/translations"))) {
        out() << "cannot create directory: " << targetDir << '\n';
        return 1;
    }

    const QString entryKey = entryKeys().value(kind);
    const QString entryFile = templateFiles.value(kind);
    QJsonObject manifest{
        {QStringLiteral("schemaVersion"), 1},
        {QStringLiteral("apiVersion"), 1},
        {QStringLiteral("id"), id},
        {QStringLiteral("name"), displayName},
        {QStringLiteral("description"), displayName + QStringLiteral(" plugin for Lerp")},
        {QStringLiteral("version"), QStringLiteral("0.1.0")},
        {QStringLiteral("kinds"), QJsonArray{kind}},
        {QStringLiteral("entryPoints"), QJsonObject{{entryKey, entryFile}}},
        {QStringLiteral("capabilities"), QJsonArray{}},
        {QStringLiteral("sessionModes"), QJsonArray{QStringLiteral("user")}},
        {QStringLiteral("settings"), QJsonObject{
             {QStringLiteral("schema"), QJsonArray{
                  QJsonObject{
                      {QStringLiteral("key"), QStringLiteral("label")},
                      {QStringLiteral("type"), QStringLiteral("string")},
                      {QStringLiteral("label"), QStringLiteral("Label")},
                  },
              }},
             {QStringLiteral("defaults"), QJsonObject{
                  {QStringLiteral("label"), displayName},
              }},
         }},
    };
    if (kind == QLatin1String("bar-widget")) {
        manifest.insert(QStringLiteral("barWidget"), QJsonObject{
            {QStringLiteral("displayName"), displayName},
            {QStringLiteral("defaultSection"), QStringLiteral("right")},
        });
    } else if (kind == QLatin1String("panel")) {
        manifest.insert(QStringLiteral("panel"), QJsonObject{
            {QStringLiteral("width"), 360},
            {QStringLiteral("height"), 240},
        });
    } else if (kind == QLatin1String("desktop-widget")) {
        manifest.insert(QStringLiteral("desktopWidget"), QJsonObject{
            {QStringLiteral("width"), 240},
            {QStringLiteral("height"), 140},
            {QStringLiteral("resizable"), true},
            {QStringLiteral("draggable"), true},
        });
    } else if (kind == QLatin1String("control-tile")) {
        manifest.insert(QStringLiteral("controlTile"), QJsonObject{
            {QStringLiteral("title"), displayName},
            {QStringLiteral("size"), QStringLiteral("1x1")},
        });
    } else if (kind == QLatin1String("search-provider")) {
        manifest.insert(QStringLiteral("searchProvider"), QJsonObject{
            {QStringLiteral("prefix"), shortName + QStringLiteral(":")},
            {QStringLiteral("minChars"), 1},
            {QStringLiteral("priority"), 10},
        });
    }

    QString qml;
    if (kind == QLatin1String("bar-widget")) {
        qml = QStringLiteral(R"QML(import QtQuick
import UI

Item {
    id: root
    property var ctx: null

    implicitWidth: label.implicitWidth + 12
    implicitHeight: 24

    Text {
        id: label
        anchors.centerIn: parent
        text: (root.ctx && root.ctx.getSetting("label"))
            || (root.ctx && root.ctx.tr("title"))
            || "Plugin"
        color: (root.ctx && root.ctx.theme && !root.ctx.theme.dark) ? "#1c1c1e" : "#ffffff"
        font.family: (root.ctx && root.ctx.theme && root.ctx.theme.fontFamily) || "Inter"
        font.pixelSize: 12
    }
}
)QML");
    } else if (kind == QLatin1String("panel") || kind == QLatin1String("desktop-widget")) {
        qml = QStringLiteral(R"QML(import QtQuick
import UI

Rectangle {
    id: root
    property var ctx: null

    implicitWidth: 320
    implicitHeight: 200
    radius: 14
    color: (root.ctx && root.ctx.theme && !root.ctx.theme.dark) ? "#F2F2F7" : "#1C1C1E"

    function open(payload) {}
    function close() {}

    Column {
        anchors.centerIn: parent
        spacing: 6

        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: (root.ctx && root.ctx.getSetting("label")) || "Panel"
            color: (root.ctx && root.ctx.theme && !root.ctx.theme.dark) ? "#1c1c1e" : "#ffffff"
            font.family: (root.ctx && root.ctx.theme && root.ctx.theme.fontFamily) || "Inter"
            font.pixelSize: 15
            font.weight: Font.DemiBold
        }
    }
}
)QML");
    } else if (kind == QLatin1String("control-tile")) {
        qml = QStringLiteral(R"QML(import QtQuick

QtObject {
    id: root
    property var ctx: null
    property bool active: false

    function tile() {
        return {
            title: (root.ctx && root.ctx.getSetting("label")) || "Tile",
            subtitle: root.active ? "On" : "Off",
            icon: "sparkles",
            active: root.active,
            kind: "toggle"
        };
    }

    function toggle() {
        root.active = !root.active;
    }
}
)QML");
    } else if (kind == QLatin1String("search-provider")) {
        qml = QStringLiteral(R"QML(import QtQuick

QtObject {
    id: root
    property var ctx: null

    function query(text) {
        if (!text)
            return [];
        return [{
            id: "echo",
            title: text,
            subtitle: (root.ctx && root.ctx.getSetting("label")) || "Search result",
            score: 100
        }];
    }

    function activate(itemId, action) {
        if (root.ctx)
            root.ctx.log("activated " + itemId);
    }
}
)QML");
    } else if (kind == QLatin1String("command")) {
        qml = QStringLiteral(R"QML(import QtQuick

QtObject {
    id: root
    property var ctx: null

    function commands() {
        return [{
            id: "hello",
            title: (root.ctx && root.ctx.getSetting("label")) || "Run command",
            subtitle: "Example plugin command",
            run: function () {
                if (root.ctx)
                    root.ctx.log("command ran");
            }
        }];
    }
}
)QML");
    } else {
        qml = QStringLiteral(R"QML(import QtQuick

QtObject {
    id: root
    property var ctx: null
    property bool running: false

    function start(payload) {
        root.running = true;
        if (root.ctx)
            root.ctx.log("service started");
    }

    function stop() {
        root.running = false;
    }

    function status() {
        return root.running ? "running" : "stopped";
    }
}
)QML");
    }

    auto writeText = [](const QString &path, const QString &text) {
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly))
            return false;
        f.write(text.toUtf8());
        return true;
    };
    const QJsonObject enTr{{QStringLiteral("title"), displayName}};
    if (!writeText(targetDir + QStringLiteral("/manifest.json"), jsonPretty(manifest) + QLatin1Char('\n'))
        || !writeText(targetDir + QLatin1Char('/') + entryFile, qml)
        || !writeText(targetDir + QStringLiteral("/translations/en.json"), jsonPretty(enTr) + QLatin1Char('\n'))) {
        QDir(targetDir).removeRecursively();
        out() << "failed to write starter files in " << targetDir << '\n';
        return 1;
    }

    out() << "created " << id << " (" << kind << ") -> " << targetDir << '\n';
    out() << "next:\n"
          << "  lerp plugin validate " << targetDir << '\n'
          << "  lerp-dev plugin-lint --strict --json " << targetDir << '\n'
          << "  lerp plugin look " << targetDir << '\n';
    return 0;
}

int pluginLock(const QString &lockPathArg)
{
    const QString lockPath = lockPathArg.isEmpty()
        ? (configHome() + QStringLiteral("/lerp/plugins.lock.json"))
        : QFileInfo(lockPathArg).absoluteFilePath();
    const QJsonObject pluginsCfg = currentPlugins();
    const QStringList enabled = stringArray(pluginsCfg.value(QStringLiteral("enabled")));
    const QStringList disabled = stringArray(pluginsCfg.value(QStringLiteral("disabled")));

    QJsonObject entries;
    for (const Descriptor &descriptor : scan()) {
        if (descriptor.builtin || !descriptor.error.isEmpty())
            continue;
        if (!QFileInfo(descriptor.dir + QStringLiteral("/.git")).isDir())
            continue;
        const QString id = manifestId(descriptor);
        const QJsonObject pin = installedPin(descriptor.dir);
        QString url = pin.value(QStringLiteral("url")).toString();
        if (url.isEmpty()) {
            QProcess remote;
            remote.start(QStringLiteral("git"),
                         gitSafeArgs()
                             + QStringList{QStringLiteral("-C"), descriptor.dir,
                                           QStringLiteral("remote"), QStringLiteral("get-url"),
                                           QStringLiteral("origin")});
            remote.waitForFinished(5000);
            if (remote.exitCode() == 0)
                url = QString::fromUtf8(remote.readAllStandardOutput()).trimmed();
        }
        const QString rev = gitHead(descriptor.dir);
        if (url.isEmpty() || rev.isEmpty())
            continue;
        const QUrl parsed(url);
        if (!parsed.userInfo().isEmpty()) {
            out() << "refusing to lock URL containing credentials for " << id << '\n';
            return 1;
        }
        entries.insert(id, QJsonObject{
            {QStringLiteral("url"), url},
            {QStringLiteral("rev"), rev},
            {QStringLiteral("enabled"), isEnabled(descriptor, enabled, disabled)},
        });
    }

    QDir().mkpath(QFileInfo(lockPath).absolutePath());
    const QJsonObject doc{
        {QStringLiteral("lockfileVersion"), 1},
        {QStringLiteral("plugins"), entries},
    };
    QSaveFile save(lockPath);
    if (!save.open(QIODevice::WriteOnly)
        || save.write((jsonPretty(doc) + QLatin1Char('\n')).toUtf8()) < 0
        || !save.commit()) {
        out() << "cannot write lockfile: " << lockPath << '\n';
        return 1;
    }
    out() << "locked " << entries.size() << " plugin(s) -> " << lockPath << '\n';
    return 0;
}

int pluginRestore(const QString &lockPathArg, bool prune, bool assumeYes, bool allowLocal)
{
    const QString lockPath = lockPathArg.isEmpty()
        ? (configHome() + QStringLiteral("/lerp/plugins.lock.json"))
        : QFileInfo(lockPathArg).absoluteFilePath();
    QFile file(lockPath);
    if (!file.open(QIODevice::ReadOnly)) {
        out() << "cannot read lockfile: " << lockPath << '\n';
        return 1;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        out() << "invalid lockfile JSON: " << pe.errorString() << '\n';
        return 1;
    }
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("lockfileVersion")).toInt() != 1
        || !root.value(QStringLiteral("plugins")).isObject()) {
        out() << "unsupported lockfileVersion (expected 1)\n";
        return 1;
    }
    const QJsonObject wanted = root.value(QStringLiteral("plugins")).toObject();
    if (!assumeYes && !wanted.isEmpty()) {
        out() << "Restoring " << wanted.size() << " plugin(s) from " << lockPath << ".\n";
        out() << "Plugins are unsandboxed QML that runs inside the shell with your user rights.\n";
        out() << "Continue? [y/N] ";
        out().flush();
        QTextStream input(stdin);
        const QString answer = input.readLine().trimmed().toLower();
        if (answer != QLatin1String("y") && answer != QLatin1String("yes")) {
            out() << "aborted\n";
            return 1;
        }
    }

    QHash<QString, Descriptor> installed;
    for (const Descriptor &d : scan())
        if (!d.builtin)
            installed.insert(manifestId(d), d);

    int code = 0;
    for (auto it = wanted.begin(); it != wanted.end(); ++it) {
        const QString id = it.key();
        const QJsonObject entry = it.value().toObject();
        const QString url = entry.value(QStringLiteral("url")).toString();
        const QString rev = entry.value(QStringLiteral("rev")).toString();
        const bool enable = entry.value(QStringLiteral("enabled")).toBool(true);
        if (!validGitRev(rev)) {
            out() << id << ": invalid rev in lockfile\n";
            code = 1;
            continue;
        }
        const QUrl parsed(url);
        if (!parsed.userInfo().isEmpty()) {
            out() << id << ": refusing lockfile URL with embedded credentials\n";
            code = 1;
            continue;
        }
        if (!installed.contains(id)) {
            if (pluginAdd(url, enable, true, rev, id, allowLocal) != 0)
                code = 1;
        } else {
            const QString cur = gitHead(installed.value(id).dir);
            bool ok = true;
            if (cur != rev) {
                if (pluginUpdate(id, rev) != 0) {
                    code = 1;
                    ok = false;
                }
            }
            if (ok)
                setEnabledState(id, enable);
        }
    }

    if (prune) {
        for (auto it = installed.begin(); it != installed.end(); ++it) {
            if (wanted.contains(it.key()))
                continue;
            if (!QFileInfo(it.value().dir + QStringLiteral("/.git")).isDir())
                continue;
            const QString dirName = QFileInfo(it.value().dir).fileName();
            if (pluginRemove(dirName) != 0)
                code = 1;
        }
    }
    return code;
}

} // namespace plugin_detail
