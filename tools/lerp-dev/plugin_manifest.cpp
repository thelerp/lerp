#include "plugin_internal.h"

#include "jsonutil.h"
#include "util.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>

#include <algorithm>

namespace plugin_detail {

namespace {

QString str(const QJsonValue &value)
{
    return value.isString() ? value.toString() : QString();
}

} // namespace

const QStringList &kinds()
{
    static const QStringList value = {
        QStringLiteral("bar-widget"), QStringLiteral("bar"), QStringLiteral("panel"),
        QStringLiteral("overlay"), QStringLiteral("menu"), QStringLiteral("service"),
        QStringLiteral("dock-item"), QStringLiteral("desktop-widget"),
        QStringLiteral("control-tile"), QStringLiteral("search-provider"),
        QStringLiteral("settings-page"), QStringLiteral("command"), QStringLiteral("ipc"),
        QStringLiteral("theme"),
    };
    return value;
}

const QStringList &capabilities()
{
    static const QStringList value = {
        QStringLiteral("exec"), QStringLiteral("network"), QStringLiteral("files"),
        QStringLiteral("clipboard"), QStringLiteral("notifications"),
        QStringLiteral("capture"), QStringLiteral("audio"), QStringLiteral("bluetooth"),
        QStringLiteral("power"), QStringLiteral("hyprland"), QStringLiteral("settings-write"),
        QStringLiteral("ipc"), QStringLiteral("keybind"),
    };
    return value;
}

const QHash<QString, QString> &entryKeys()
{
    static const QHash<QString, QString> value = {
        {QStringLiteral("bar-widget"), QStringLiteral("barWidget")},
        {QStringLiteral("bar"), QStringLiteral("bar")},
        {QStringLiteral("panel"), QStringLiteral("panel")},
        {QStringLiteral("overlay"), QStringLiteral("overlay")},
        {QStringLiteral("menu"), QStringLiteral("menu")},
        {QStringLiteral("service"), QStringLiteral("service")},
        {QStringLiteral("dock-item"), QStringLiteral("dockItem")},
        {QStringLiteral("desktop-widget"), QStringLiteral("desktopWidget")},
        {QStringLiteral("control-tile"), QStringLiteral("controlTile")},
        {QStringLiteral("search-provider"), QStringLiteral("searchProvider")},
        {QStringLiteral("settings-page"), QStringLiteral("settingsPage")},
        {QStringLiteral("command"), QStringLiteral("command")},
        {QStringLiteral("ipc"), QStringLiteral("ipc")},
        {QStringLiteral("theme"), QStringLiteral("theme")},
    };
    return value;
}

const QSet<QString> &tileSizes()
{
    static const QSet<QString> value = {
        QStringLiteral("1x1"), QStringLiteral("2x1"), QStringLiteral("2x2"),
    };
    return value;
}

const QSet<QString> &reservedIpc()
{
    static const QSet<QString> value = {
        QStringLiteral("about"), QStringLiteral("appearance"), QStringLiteral("appstore"),
        QStringLiteral("bar"), QStringLiteral("clock"), QStringLiteral("config"),
        QStringLiteral("controlcenter"), QStringLiteral("dock"), QStringLiteral("files"),
        QStringLiteral("gaming"), QStringLiteral("glass"), QStringLiteral("hardware"),
        QStringLiteral("live"), QStringLiteral("notifications"), QStringLiteral("photos"),
        QStringLiteral("plugins"), QStringLiteral("preview"), QStringLiteral("reminders"),
        QStringLiteral("screenshot"), QStringLiteral("settings"), QStringLiteral("spotlight"),
        QStringLiteral("switcher"), QStringLiteral("tray"), QStringLiteral("wallpapers"), QStringLiteral("widgets"),
    };
    return value;
}

bool safeRelative(const QString &path)
{
    if (path.isEmpty() || path.startsWith(QLatin1Char('/')))
        return false;
    if (path.split(QLatin1Char('/')).contains(QStringLiteral("..")))
        return false;
    static const QRegularExpression scheme(QStringLiteral("^[a-z]+:"));
    return !scheme.match(path).hasMatch();
}

QStringList validateManifest(const QJsonValue &value, bool builtin)
{
    QStringList errors;
    if (!value.isObject())
        return {QStringLiteral("manifest is not an object")};
    const QJsonObject m = value.toObject();
    if (m.value(QStringLiteral("schemaVersion")).toInt() != 1
        || !m.value(QStringLiteral("schemaVersion")).isDouble())
        errors << QStringLiteral("schemaVersion must be 1");
    const QJsonValue api = m.value(QStringLiteral("apiVersion"));
    if (!api.isDouble() || api.toDouble() < 1
        || api.toDouble() != qint64(api.toDouble()))
        errors << QStringLiteral("apiVersion must be a positive integer");
    const QString id = str(m.value(QStringLiteral("id")));
    static const QRegularExpression idRe(QStringLiteral("^[a-z0-9]+(\\.[a-z0-9-]+)+$"));
    if (!idRe.match(id).hasMatch())
        errors << QStringLiteral("id must look like org.example.name");
    else if (!builtin && id.startsWith(QLatin1String("lerp.")))
        errors << QStringLiteral("id uses the reserved lerp. namespace");
    const QJsonValue name = m.value(QStringLiteral("name"));
    if (!name.isString() || name.toString().trimmed().isEmpty())
        errors << QStringLiteral("name is required");
    static const QRegularExpression versionRe(QStringLiteral("^\\d+\\.\\d+\\.\\d+$"));
    if (!versionRe.match(str(m.value(QStringLiteral("version")))).hasMatch())
        errors << QStringLiteral("version must be MAJOR.MINOR.PATCH");
    QStringList kindList;
    if (!m.value(QStringLiteral("kinds")).isArray()
        || m.value(QStringLiteral("kinds")).toArray().isEmpty()) {
        errors << QStringLiteral("kinds must be a non-empty array");
    } else {
        for (const QJsonValue &kind : m.value(QStringLiteral("kinds")).toArray()) {
            if (!kind.isString() || !kinds().contains(kind.toString()))
                errors << QStringLiteral("unknown kind: ") + quoteValue(kind);
            else
                kindList << kind.toString();
        }
    }
    const QJsonValue epsValue = m.value(QStringLiteral("entryPoints"));
    const QJsonObject eps = epsValue.toObject();
    if (!epsValue.isObject())
        errors << QStringLiteral("entryPoints is required");
    for (const QString &kind : kindList) {
        const QString key = entryKeys().value(kind);
        if (key.isEmpty())
            continue;
        const QJsonValue entry = eps.value(key);
        if (eps.contains(key) && !entry.isString())
            errors << QStringLiteral("entryPoints.") + key + QStringLiteral(" must be a string");
        else if (!entry.isString() || entry.toString().isEmpty())
            errors << QStringLiteral("missing entryPoints.") + key + QStringLiteral(" for kind ") + kind;
        else if (!safeRelative(entry.toString()))
            errors << QStringLiteral("unsafe entry point path: ") + entry.toString();
    }
    for (const QString &key : {QStringLiteral("keepLoaded"), QStringLiteral("required")})
        if (m.contains(key) && !m.value(key).isBool())
            errors << key + QStringLiteral(" must be a boolean");
    if (!builtin && m.value(QStringLiteral("required")).toBool())
        errors << QStringLiteral("required is reserved for built-in plugins");
    if (m.contains(QStringLiteral("capabilities"))) {
        if (!m.value(QStringLiteral("capabilities")).isArray()) {
            errors << QStringLiteral("capabilities must be an array");
        } else {
            for (const QJsonValue &cap : m.value(QStringLiteral("capabilities")).toArray())
                if (!cap.isString() || !capabilities().contains(cap.toString()))
                    errors << QStringLiteral("unknown capability: ") + quoteValue(cap);
        }
    }
    if (m.contains(QStringLiteral("settings"))) {
        const QJsonObject settings = m.value(QStringLiteral("settings")).toObject();
        if (!m.value(QStringLiteral("settings")).isObject()
            || !settings.value(QStringLiteral("schema")).isArray()) {
            errors << QStringLiteral("settings.schema must be an array");
        } else {
            QSet<QString> seen;
            for (const QJsonValue &optionValue : settings.value(QStringLiteral("schema")).toArray()) {
                const QJsonObject option = optionValue.toObject();
                if (!optionValue.isObject() || !option.value(QStringLiteral("key")).isString()
                    || option.value(QStringLiteral("key")).toString().isEmpty()) {
                    errors << QStringLiteral("settings option without key");
                    continue;
                }
                const QString key = option.value(QStringLiteral("key")).toString();
                if (seen.contains(key))
                    errors << QStringLiteral("duplicate settings key: ") + key;
                seen.insert(key);
                const QString type = option.value(QStringLiteral("type")).toString();
                if (!QStringList{QStringLiteral("bool"), QStringLiteral("enum"),
                                 QStringLiteral("int"), QStringLiteral("real"),
                                 QStringLiteral("color"), QStringLiteral("string")}
                         .contains(type))
                    errors << QStringLiteral("settings %1: bad type").arg(key);
                if (type == QLatin1String("enum")) {
                    if (!option.value(QStringLiteral("values")).isArray()
                        || option.value(QStringLiteral("values")).toArray().isEmpty())
                        errors << QStringLiteral("settings %1: enum without values").arg(key);
                }
                if ((type == QLatin1String("int") || type == QLatin1String("real"))
                    && (!option.value(QStringLiteral("min")).isDouble()
                        || !option.value(QStringLiteral("max")).isDouble()
                        || option.value(QStringLiteral("min")).toDouble()
                               >= option.value(QStringLiteral("max")).toDouble()))
                    errors << QStringLiteral("settings %1: bad range").arg(key);
                if (option.contains(QStringLiteral("secret"))
                    && !option.value(QStringLiteral("secret")).isBool())
                    errors << QStringLiteral("settings %1: secret must be a boolean").arg(key);
                if (option.contains(QStringLiteral("visibleWhen"))) {
                    const QJsonValue vwVal = option.value(QStringLiteral("visibleWhen"));
                    if (!vwVal.isObject()
                        || !vwVal.toObject().value(QStringLiteral("key")).isString()
                        || vwVal.toObject().value(QStringLiteral("key")).toString().isEmpty())
                        errors << QStringLiteral("settings %1: visibleWhen must be an object with key").arg(key);
                }
            }
        }
    }
    if (m.contains(QStringLiteral("sessionModes"))) {
        const QJsonValue smVal = m.value(QStringLiteral("sessionModes"));
        if (!smVal.isArray() || smVal.toArray().isEmpty()) {
            errors << QStringLiteral("sessionModes must be a non-empty array");
        } else {
            static const QSet<QString> allowedModes = {
                QStringLiteral("user"), QStringLiteral("lock"), QStringLiteral("greeter"),
            };
            for (const QJsonValue &mode : smVal.toArray()) {
                if (!mode.isString() || !allowedModes.contains(mode.toString()))
                    errors << QStringLiteral("unknown sessionMode: ") + quoteValue(mode);
            }
        }
    }
    if (m.contains(QStringLiteral("startupCheck"))) {
        const QJsonValue scVal = m.value(QStringLiteral("startupCheck"));
        if (scVal.isString()) {
            if (!safeRelative(scVal.toString()))
                errors << QStringLiteral("startupCheck must be a safe relative path");
        } else if (scVal.isObject()) {
            const QJsonObject sc = scVal.toObject();
            if (sc.contains(QStringLiteral("binaries"))) {
                if (!sc.value(QStringLiteral("binaries")).isArray()) {
                    errors << QStringLiteral("startupCheck.binaries must be an array");
                } else {
                    for (const QJsonValue &bin : sc.value(QStringLiteral("binaries")).toArray())
                        if (!bin.isString() || bin.toString().trimmed().isEmpty())
                            errors << QStringLiteral("startupCheck.binaries entries must be non-empty strings");
                }
            }
        } else {
            errors << QStringLiteral("startupCheck must be a relative path or an object");
        }
    }
    if (m.contains(QStringLiteral("minLerpVersion"))) {
        if (!versionRe.match(str(m.value(QStringLiteral("minLerpVersion")))).hasMatch())
            errors << QStringLiteral("minLerpVersion must be MAJOR.MINOR.PATCH");
    }
    if (m.contains(QStringLiteral("homepage"))) {
        static const QRegularExpression urlRe(QStringLiteral("^https?://\\S+$"));
        if (!urlRe.match(str(m.value(QStringLiteral("homepage")))).hasMatch())
            errors << QStringLiteral("homepage must be an http(s) URL");
    }
    if (m.contains(QStringLiteral("barWidget"))) {
        const QJsonValue bwVal = m.value(QStringLiteral("barWidget"));
        if (!bwVal.isObject()) {
            errors << QStringLiteral("barWidget must be an object");
        } else {
            const QJsonObject bw = bwVal.toObject();
            if (bw.contains(QStringLiteral("displayName"))
                && (!bw.value(QStringLiteral("displayName")).isString()
                    || bw.value(QStringLiteral("displayName")).toString().trimmed().isEmpty()))
                errors << QStringLiteral("barWidget.displayName must be a non-empty string");
            if (bw.contains(QStringLiteral("category"))
                && !bw.value(QStringLiteral("category")).isString())
                errors << QStringLiteral("barWidget.category must be a string");
            if (bw.contains(QStringLiteral("allowMultiple"))
                && !bw.value(QStringLiteral("allowMultiple")).isBool())
                errors << QStringLiteral("barWidget.allowMultiple must be a boolean");
            if (bw.contains(QStringLiteral("defaultSection"))) {
                QString section = bw.value(QStringLiteral("defaultSection")).toString().trimmed().toLower();
                section.remove(QRegularExpression(QStringLiteral("[\\s_]+")));
                const QSet<QString> sections = {
                    QStringLiteral("left"), QStringLiteral("right"),
                    QStringLiteral("rightbegin"), QStringLiteral("right-begin"),
                    QStringLiteral("tray"),
                    QStringLiteral("center"), QStringLiteral("centre"),
                    QStringLiteral("centerbegin"), QStringLiteral("centrebegin"),
                    QStringLiteral("center-begin"), QStringLiteral("centre-begin"),
                    QStringLiteral("centerend"), QStringLiteral("centreend"),
                    QStringLiteral("center-end"), QStringLiteral("centre-end"),
                };
                if (!sections.contains(section))
                    errors << QStringLiteral("barWidget.defaultSection must be one of left, centerBegin, center, centerEnd, rightBegin, right");
            }
            if (bw.contains(QStringLiteral("defaultIndex"))
                && (!bw.value(QStringLiteral("defaultIndex")).isDouble()
                    || bw.value(QStringLiteral("defaultIndex")).isBool()))
                errors << QStringLiteral("barWidget.defaultIndex must be a number");
        }
    }
    if (m.contains(QStringLiteral("desktopWidget"))) {
        const QJsonValue dwVal = m.value(QStringLiteral("desktopWidget"));
        if (!dwVal.isObject()) {
            errors << QStringLiteral("desktopWidget must be an object");
        } else {
            const QJsonObject dw = dwVal.toObject();
            for (const QString &key : {QStringLiteral("x"), QStringLiteral("y"),
                                       QStringLiteral("width"), QStringLiteral("height"),
                                       QStringLiteral("minWidth"), QStringLiteral("minHeight")}) {
                if (dw.contains(key) && (!dw.value(key).isDouble() || dw.value(key).isBool()))
                    errors << QStringLiteral("desktopWidget.%1 must be a number").arg(key);
            }
            for (const QString &key : {QStringLiteral("width"), QStringLiteral("height"),
                                       QStringLiteral("minWidth"), QStringLiteral("minHeight")})
                if (dw.value(key).isDouble() && dw.value(key).toDouble() <= 0)
                    errors << QStringLiteral("desktopWidget.%1 must be greater than 0").arg(key);
            for (const QString &key : {QStringLiteral("resizable"), QStringLiteral("draggable")})
                if (dw.contains(key) && !dw.value(key).isBool())
                    errors << QStringLiteral("desktopWidget.%1 must be a boolean").arg(key);
            if (dw.contains(QStringLiteral("sizes"))) {
                const QJsonValue sizesVal = dw.value(QStringLiteral("sizes"));
                if (!sizesVal.isArray()) {
                    errors << QStringLiteral("desktopWidget.sizes must be an array");
                } else {
                    for (const QJsonValue &sz : sizesVal.toArray()) {
                        if (!sz.isString() || !tileSizes().contains(sz.toString()))
                            errors << QStringLiteral("desktopWidget.sizes entries must be one of 1x1, 2x1, 2x2");
                    }
                }
            }
        }
    }
    if (m.contains(QStringLiteral("controlTile"))) {
        const QJsonValue ctVal = m.value(QStringLiteral("controlTile"));
        if (!ctVal.isObject()) {
            errors << QStringLiteral("controlTile must be an object");
        } else {
            const QJsonObject ct = ctVal.toObject();
            if (ct.contains(QStringLiteral("title"))
                && (!ct.value(QStringLiteral("title")).isString()
                    || ct.value(QStringLiteral("title")).toString().trimmed().isEmpty()))
                errors << QStringLiteral("controlTile.title must be a non-empty string");
            if (ct.contains(QStringLiteral("category"))
                && !ct.value(QStringLiteral("category")).isString())
                errors << QStringLiteral("controlTile.category must be a string");
            if (ct.contains(QStringLiteral("size"))) {
                const QJsonValue sz = ct.value(QStringLiteral("size"));
                if (!sz.isString() || !tileSizes().contains(sz.toString()))
                    errors << QStringLiteral("controlTile.size must be one of 1x1, 2x1, 2x2");
            }
            if (ct.contains(QStringLiteral("defaultVisible"))
                && !ct.value(QStringLiteral("defaultVisible")).isBool())
                errors << QStringLiteral("controlTile.defaultVisible must be a boolean");
        }
    }
    if (m.contains(QStringLiteral("searchProvider"))) {
        const QJsonValue spVal = m.value(QStringLiteral("searchProvider"));
        if (!spVal.isObject()) {
            errors << QStringLiteral("searchProvider must be an object");
        } else {
            const QJsonObject sp = spVal.toObject();
            if (sp.contains(QStringLiteral("prefix"))
                && !sp.value(QStringLiteral("prefix")).isString())
                errors << QStringLiteral("searchProvider.prefix must be a string");
            if (sp.contains(QStringLiteral("minChars"))) {
                const QJsonValue mc = sp.value(QStringLiteral("minChars"));
                if (!mc.isDouble() || mc.isBool() || mc.toDouble() < 0
                    || mc.toDouble() != qint64(mc.toDouble()))
                    errors << QStringLiteral("searchProvider.minChars must be a non-negative integer");
            }
            if (sp.contains(QStringLiteral("priority"))
                && (!sp.value(QStringLiteral("priority")).isDouble()
                    || sp.value(QStringLiteral("priority")).isBool()))
                errors << QStringLiteral("searchProvider.priority must be a number");
        }
    }
    return errors;
}

QStringList unknownManifestKeys(const QJsonObject &manifest)
{
    static const QSet<QString> known = {
        QStringLiteral("$schema"),       QStringLiteral("schemaVersion"),
        QStringLiteral("apiVersion"),    QStringLiteral("id"),
        QStringLiteral("name"),          QStringLiteral("description"),
        QStringLiteral("version"),       QStringLiteral("author"),
        QStringLiteral("license"),       QStringLiteral("homepage"),
        QStringLiteral("minLerpVersion"), QStringLiteral("kinds"),
        QStringLiteral("entryPoints"),   QStringLiteral("capabilities"),
        QStringLiteral("settings"),      QStringLiteral("barWidget"),
        QStringLiteral("desktopWidget"), QStringLiteral("controlTile"),
        QStringLiteral("searchProvider"), QStringLiteral("panel"),
        QStringLiteral("overlay"),       QStringLiteral("menu"),
        QStringLiteral("service"),       QStringLiteral("dockItem"),
        QStringLiteral("theme"),         QStringLiteral("keepLoaded"),
        QStringLiteral("required"),      QStringLiteral("defaultEnabled"),
        QStringLiteral("clonedFrom"),    QStringLiteral("cloneRestoresSource"),
        QStringLiteral("dependencies"),  QStringLiteral("sessionModes"),
        QStringLiteral("startupCheck"),  QStringLiteral("provides"),
    };
    QStringList unknown;
    for (auto it = manifest.begin(); it != manifest.end(); ++it)
        if (!known.contains(it.key()))
            unknown << it.key();
    std::sort(unknown.begin(), unknown.end());
    return unknown;
}

QJsonObject readManifest(const QString &directory, QJsonValue *raw, QString *error)
{
    QFile file(directory + QStringLiteral("/manifest.json"));
    if (!file.open(QIODevice::ReadOnly)) {
        *error = file.errorString();
        return {};
    }
    QJsonParseError parseError;
    const QByteArray bytes = file.readAll();
    const QJsonDocument document = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        const QByteArray trimmed = bytes.trimmed();
        const char first = trimmed.isEmpty() ? 0 : trimmed.at(0);
        const bool scalar = first == '"' || first == '-' || (first >= '0' && first <= '9')
            || first == 't' || first == 'f' || first == 'n';
        if (!scalar) {
            *error = parseError.errorString();
            return {};
        }
    }
    *raw = document.isObject() ? QJsonValue(document.object()) : QJsonValue();
    return document.object();
}

