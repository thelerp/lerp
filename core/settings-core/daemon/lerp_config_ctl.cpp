// CLI (`lerp-config-ctl`) talking to lerp-settingsd:
//   - Reads via session D-Bus (org.lerp.Settings)
//   - Writes via admin peer bus ($XDG_RUNTIME_DIR/lerp-admin/bus)

#include "Defaults.h"
#include "SettingsClient.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QString>
#include <QStringList>

#include <cstdio>

namespace {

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

void printJson(const QJsonObject &obj)
{
    const QByteArray out = QJsonDocument(obj).toJson(QJsonDocument::Indented);
    std::fwrite(out.constData(), 1, static_cast<size_t>(out.size()), stdout);
}

void printValue(const QVariant &val)
{
    if (val.typeId() == QMetaType::QString) {
        const QByteArray utf8 = val.toString().toUtf8();
        std::fwrite(utf8.constData(), 1, static_cast<size_t>(utf8.size()), stdout);
        std::fputc('\n', stdout);
        return;
    }
    const QByteArray wrapped =
        QJsonDocument(QJsonArray{QJsonValue::fromVariant(val)}).toJson(QJsonDocument::Compact);
    if (wrapped.size() >= 2 && wrapped.front() == '[' && wrapped.back() == ']') {
        const QByteArray inner = wrapped.mid(1, wrapped.size() - 2);
        std::fwrite(inner.constData(), 1, static_cast<size_t>(inner.size()), stdout);
        std::fputc('\n', stdout);
        return;
    }
    std::puts("null");
}

void printUsage()
{
    std::fputs(
        "Usage: lerp-config-ctl <command> [args...]\n"
        "  get <section> [key]\n"
        "  set <section> <key> <value>\n"
        "  patch <section> <json-object>\n"
        "  patch-batch <json-object>\n"
        "  reset <section> [key]\n"
        "  list [section]\n"
        "  schema\n"
        "  sync-greeter\n"
        "  ping\n",
        stderr);
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments().mid(1);
    if (args.isEmpty()) {
        printUsage();
        return 2;
    }

    const QString cmd = args.at(0);

    if (cmd == QLatin1String("list")) {
        const auto &defs = SettingsCore::Defaults::instance();
        if (args.size() >= 2) {
            const QString sec = args.at(1);
            if (!defs.contains(sec)) {
                std::fprintf(stderr, "lerp-config-ctl: unknown section '%s'\n", qPrintable(sec));
                return 1;
            }
            printJson(QJsonObject::fromVariantMap(defs.section(sec)));
            return 0;
        }
        QJsonObject all;
        for (const QString &sec : defs.sections())
            all.insert(sec, QJsonObject::fromVariantMap(defs.section(sec)));
        printJson(all);
        return 0;
    }

    if (cmd == QLatin1String("schema")) {
        const auto &defs = SettingsCore::Defaults::instance();
        QJsonObject roster;
        for (const QString &sec : defs.sections()) {
            QStringList keys = defs.section(sec).keys();
            keys.sort();
            roster.insert(sec, QJsonArray::fromStringList(keys));
        }
        printJson(roster);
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
        printJson(res);
        return 0;
    }

    if (cmd == QLatin1String("get")) {
        if (args.size() < 2) {
            printUsage();
            return 2;
        }
        const QString section = args.at(1);
        if (args.size() == 2) {
            bool ok = false;
            const QVariantMap dom = client.getDomain(section, &ok);
            if (!ok) {
                std::fprintf(stderr, "lerp-config-ctl: failed to read section '%s'\n",
                             qPrintable(section));
                return 1;
            }
            printJson(QJsonObject::fromVariantMap(dom));
            return 0;
        }
        bool ok = false;
        const QVariant val = client.get(section, args.at(2), &ok);
        if (!ok) {
            std::fprintf(stderr, "lerp-config-ctl: failed to read %s.%s\n",
                         qPrintable(section), qPrintable(args.at(2)));
            return 1;
        }
        printValue(val);
        return 0;
    }

    if (cmd == QLatin1String("set")) {
        if (args.size() < 4) {
            printUsage();
            return 2;
        }
        QString err;
        if (!client.set(args.at(1), args.at(2), parseCliValue(args.at(3)).toVariant(), &err)) {
            std::fprintf(stderr, "lerp-config-ctl: %s\n", qPrintable(err));
            return 1;
        }
        return 0;
    }

    if (cmd == QLatin1String("patch")) {
        if (args.size() < 3) {
            printUsage();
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
            printUsage();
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
            printUsage();
            return 2;
        }
        QString err;
        const QString key = args.size() >= 3 ? args.at(2) : QString();
        if (!client.reset(args.at(1), key, &err)) {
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

    printUsage();
    return 2;
}
