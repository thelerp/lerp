// CLI (`lerp-config-ctl`) talking to lerp-settingsd:
//   - Reads via session D-Bus (org.lerp.Settings)
//   - Writes via admin peer bus ($XDG_RUNTIME_DIR/lerp-admin/bus)

#include "Defaults.h"
#include "Schema.h"
#include "SettingsClient.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSaveFile>
#include <QString>
#include <QStringList>

#include <algorithm>
#include <cstdio>
#include <unistd.h>

namespace {

constexpr const char *kVersion = "1.0.0";

struct CliOptions {
    bool json = false;
    bool pretty = false;
    bool raw = false;
    bool help = false;
    bool version = false;
};

bool stdoutIsTty()
{
    return ::isatty(STDOUT_FILENO) == 1;
}

QJsonDocument::JsonFormat jsonFormat(const CliOptions &opts)
{
    if (opts.json)
        return QJsonDocument::Compact;
    if (opts.pretty)
        return QJsonDocument::Indented;
    return QJsonDocument::Indented;
}

QJsonValue parseCliValue(const QString &raw)
{
    if (raw == QLatin1String("true"))
        return true;
    if (raw == QLatin1String("false"))
        return false;
    if (raw == QLatin1String("null"))
        return QJsonValue::Null;

    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(
        QByteArrayLiteral("[") + raw.toUtf8() + QByteArrayLiteral("]"), &err);
    if (err.error == QJsonParseError::NoError && doc.isArray() && doc.array().size() == 1)
        return doc.array().at(0);

    return raw;
}

void writeBytes(const QByteArray &data)
{
    std::fwrite(data.constData(), 1, static_cast<size_t>(data.size()), stdout);
}

void printJson(const QJsonObject &obj, const CliOptions &opts)
{
    const QByteArray out = QJsonDocument(obj).toJson(jsonFormat(opts));
    writeBytes(out);
    if (!out.endsWith('\n'))
        std::fputc('\n', stdout);
}

void printJsonArray(const QJsonArray &arr, const CliOptions &opts)
{
    const QByteArray out = QJsonDocument(arr).toJson(jsonFormat(opts));
    writeBytes(out);
    if (!out.endsWith('\n'))
        std::fputc('\n', stdout);
}

QByteArray encodeJsonValueCompact(const QJsonValue &val)
{
    if (val.isObject())
        return QJsonDocument(val.toObject()).toJson(QJsonDocument::Compact);
    if (val.isArray())
        return QJsonDocument(val.toArray()).toJson(QJsonDocument::Compact);
    const QByteArray wrapped = QJsonDocument(QJsonArray{val}).toJson(QJsonDocument::Compact);
    if (wrapped.size() >= 2 && wrapped.front() == '[' && wrapped.back() == ']')
        return wrapped.mid(1, wrapped.size() - 2);
    return QByteArrayLiteral("null");
}

void printValue(const QVariant &val, const CliOptions &opts)
{
    if (opts.json || opts.pretty) {
        const QJsonValue jv = QJsonValue::fromVariant(val);
        if (opts.pretty && (jv.isObject() || jv.isArray())) {
            const QByteArray out = jv.isObject()
                ? QJsonDocument(jv.toObject()).toJson(QJsonDocument::Indented)
                : QJsonDocument(jv.toArray()).toJson(QJsonDocument::Indented);
            writeBytes(out);
            return;
        }
        writeBytes(encodeJsonValueCompact(jv));
        std::fputc('\n', stdout);
        return;
    }

    if (val.typeId() == QMetaType::QString) {
        writeBytes(val.toString().toUtf8());
        std::fputc('\n', stdout);
        return;
    }
    writeBytes(encodeJsonValueCompact(QJsonValue::fromVariant(val)));
    std::fputc('\n', stdout);
}

QString formatDiffScalar(const QJsonValue &val)
{
    if (val.isString())
        return val.toString();
    return QString::fromUtf8(encodeJsonValueCompact(val));
}

QString variantTypeName(const QVariant &val)
{
    switch (val.typeId()) {
    case QMetaType::Bool:
        return QStringLiteral("bool");
    case QMetaType::Int:
    case QMetaType::UInt:
    case QMetaType::LongLong:
    case QMetaType::ULongLong:
        return QStringLiteral("int");
    case QMetaType::Double:
    case QMetaType::Float:
        return QStringLiteral("double");
    case QMetaType::QString:
        return QStringLiteral("string");
    case QMetaType::QStringList:
    case QMetaType::QVariantList:
    case QMetaType::QJsonArray:
        return QStringLiteral("array");
    case QMetaType::QVariantMap:
    case QMetaType::QJsonObject:
        return QStringLiteral("object");
    case QMetaType::Nullptr:
    case QMetaType::UnknownType:
        return QStringLiteral("null");
    default:
        break;
    }
    return QString::fromLatin1(val.typeName() ? val.typeName() : "any");
}

bool splitDottedKey(const QString &arg, QString *sectionOut, QString *keyOut)
{
    const qsizetype dot = arg.indexOf(QLatin1Char('.'));
    if (dot <= 0 || dot + 1 >= arg.size())
        return false;
    *sectionOut = arg.left(dot);
    *keyOut = arg.mid(dot + 1);
    return true;
}

QJsonObject buildSectionSchema(const QString &sec, const QVariantMap &defMap,
                               const QVariantMap &liveMap, bool haveLive)
{
    const auto &schemaRules = SettingsCore::Schema::instance();
    QJsonObject schema;
    QStringList keys = defMap.keys();
    keys.sort();
    for (const QString &key : keys) {
        const QVariant defVar = defMap.value(key);
        const QJsonValue defVal = QJsonValue::fromVariant(defVar);
        const bool hasLive = haveLive && liveMap.contains(key);
        const QJsonValue liveVal = hasLive ? QJsonValue::fromVariant(liveMap.value(key)) : defVal;
        QJsonObject entry;
        const SettingsCore::FieldRule *rule = schemaRules.fieldRule(sec, key);
        if (rule && rule->isInteger)
            entry.insert(QStringLiteral("type"), QStringLiteral("integer"));
        else if (rule)
            entry.insert(QStringLiteral("type"), SettingsCore::Schema::typeName(rule->type));
        else
            entry.insert(QStringLiteral("type"), variantTypeName(defVar));
        entry.insert(QStringLiteral("default"), defVal);
        entry.insert(QStringLiteral("value"), liveVal);
        entry.insert(QStringLiteral("modified"), hasLive && (liveVal != defVal));
        entry.insert(QStringLiteral("globalOnly"), schemaRules.isGlobalOnly(sec, key));
        if (rule) {
            if (rule->hasMin)
                entry.insert(QStringLiteral("min"), rule->min);
            if (rule->hasMax)
                entry.insert(QStringLiteral("max"), rule->max);
            if (!rule->enumValues.isEmpty())
                entry.insert(QStringLiteral("enum"), QJsonArray::fromStringList(rule->enumValues));
        }
        schema.insert(key, entry);
    }
    return schema;
}

QJsonObject buildSectionDiff(const QVariantMap &defMap, const QVariantMap &liveMap)
{
    QJsonObject diff;
    QStringList keys = defMap.keys();
    keys.sort();
    for (const QString &key : keys) {
        if (!liveMap.contains(key))
            continue;
        const QJsonValue defVal = QJsonValue::fromVariant(defMap.value(key));
        const QJsonValue liveVal = QJsonValue::fromVariant(liveMap.value(key));
        if (liveVal != defVal) {
            QJsonObject entry;
            entry.insert(QStringLiteral("default"), defVal);
            entry.insert(QStringLiteral("value"), liveVal);
            diff.insert(key, entry);
        }
    }
    return diff;
}

void printDiffTable(const QList<std::pair<QString, QJsonObject>> &rows)
{
    if (rows.isEmpty()) {
        std::puts("No differences from defaults.");
        return;
    }
    qsizetype keyWidth = 0;
    qsizetype defWidth = 0;
    for (const auto &row : rows) {
        keyWidth = std::max(keyWidth, row.first.size());
        defWidth = std::max(defWidth, formatDiffScalar(row.second.value(QStringLiteral("default"))).size());
    }
    for (const auto &row : rows) {
        const QString defStr = formatDiffScalar(row.second.value(QStringLiteral("default")));
        const QString valStr = formatDiffScalar(row.second.value(QStringLiteral("value")));
        std::printf("%-*s  %-*s  ->  %s\n",
                    static_cast<int>(keyWidth), qPrintable(row.first),
                    static_cast<int>(defWidth), qPrintable(defStr),
                    qPrintable(valStr));
    }
}

void printUsage(FILE *stream)
{
    std::fputs(
        "Usage: lerp-config-ctl [options] <command> [args...]\n"
        "\n"
        "Direct CLI for lerp-settingsd (works headless without lerp-shell):\n"
        "  - Reads via session D-Bus (org.lerp.Settings)\n"
        "  - Writes via authenticated admin peer bus ($XDG_RUNTIME_DIR/lerp-admin/bus)\n"
        "\n"
        "Global options (before command):\n"
        "  -h, --help                Show this help and exit\n"
        "  -v, --version             Show version and exit\n"
        "  --json                    Emit compact JSON output\n"
        "  --pretty                  Emit indented JSON output\n"
        "  --raw                     Emit raw scalar output\n"
        "\n"
        "Inspection & schema:\n"
        "  sections                  List all configuration sections\n"
        "  schema [section]          Key roster (no arg) or rich field schema with constraints\n"
        "  defaults <section>        Print canonical defaults JSON for a section\n"
        "  list [section]            Print embedded defaults (all or one section)\n"
        "  diff [section]            Show only keys differing from defaults\n"
        "  export [file]             Dump merged live config JSON to stdout or file\n"
        "  ping                      Ping lerp-settingsd over the admin peer bus\n"
        "\n"
        "Read & write:\n"
        "  get <section> [key]       Read a section JSON or single value\n"
        "  get <section.key>         Read a single value (dotted shorthand)\n"
        "  set <section> <key> <val> Write a typed value\n"
        "  set <section.key> <val>   Write a typed value (dotted shorthand)\n"
        "  patch <section> <json>    Atomically patch multiple keys in a section\n"
        "  patch-batch <json>        Atomically patch multiple sections\n"
        "  reset <section> [key]     Reset a section or single key to defaults\n"
        "  reset <section.key>       Reset a single key (dotted shorthand)\n"
        "  sync-greeter              Sync greeter configuration\n"
        "\n"
        "Examples:\n"
        "  lerp-config-ctl sections\n"
        "  lerp-config-ctl --json schema bar\n"
        "  lerp-config-ctl get bar.cursorSize\n"
        "  lerp-config-ctl set appearance.accent '#0A84FF'\n"
        "  lerp-config-ctl diff bar\n"
        "  lerp-config-ctl export ~/.config/lerp/backup.json\n",
        stream);
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QStringList rawArgs = app.arguments().mid(1);

    CliOptions opts;
    qsizetype idx = 0;
    while (idx < rawArgs.size()) {
        const QString &tok = rawArgs.at(idx);
        if (tok == QLatin1String("--")) {
            ++idx;
            break;
        }
        if (tok == QLatin1String("-h") || tok == QLatin1String("--help")) {
            opts.help = true;
            ++idx;
        } else if (tok == QLatin1String("-v") || tok == QLatin1String("--version")) {
            opts.version = true;
            ++idx;
        } else if (tok == QLatin1String("--json")) {
            opts.json = true;
            ++idx;
        } else if (tok == QLatin1String("--pretty")) {
            opts.pretty = true;
            ++idx;
        } else if (tok == QLatin1String("--raw")) {
            opts.raw = true;
            ++idx;
        } else if (tok.startsWith(QLatin1Char('-')) && tok.size() > 1) {
            std::fprintf(stderr, "lerp-config-ctl: unknown option '%s'\n", qPrintable(tok));
            printUsage(stderr);
            return 2;
        } else {
            break;
        }
    }

    if (opts.help) {
        printUsage(stdout);
        return 0;
    }
    if (opts.version) {
        std::printf("lerp-config-ctl %s (Qt %s)\n", kVersion, QT_VERSION_STR);
        return 0;
    }

    const QStringList args = rawArgs.mid(idx);
    if (args.isEmpty()) {
        printUsage(stderr);
        return 2;
    }

    const QString cmd = args.at(0);

    if (cmd == QLatin1String("help")) {
        printUsage(stdout);
        return 0;
    }
    if (cmd == QLatin1String("version")) {
        std::printf("lerp-config-ctl %s (Qt %s)\n", kVersion, QT_VERSION_STR);
        return 0;
    }

    const auto &defs = SettingsCore::Defaults::instance();

    if (cmd == QLatin1String("sections")) {
        QStringList secs = defs.sections();
        secs.sort();
        if (opts.json || opts.pretty || (!opts.raw && !stdoutIsTty())) {
            printJsonArray(QJsonArray::fromStringList(secs), opts);
            return 0;
        }
        for (const QString &sec : secs) {
            writeBytes(sec.toUtf8());
            std::fputc('\n', stdout);
        }
        return 0;
    }

    if (cmd == QLatin1String("defaults")) {
        if (args.size() < 2) {
            printUsage(stderr);
            return 2;
        }
        const QString sec = args.at(1);
        if (!defs.contains(sec)) {
            std::fprintf(stderr, "lerp-config-ctl: unknown section '%s'\n", qPrintable(sec));
            return 1;
        }
        printJson(QJsonObject::fromVariantMap(defs.section(sec)), opts);
        return 0;
    }

    if (cmd == QLatin1String("list")) {
        if (args.size() >= 2) {
            const QString sec = args.at(1);
            if (!defs.contains(sec)) {
                std::fprintf(stderr, "lerp-config-ctl: unknown section '%s'\n", qPrintable(sec));
                return 1;
            }
            printJson(QJsonObject::fromVariantMap(defs.section(sec)), opts);
            return 0;
        }
        QJsonObject all;
        QStringList secs = defs.sections();
        secs.sort();
        for (const QString &sec : secs)
            all.insert(sec, QJsonObject::fromVariantMap(defs.section(sec)));
        printJson(all, opts);
        return 0;
    }

    if (cmd == QLatin1String("schema")) {
        if (args.size() >= 2) {
            const QString sec = args.at(1);
            if (!defs.contains(sec)) {
                std::fprintf(stderr, "lerp-config-ctl: unknown section '%s'\n", qPrintable(sec));
                return 1;
            }
            SettingsCore::SettingsAdminClient client;
            bool liveOk = false;
            const QVariantMap liveMap = client.getDomain(sec, &liveOk);
            if (!liveOk) {
                std::fprintf(stderr, "lerp-config-ctl: warning: settings daemon unavailable; showing defaults\n");
            }
            printJson(buildSectionSchema(sec, defs.section(sec), liveMap, liveOk), opts);
            return 0;
        }
        QJsonObject roster;
        QStringList secs = defs.sections();
        secs.sort();
        for (const QString &sec : secs) {
            QStringList keys = defs.section(sec).keys();
            keys.sort();
            roster.insert(sec, QJsonArray::fromStringList(keys));
        }
        printJson(roster, opts);
        return 0;
    }

    SettingsCore::SettingsAdminClient client;

    if (cmd == QLatin1String("ping")) {
        QJsonObject res;
        QString err;
        if (!client.ping(&res, &err)) {
            std::fprintf(stderr, "lerp-config-ctl: %s\n", qPrintable(err));
            return 1;
        }
        printJson(res, opts);
        return 0;
    }

    if (cmd == QLatin1String("diff")) {
        const bool emitJson = opts.json || opts.pretty || (!opts.raw && !stdoutIsTty());
        if (args.size() >= 2) {
            const QString sec = args.at(1);
            if (!defs.contains(sec)) {
                std::fprintf(stderr, "lerp-config-ctl: unknown section '%s'\n", qPrintable(sec));
                return 1;
            }
            bool ok = false;
            const QVariantMap liveMap = client.getDomain(sec, &ok);
            if (!ok) {
                std::fprintf(stderr, "lerp-config-ctl: failed to read section '%s'\n",
                             qPrintable(sec));
                return 1;
            }
            const QJsonObject secDiff = buildSectionDiff(defs.section(sec), liveMap);
            if (emitJson) {
                printJson(secDiff, opts);
                return 0;
            }
            QList<std::pair<QString, QJsonObject>> rows;
            QStringList keys = secDiff.keys();
            keys.sort();
            for (const QString &k : keys)
                rows.append({sec + QLatin1Char('.') + k, secDiff.value(k).toObject()});
            printDiffTable(rows);
            return 0;
        }

        bool ok = false;
        const QJsonObject allLive = client.getAll(&ok);
        if (!ok) {
            std::fputs("lerp-config-ctl: failed to read live settings\n", stderr);
            return 1;
        }
        QJsonObject allDiff;
        QList<std::pair<QString, QJsonObject>> rows;
        QStringList secs = defs.sections();
        secs.sort();
        for (const QString &sec : secs) {
            const QVariantMap liveMap = allLive.value(sec).toObject().toVariantMap();
            const QJsonObject secDiff = buildSectionDiff(defs.section(sec), liveMap);
            if (!secDiff.isEmpty()) {
                allDiff.insert(sec, secDiff);
                QStringList keys = secDiff.keys();
                keys.sort();
                for (const QString &k : keys)
                    rows.append({sec + QLatin1Char('.') + k, secDiff.value(k).toObject()});
            }
        }
        if (emitJson) {
            printJson(allDiff, opts);
            return 0;
        }
        printDiffTable(rows);
        return 0;
    }

    if (cmd == QLatin1String("export")) {
        if (args.size() > 2) {
            printUsage(stderr);
            return 2;
        }
        bool ok = false;
        const QJsonObject allLive = client.getAll(&ok);
        if (!ok) {
            std::fputs("lerp-config-ctl: failed to read live settings\n", stderr);
            return 1;
        }
        QJsonObject merged = allLive;
        QStringList secs = defs.sections();
        secs.sort();
        for (const QString &sec : secs) {
            QJsonObject secObj = QJsonObject::fromVariantMap(defs.section(sec));
            const QJsonObject liveSec = allLive.value(sec).toObject();
            for (auto it = liveSec.constBegin(); it != liveSec.constEnd(); ++it)
                secObj.insert(it.key(), it.value());
            merged.insert(sec, secObj);
        }
        QByteArray out = QJsonDocument(merged).toJson(
            opts.json ? QJsonDocument::Compact : QJsonDocument::Indented);
        if (!out.endsWith('\n'))
            out.append('\n');
        if (args.size() == 1 || args.at(1) == QLatin1String("-")) {
            writeBytes(out);
            return 0;
        }
        const QString outPath = args.at(1);
        const QString dirPath = QFileInfo(outPath).absolutePath();
        if (!dirPath.isEmpty() && !QDir().mkpath(dirPath)) {
            std::fprintf(stderr, "lerp-config-ctl: failed to create directory '%s'\n",
                         qPrintable(dirPath));
            return 1;
        }
        QSaveFile sf(outPath);
        if (!sf.open(QIODevice::WriteOnly)) {
            std::fprintf(stderr, "lerp-config-ctl: cannot write '%s': %s\n",
                         qPrintable(outPath), qPrintable(sf.errorString()));
            return 1;
        }
        if (sf.write(out) != out.size() || !sf.commit()) {
            std::fprintf(stderr, "lerp-config-ctl: failed to save '%s': %s\n",
                         qPrintable(outPath), qPrintable(sf.errorString()));
            return 1;
        }
        return 0;
    }

    if (cmd == QLatin1String("get")) {
        if (args.size() < 2) {
            printUsage(stderr);
            return 2;
        }
        QString section = args.at(1);
        QString key;
        if (args.size() >= 3) {
            key = args.at(2);
        } else if (!splitDottedKey(args.at(1), &section, &key)) {
            bool ok = false;
            const QVariantMap dom = client.getDomain(section, &ok);
            if (!ok) {
                std::fprintf(stderr, "lerp-config-ctl: failed to read section '%s'\n",
                             qPrintable(section));
                return 1;
            }
            printJson(QJsonObject::fromVariantMap(dom), opts);
            return 0;
        }
        bool ok = false;
        const QVariant val = client.get(section, key, &ok);
        if (!ok) {
            std::fprintf(stderr, "lerp-config-ctl: failed to read %s.%s\n",
                         qPrintable(section), qPrintable(key));
            return 1;
        }
        printValue(val, opts);
        return 0;
    }

    if (cmd == QLatin1String("set")) {
        QString section;
        QString key;
        QString rawVal;
        if (args.size() >= 4) {
            section = args.at(1);
            key = args.at(2);
            rawVal = args.at(3);
        } else if (args.size() == 3 && splitDottedKey(args.at(1), &section, &key)) {
            rawVal = args.at(2);
        } else {
            printUsage(stderr);
            return 2;
        }
        QString err;
        if (!client.set(section, key, parseCliValue(rawVal).toVariant(), &err)) {
            std::fprintf(stderr, "lerp-config-ctl: %s\n", qPrintable(err));
            return 1;
        }
        return 0;
    }

    if (cmd == QLatin1String("patch")) {
        if (args.size() < 3) {
            printUsage(stderr);
            return 2;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(args.at(2).toUtf8());
        if (!doc.isObject()) {
            std::fputs("lerp-config-ctl: patch argument must be a JSON object\n", stderr);
            return 2;
        }
        QString err;
        if (!client.patch(args.at(1), doc.object().toVariantMap(), &err)) {
            std::fprintf(stderr, "lerp-config-ctl: %s\n", qPrintable(err));
            return 1;
        }
        return 0;
    }

    if (cmd == QLatin1String("patch-batch") || cmd == QLatin1String("patchBatch")) {
        if (args.size() < 2) {
            printUsage(stderr);
            return 2;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(args.at(1).toUtf8());
        if (!doc.isObject()) {
            std::fputs("lerp-config-ctl: patch-batch argument must be a JSON object\n", stderr);
            return 2;
        }
        QString err;
        if (!client.patchBatch(doc.object().toVariantMap(), &err)) {
            std::fprintf(stderr, "lerp-config-ctl: %s\n", qPrintable(err));
            return 1;
        }
        return 0;
    }

    if (cmd == QLatin1String("reset")) {
        if (args.size() < 2) {
            printUsage(stderr);
            return 2;
        }
        QString section = args.at(1);
        QString key;
        if (args.size() >= 3) {
            key = args.at(2);
        } else {
            splitDottedKey(args.at(1), &section, &key);
        }
        QString err;
        if (!client.reset(section, key, &err)) {
            std::fprintf(stderr, "lerp-config-ctl: %s\n", qPrintable(err));
            return 1;
        }
        return 0;
    }

    if (cmd == QLatin1String("sync-greeter")) {
        QString err;
        if (!client.syncGreeter(&err)) {
            std::fprintf(stderr, "lerp-config-ctl: %s\n", qPrintable(err));
            return 1;
        }
        return 0;
    }

    printUsage(stderr);
    return 2;
}