QJsonArray ipcTargetDetails(const QString &directory, const QJsonObject &manifest)
{
    const QJsonObject eps = manifest.value(QStringLiteral("entryPoints")).toObject();
    const QString relative = eps.value(QStringLiteral("ipc")).toString();
    if (relative.isEmpty() || !safeRelative(relative))
        return {};
    QFile file(directory + QLatin1Char('/') + relative);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QString text = QString::fromUtf8(file.readAll());
    static const QRegularExpression handler(QStringLiteral("\\bIpcHandler\\b"));
    static const QRegularExpression target(
        QStringLiteral("\\btarget\\s*:\\s*[\"']([^\"']+)[\"']"));
    QJsonArray details;
    auto it = handler.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch start = it.next();
        int limit = qMin(text.size(), start.capturedEnd() + 4000);
        const int next = text.indexOf(QLatin1String("IpcHandler"), start.capturedEnd());
        if (next >= 0 && next < limit)
            limit = next;
        const QRegularExpressionMatch match =
            target.match(text.mid(start.capturedEnd(), limit - start.capturedEnd()));
        if (!match.hasMatch())
            continue;
        details.append(QJsonObject{
            {QStringLiteral("target"), match.captured(1)},
            {QStringLiteral("file"), relative},
            {QStringLiteral("line"),
             text.left(start.capturedStart()).count(QLatin1Char('\n')) + 1},
        });
    }
    return details;
}

