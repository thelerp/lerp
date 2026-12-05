#include "plugin.h"
#include "plugin_internal.h"

#include "io.h"
#include "jsonutil.h"
#include "util.h"

#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>

using namespace plugin_detail;

int pluginMain(const QStringList &arguments)
{
    if (arguments.isEmpty()) {
        err() << "usage: lerp-plugin list|enable|disable|validate|add|update|remove|clone|doctor\n";
        return 2;
    }
    const QString command = arguments.first();
    const QStringList rest = arguments.mid(1);
    if (command == QLatin1String("list")) {
        const bool json = rest.contains(QStringLiteral("--json"));
        const QJsonObject plugins = currentPlugins();
        const QStringList enabled = stringArray(plugins.value(QStringLiteral("enabled")));
        const QStringList disabled = stringArray(plugins.value(QStringLiteral("disabled")));
        QJsonArray rows;
        for (const Descriptor &descriptor : scan()) {
            const QJsonObject m = descriptor.manifest;
            const QJsonObject pin = installedPin(descriptor.dir);
            QJsonObject row{
                {QStringLiteral("id"), m.value(QStringLiteral("id")).toString().isEmpty()
                     ? descriptor.dir : m.value(QStringLiteral("id"))},
                {QStringLiteral("name"), m.value(QStringLiteral("name")).toString().isEmpty()
                     ? QStringLiteral("?") : m.value(QStringLiteral("name"))},
                {QStringLiteral("version"), m.value(QStringLiteral("version"))},
                {QStringLiteral("builtin"), descriptor.builtin},
                {QStringLiteral("enabled"), isEnabled(descriptor, enabled, disabled)},
                {QStringLiteral("error"), descriptor.error},
                {QStringLiteral("required"), m.value(QStringLiteral("required")).toBool()},
                {QStringLiteral("git"), QFileInfo(descriptor.dir + QStringLiteral("/.git")).isDir()},
                {QStringLiteral("rev"), pin.value(QStringLiteral("rev"))},
            };
            rows.append(row);
        }
        if (json) {
            out() << jsonPretty(rows) << '\n';
            return 0;
        }
        for (const QJsonValue &value : rows) {
            const QJsonObject row = value.toObject();
            const QString state = row.value(QStringLiteral("enabled")).toBool()
                ? QStringLiteral("on ") : QStringLiteral("off");
            const QString flags = row.value(QStringLiteral("builtin")).toBool()
                ? QStringLiteral("built-in") : QStringLiteral("user");
            out() << state << "  "
                  << row.value(QStringLiteral("id")).toString().leftJustified(28, QLatin1Char(' '))
                  << " v"
                  << row.value(QStringLiteral("version")).toString().leftJustified(8, QLatin1Char(' '))
                  << " " << flags.leftJustified(9, QLatin1Char(' ')) << " "
                  << row.value(QStringLiteral("name")).toString();
            if (!row.value(QStringLiteral("error")).toString().isEmpty())
                out() << "  [error: " << row.value(QStringLiteral("error")).toString() << "]";
            out() << '\n';
        }
        return 0;
    }
    if (command == QLatin1String("enable") || command == QLatin1String("disable")) {
        if (rest.isEmpty()) {
            err() << "usage: lerp-plugin " << command << " <id>\n";
            return 2;
        }
        return setEnabledState(rest.first(), command == QLatin1String("enable")) ? 0 : 1;
    }
    if (command == QLatin1String("validate")) {
        if (rest.isEmpty()) {
            err() << "usage: lerp-plugin validate <dir>\n";
            return 2;
        }
        const QString path = QFileInfo(rest.first()).absoluteFilePath();
        QJsonValue raw;
        QString error;
        const QJsonObject manifest = readManifest(path, &raw, &error);
        if (!error.isEmpty()) {
            out() << "invalid: " << error << '\n';
            return 1;
        }
        const QString builtinPath = QFileInfo(builtinDir()).absoluteFilePath();
        const bool builtin = QFileInfo(path).absoluteFilePath().startsWith(builtinPath + QLatin1Char('/'));
        const QStringList errors = validateDir(path, builtin, false, true);
        if (!errors.isEmpty()) {
            out() << "invalid:\n  " << errors.join(QStringLiteral("\n  ")) << '\n';
            return 1;
        }
        out() << "ok: " << manifest.value(QStringLiteral("id")).toString() << " "
              << manifest.value(QStringLiteral("version")).toString() << '\n';
        return 0;
    }
    if (command == QLatin1String("add")) {
        QString url;
        QString rev;
        QString expectId;
        bool enable = false;
        bool yes = false;
        bool allowLocal = false;
        bool endOfOpts = false;
        for (int i = 0; i < rest.size(); ++i) {
            const QString &argument = rest.at(i);
            if (!endOfOpts && argument == QLatin1String("--")) {
                endOfOpts = true;
            } else if (!endOfOpts && argument == QLatin1String("--enable")) {
                enable = true;
            } else if (!endOfOpts && argument == QLatin1String("--yes")) {
                yes = true;
            } else if (!endOfOpts && argument == QLatin1String("--allow-local")) {
                allowLocal = true;
            } else if (!endOfOpts
                       && (argument == QLatin1String("--rev")
                           || argument == QLatin1String("--expect-id"))) {
                if (i + 1 >= rest.size()) {
                    err() << "lerp-plugin: " << argument
                          << (argument == QLatin1String("--expect-id") ? " needs an id"
                                                                       : " needs a revision")
                          << '\n';
                    return 2;
                }
                if (argument == QLatin1String("--rev"))
                    rev = rest.at(++i);
                else
                    expectId = rest.at(++i);
            } else if ((endOfOpts || !argument.startsWith(QLatin1Char('-'))) && url.isEmpty()) {
                url = argument;
            } else if (!endOfOpts && argument.startsWith(QLatin1Char('-'))) {
                err() << "lerp-plugin: unknown option: " << argument << '\n';
                return 2;
            }
        }
        if (url.isEmpty()) {
            err() << "usage: lerp-plugin add <git-url> [--enable] [--yes] [--allow-local] [--rev REV] [--expect-id ID]\n";
            return 2;
        }
        return pluginAdd(url, enable, yes, rev, expectId, allowLocal);
    }
    if (command == QLatin1String("remove")) {
        if (rest.isEmpty()) {
            err() << "usage: lerp-plugin remove <id>\n";
            return 2;
        }
        return pluginRemove(rest.first());
    }
    if (command == QLatin1String("clone")) {
        if (rest.isEmpty()) {
            err() << "usage: lerp-plugin clone <built-in-id>\n";
            return 2;
        }
        return pluginClone(rest.first());
    }
    if (command == QLatin1String("update")) {
        QString id;
        QString rev;
        for (int i = 0; i < rest.size(); ++i) {
            const QString &argument = rest.at(i);
            if (i + 1 < rest.size() && argument == QLatin1String("--rev")) rev = rest.at(++i);
            else if (!argument.startsWith(QLatin1Char('-'))) id = argument;
        }
        return pluginUpdate(id, rev);
    }
    if (command == QLatin1String("doctor")) {
        const QJsonObject plugins = currentPlugins();
        const QStringList enabled = stringArray(plugins.value(QStringLiteral("enabled")));
        const QStringList disabled = stringArray(plugins.value(QStringLiteral("disabled")));
        out() << "config:  " << configPath() << '\n';
        out() << "user:    " << userDir() << '\n';
        out() << "builtin: " << builtinDir() << '\n';
        out() << "inotifywait: " << (QStandardPaths::findExecutable(QStringLiteral("inotifywait")).isEmpty()
                                        ? QStringLiteral("no (install inotify-tools for hot reload)")
                                        : QStringLiteral("yes")) << '\n';
        int collisions = 0;
        QHash<QString, QStringList> owners;
        const QList<Descriptor> descriptors = scan();
        for (const Descriptor &descriptor : descriptors)
            for (const QJsonValue &detail : descriptor.ipc)
                owners[detail.toObject().value(QStringLiteral("target")).toString()] << manifestId(descriptor);
        for (const Descriptor &descriptor : descriptors) {
            const QString id = manifestId(descriptor);
            out() << "\n" << id << '\n';
            out() << "  dir:     " << descriptor.dir << '\n';
            out() << "  version: " << quoteValue(descriptor.manifest.value(QStringLiteral("version")))
                  << "  api " << quoteValue(descriptor.manifest.value(QStringLiteral("apiVersion"))) << '\n';
            QStringList kindList;
            for (const QJsonValue &kind : descriptor.manifest.value(QStringLiteral("kinds")).toArray())
                if (kind.isString()) kindList << kind.toString();
            out() << "  kinds:   " << kindList.join(QStringLiteral(", ")) << '\n';
            out() << "  state:   " << (isEnabled(descriptor, enabled, disabled)
                                          ? QStringLiteral("enabled") : QStringLiteral("disabled")) << '\n';
            if (!descriptor.error.isEmpty())
                out() << "  error:   " << descriptor.error << '\n';
            QSet<QString> targets;
            for (const QJsonValue &detail : descriptor.ipc)
                targets.insert(detail.toObject().value(QStringLiteral("target")).toString());
            if (!targets.isEmpty()) {
                QStringList sorted = targets.values();
                std::sort(sorted.begin(), sorted.end());
                out() << "  ipc:     " << sorted.join(QStringLiteral(", ")) << '\n';
            }
            for (const QJsonValue &detailValue : descriptor.ipc) {
                const QJsonObject detail = detailValue.toObject();
                const QString target = detail.value(QStringLiteral("target")).toString();
                if (reservedIpc().contains(target)) {
                    ++collisions;
                    out() << QStringLiteral("  ipc collision: target %1 is reserved by the shell (%2:%3)\n")
                                 .arg(target, detail.value(QStringLiteral("file")).toString())
                                 .arg(detail.value(QStringLiteral("line")).toInt());
                }
                QStringList others = owners.value(target);
                others.removeAll(id);
                if (!others.isEmpty()) {
                    ++collisions;
                    std::sort(others.begin(), others.end());
                    others.removeDuplicates();
                    out() << QStringLiteral("  ipc collision: target %1 is also declared by %2\n")
                                 .arg(target, others.join(QStringLiteral(", ")));
                }
            }
        }
        if (collisions)
            out() << "\nipc: " << collisions << " target collision warning(s); Quickshell targets are one global namespace\n";
        else
            out() << "\nipc: no target collisions\n";
        return 0;
    }
    err() << "lerp-plugin: unknown command: " << command << '\n';
    return 2;
}
