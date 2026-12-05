#include "plugin_internal.h"

#include "io.h"
#include "jsonutil.h"
#include "util.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTextStream>
#include <QUrl>

namespace plugin_detail {

QStringList gitSafeArgs()
{
    return {
        QStringLiteral("-c"), QStringLiteral("protocol.ext.allow=never"),
        QStringLiteral("-c"), QStringLiteral("core.fsmonitor=false"),
        QStringLiteral("-c"), QStringLiteral("core.hooksPath=/dev/null"),
    };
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
    clone.start(QStringLiteral("git"),
                gitSafeArgs()
                    + QStringList{QStringLiteral("clone"), QStringLiteral("--depth"),
                                  QStringLiteral("1"), QStringLiteral("--"), url, target});
    clone.waitForFinished(-1);
    if (clone.exitCode() != 0)
        return abort(QString::fromUtf8(clone.readAllStandardError()).trimmed());
    if (!rev.isEmpty()) {
        QProcess fetch;
        fetch.start(QStringLiteral("git"),
                    gitSafeArgs()
                        + QStringList{QStringLiteral("-C"), target, QStringLiteral("fetch"),
                                      QStringLiteral("--depth"), QStringLiteral("1"),
                                      QStringLiteral("origin"), QStringLiteral("--"), rev});
        fetch.waitForFinished(-1);
        if (fetch.exitCode() != 0)
            return abort(QString::fromUtf8(fetch.readAllStandardError()).trimmed());
        QProcess checkout;
        checkout.start(QStringLiteral("git"),
                       gitSafeArgs()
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
    QStringList caps;
    for (const QJsonValue &cap : manifest.value(QStringLiteral("capabilities")).toArray())
        if (cap.isString()) caps << cap.toString();
    out() << "Requested capabilities: "
          << (caps.isEmpty() ? QStringLiteral("none") : caps.join(QStringLiteral(", "))) << '\n';
    out() << "Capabilities are declarations, not a sandbox; review the repository before enabling.\n";
    const QStringList errors = validateDir(target, false, true, false);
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
    setEnabledState(id, false);
    if (manifest.value(QStringLiteral("clonedFrom")).isString()
        && manifest.value(QStringLiteral("cloneRestoresSource")).toBool()) {
        const QString source = manifest.value(QStringLiteral("clonedFrom")).toString();
        setEnabledState(source, true);
        out() << "restored " << source << '\n';
    }
    if (QFileInfo(directory + QStringLiteral("/.git")).isDir()) {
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
        const QString before = gitHead(descriptor.dir);
        QProcess update;
        if (!rev.isEmpty()) {
            update.start(QStringLiteral("git"),
                         gitSafeArgs()
                             + QStringList{QStringLiteral("-C"), descriptor.dir,
                                           QStringLiteral("fetch"), QStringLiteral("origin"),
                                           QStringLiteral("--"), rev});
            update.waitForFinished(-1);
            if (update.exitCode() == 0) {
                update.start(QStringLiteral("git"),
                             gitSafeArgs()
                                 + QStringList{QStringLiteral("-C"), descriptor.dir,
                                               QStringLiteral("checkout"), QStringLiteral("--detach"),
                                               QStringLiteral("FETCH_HEAD")});
                update.waitForFinished(-1);
            }
        } else {
            update.start(QStringLiteral("git"),
                         gitSafeArgs()
                             + QStringList{QStringLiteral("-C"), descriptor.dir,
                                           QStringLiteral("pull"), QStringLiteral("--ff-only")});
            update.waitForFinished(-1);
        }
        if (update.exitCode() != 0) {
            out() << pluginId << ": " << QString::fromUtf8(update.readAllStandardError()).trimmed() << '\n';
            code = 1;
            continue;
        }
        stripGitHooks(descriptor.dir);
        const QStringList errors = validateDir(descriptor.dir, false, false, false);
        if (!errors.isEmpty()) {
            if (validGitRev(before)) {
                QProcess reset;
                reset.start(QStringLiteral("git"),
                            gitSafeArgs()
                                + QStringList{QStringLiteral("-C"), descriptor.dir,
                                              QStringLiteral("reset"), QStringLiteral("--hard"),
                                              before, QStringLiteral("--")});
                reset.waitForFinished(-1);
            }
            out() << pluginId << ": rolled back (" << errors.join(QStringLiteral("; ")) << ")\n";
            code = 1;
            continue;
        }
        const QJsonObject pin = installedPin(descriptor.dir);
        const QString head = gitHead(descriptor.dir);
        writePin(descriptor.dir, pin.value(QStringLiteral("url")).toString(),
                 rev.isEmpty() ? head : rev);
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

} // namespace plugin_detail