QStringList folderSymlinks(const QString &path)
{
    QStringList links;
    QDirIterator it(path, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString current = it.next();
        if (current.contains(QStringLiteral("/.git/")))
            continue;
        if (QFileInfo(current).isSymLink())
            links << current;
    }
    return links;
}

QList<Descriptor> scan()
{
    QList<Descriptor> descriptors;
    const QList<QPair<QString, bool>> roots = {{userDir(), false}, {builtinDir(), true}};
    for (const auto &root : roots) {
        const QDir dir(root.first);
        if (!dir.exists())
            continue;
        for (const QString &name : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden,
                                                 QDir::Name)) {
            if (name.startsWith(QLatin1Char('.')) || name == QLatin1String("builtin"))
                continue;
            const QString path = dir.filePath(name);
            if (!QFileInfo(path + QStringLiteral("/manifest.json")).isFile())
                continue;
            Descriptor descriptor;
            descriptor.dir = path;
            descriptor.builtin = root.second;
            QJsonValue raw;
            QString error;
            readManifest(path, &raw, &error);
            if (!error.isEmpty()) {
                descriptor.error = error;
            } else if (raw.isObject()) {
                descriptor.manifest = raw.toObject();
                descriptor.error = validateManifest(raw, descriptor.builtin).join(QStringLiteral("; "));
                descriptor.ipc = ipcTargetDetails(path, descriptor.manifest);
            } else {
                descriptor.error = QStringLiteral("manifest is not an object");
            }
            descriptors << descriptor;
        }
    }
    return descriptors;
}

