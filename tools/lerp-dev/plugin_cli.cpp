#include "plugin.h"
#include "plugin_internal.h"

#include "io.h"
#include "jsonutil.h"
#include "util.h"

#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>

using namespace plugin_detail;

int pluginMain(const QStringList &arguments)
{
    if (arguments.isEmpty()) {
        err() << "usage: lerp plugin list|enable|disable|place|validate|create|look|add|update|remove|clone|lock|restore|reload|status|doctor\n";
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
            err() << "usage: lerp plugin " << command << " <id>\n";
            return 2;
        }
        return setEnabledState(rest.first(), command == QLatin1String("enable")) ? 0 : 1;
    }
    if (command == QLatin1String("place") || command == QLatin1String("placements")) {
        auto normalizeSection = [](const QString &raw) -> QString {
            QString key = raw.trimmed().toLower();
            key.remove(QRegularExpression(QStringLiteral("[\\s_]+")));
            static const QHash<QString, QString> map = {
                {QStringLiteral("left"), QStringLiteral("left")},
                {QStringLiteral("right"), QStringLiteral("right")},
                {QStringLiteral("rightbegin"), QStringLiteral("rightBegin")},
                {QStringLiteral("right-begin"), QStringLiteral("rightBegin")},
                {QStringLiteral("tray"), QStringLiteral("rightBegin")},
                {QStringLiteral("center"), QStringLiteral("center")},
                {QStringLiteral("centre"), QStringLiteral("center")},
                {QStringLiteral("centerbegin"), QStringLiteral("centerBegin")},
                {QStringLiteral("centrebegin"), QStringLiteral("centerBegin")},
                {QStringLiteral("center-begin"), QStringLiteral("centerBegin")},
                {QStringLiteral("centre-begin"), QStringLiteral("centerBegin")},
                {QStringLiteral("centerend"), QStringLiteral("centerEnd")},
                {QStringLiteral("centreend"), QStringLiteral("centerEnd")},
                {QStringLiteral("center-end"), QStringLiteral("centerEnd")},
                {QStringLiteral("centre-end"), QStringLiteral("centerEnd")},
            };
            return map.value(key);
        };
        const bool json = rest.contains(QStringLiteral("--json"));
        QStringList positional;
        for (const QString &arg : rest)
            if (arg != QLatin1String("--json")) positional << arg;
        if (positional.isEmpty()) {
            QString reply;
            if (ipc({QStringLiteral("placements")}, &reply) && !reply.isEmpty()) {
                const QJsonDocument doc = QJsonDocument::fromJson(reply.toUtf8());
                if (doc.isArray()) {
                    if (json) {
                        out() << jsonPretty(doc.array()) << '\n';
                        return 0;
                    }
                    for (const QJsonValue &v : doc.array()) {
                        const QJsonObject row = v.toObject();
                        out() << row.value(QStringLiteral("id")).toString().leftJustified(28, QLatin1Char(' '))
                              << "  " << row.value(QStringLiteral("section")).toString().leftJustified(12, QLatin1Char(' '))
                              << "  index=" << row.value(QStringLiteral("index")).toInt() << '\n';
                    }
                    return 0;
                }
            }
            const QJsonArray saved = currentPlugins().value(QStringLiteral("placements")).toArray();
            if (json) {
                out() << jsonPretty(saved) << '\n';
                return 0;
            }
            if (saved.isEmpty()) {
                out() << "(no explicit bar placements saved; shell not answering IPC)\n";
                return 0;
            }
            for (const QJsonValue &v : saved) {
                const QJsonObject row = v.toObject();
                out() << row.value(QStringLiteral("id")).toString().leftJustified(28, QLatin1Char(' '))
                      << "  " << row.value(QStringLiteral("section")).toString().leftJustified(12, QLatin1Char(' '))
                      << "  index=" << row.value(QStringLiteral("index")).toInt() << '\n';
            }
            return 0;
        }
        if (positional.size() < 2 || positional.size() > 3) {
            err() << "usage: lerp plugin place [<id> <left|centerBegin|center|centerEnd|rightBegin|tray|right> [index]] [--json]\n";
            return 2;
        }
        const QString id = positional.at(0);
        const QString section = normalizeSection(positional.at(1));
        if (section.isEmpty()) {
            err() << "lerp plugin place: invalid section '" << positional.at(1)
                  << "' (expected left, centerBegin, center, centerEnd, rightBegin/tray, right)\n";
            return 2;
        }
        int index = 0;
        if (positional.size() == 3) {
            bool ok = false;
            index = positional.at(2).toInt(&ok);
            if (!ok) {
                err() << "lerp plugin place: index must be an integer: " << positional.at(2) << '\n';
                return 2;
            }
        }
        QString reply;
        if (ipc({QStringLiteral("place"), id, section, QString::number(index)}, &reply)) {
            const QJsonDocument doc = QJsonDocument::fromJson(reply.toUtf8());
            if (doc.isObject() && doc.object().value(QStringLiteral("ok")).toBool()) {
                out() << "placed " << id << " in " << section << " (index " << index << ")\n";
                return 0;
            }
        }
        QJsonObject plugins = currentPlugins();
        const QJsonArray existing = plugins.value(QStringLiteral("placements")).toArray();
        QJsonArray next;
        bool replaced = false;
        const QJsonObject row{
            {QStringLiteral("id"), id},
            {QStringLiteral("section"), section},
            {QStringLiteral("index"), index},
        };
        for (const QJsonValue &v : existing) {
            const QJsonObject obj = v.toObject();
            if (obj.value(QStringLiteral("id")).toString() == id) {
                if (!replaced) {
                    next.append(row);
                    replaced = true;
                }
            } else {
                next.append(v);
            }
        }
        if (!replaced)
            next.append(row);
        plugins.insert(QStringLiteral("placements"), next);
        if (!writePlugins(plugins)) {
            err() << "lerp plugin place: failed to write config\n";
            return 1;
        }
        out() << "placed " << id << " in " << section << " (index " << index << ")\n";
        return 0;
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
    if (command == QLatin1String("create")) {
        QString id;
        QString kind;
        QString name;
        QString dir;
        for (int i = 0; i < rest.size(); ++i) {
            const QString &argument = rest.at(i);
            if (i + 1 < rest.size() && argument == QLatin1String("--kind")) kind = rest.at(++i);
            else if (i + 1 < rest.size() && argument == QLatin1String("--name")) name = rest.at(++i);
            else if (i + 1 < rest.size() && argument == QLatin1String("--dir")) dir = rest.at(++i);
            else if (!argument.startsWith(QLatin1Char('-')) && id.isEmpty()) id = argument;
            else {
                err() << "lerp-plugin create: unknown option: " << argument << '\n';
                return 2;
            }
        }
        if (id.isEmpty()) {
            err() << "usage: lerp-plugin create <id> [--kind bar-widget|panel|control-tile|search-provider|command|service|desktop-widget] [--name NAME] [--dir DIR]\n";
            return 2;
        }
        return pluginCreate(id, kind, name, dir);
    }
    if (command == QLatin1String("look")) {
        return pluginLook(rest);
    }
    if (command == QLatin1String("lock")) {
        QString lockPath;
        for (int i = 0; i < rest.size(); ++i) {
            if (i + 1 < rest.size() && rest.at(i) == QLatin1String("--file"))
                lockPath = rest.at(++i);
            else if (!rest.at(i).startsWith(QLatin1Char('-')) && lockPath.isEmpty())
                lockPath = rest.at(i);
        }
        return pluginLock(lockPath);
    }
    if (command == QLatin1String("restore")) {
        QString lockPath;
        bool prune = false;
        bool yes = false;
        bool allowLocal = false;
        for (int i = 0; i < rest.size(); ++i) {
            const QString &argument = rest.at(i);
            if (argument == QLatin1String("--prune")) prune = true;
            else if (argument == QLatin1String("--yes")) yes = true;
            else if (argument == QLatin1String("--allow-local")) allowLocal = true;
            else if (i + 1 < rest.size() && argument == QLatin1String("--file")) lockPath = rest.at(++i);
            else if (!argument.startsWith(QLatin1Char('-')) && lockPath.isEmpty()) lockPath = argument;
        }
        return pluginRestore(lockPath, prune, yes, allowLocal);
    }
    if (command == QLatin1String("reload")) {
        if (rest.isEmpty()) {
            if (ipc({QStringLiteral("reload")})) {
                out() << "reloaded plugins\n";
                return 0;
            }
            err() << "lerp-plugin reload: shell is not answering IPC\n";
            return 1;
        }
        QString reply;
        if (ipc({QStringLiteral("reloadPlugin"), rest.first()}, &reply) && reply == QLatin1String("true")) {
            out() << "reloaded " << rest.first() << '\n';
            return 0;
        }
        err() << "lerp-plugin reload: could not reload " << rest.first() << '\n';
        return 1;
    }
    if (command == QLatin1String("status")) {
        if (rest.isEmpty()) {
            err() << "usage: lerp-plugin status <id>\n";
            return 2;
        }
        QString reply;
        if (!ipc({QStringLiteral("status"), rest.first()}, &reply) || reply.isEmpty()) {
            err() << "lerp-plugin status: shell is not answering IPC\n";
            return 1;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(reply.toUtf8());
        if (doc.isObject())
            out() << jsonPretty(doc.object()) << '\n';
        else
            out() << reply << '\n';
        return 0;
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