QString manifestId(const Descriptor &descriptor)
{
    const QString id = descriptor.manifest.value(QStringLiteral("id")).toString();
    return id.isEmpty() ? descriptor.dir : id;
}

QStringList validateDir(const QString &path, bool builtin, bool checkDuplicate,
                        bool checkIpcDuplicate, const QString &ignoreDir)
{
    QJsonValue raw;
    QString error;
    const QJsonObject manifest = readManifest(path, &raw, &error);
    if (!error.isEmpty())
        return {QStringLiteral("cannot read manifest.json: ") + error};
    QStringList errors = validateManifest(raw, builtin);
    const QJsonObject eps = manifest.value(QStringLiteral("entryPoints")).toObject();
    for (auto it = eps.begin(); it != eps.end(); ++it) {
        const QString entry = it.value().toString();
        if (entry.isEmpty())
            errors << QStringLiteral("entryPoints.%1 must be a non-empty path").arg(it.key());
        else if (!safeRelative(entry))
            errors << QStringLiteral("unsafe entry point path: ") + entry;
        else if (!QFileInfo(path + QLatin1Char('/') + entry).isFile())
            errors << QStringLiteral("entry point not found: entryPoints.%1=%2").arg(it.key(), entry);
    }
    for (const QString &link : folderSymlinks(path))
        errors << QStringLiteral("symlink in plugin folder: ") + QDir(path).relativeFilePath(link);
    const QJsonArray ipcDetails = ipcTargetDetails(path, manifest);
    for (const QJsonValue &value : ipcDetails) {
        const QString target = value.toObject().value(QStringLiteral("target")).toString();
        if (reservedIpc().contains(target))
            errors << QStringLiteral("ipc target is reserved by the shell: ") + target;
    }
    if (checkDuplicate || checkIpcDuplicate) {
        QSet<QString> mine;
        for (const QJsonValue &value : ipcDetails)
            mine.insert(value.toObject().value(QStringLiteral("target")).toString());
        const QString here = QFileInfo(path).canonicalFilePath();
        const QString ignored = ignoreDir.isEmpty() ? QString() : QFileInfo(ignoreDir).canonicalFilePath();
        const QString id = manifest.value(QStringLiteral("id")).toString();
        const bool hasId = manifest.value(QStringLiteral("id")).isString();
        for (const Descriptor &other : scan()) {
            const QString otherCanon = QFileInfo(other.dir).canonicalFilePath();
            if (otherCanon == here || (!ignored.isEmpty() && otherCanon == ignored))
                continue;
            if (checkIpcDuplicate) {
                QSet<QString> theirs;
                for (const QJsonValue &value : other.ipc)
                    theirs.insert(value.toObject().value(QStringLiteral("target")).toString());
                QSet<QString> overlap = mine & theirs;
                QStringList sorted = overlap.values();
                std::sort(sorted.begin(), sorted.end());
                for (const QString &target : sorted)
                    errors << QStringLiteral("ipc target is already used by %1: %2")
                                  .arg(manifestId(other), target);
            }
            if (checkDuplicate && hasId && other.manifest.value(QStringLiteral("id")).toString() == id)
                errors << QStringLiteral("duplicate plugin id already installed: %1 (%2)")
                              .arg(id, other.dir);
        }
    }
    QStringList unique;
    for (const QString &item : errors)
        if (!unique.contains(item))
            unique << item;
    return unique;
}

} // namespace plugin_detail
