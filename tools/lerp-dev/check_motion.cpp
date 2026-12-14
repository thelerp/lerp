#include "checks.h"
#include "checks_internal.h"
#include "io.h"
#include "jsonutil.h"
#include "manifest.h"
#include "util.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QRegularExpression>

#include <algorithm>

using namespace check_detail;

namespace {

QStringList qmlFiles(const QString &target)
{
    QStringList paths;
    QDirIterator it(target, {QStringLiteral("*.qml")}, QDir::Files | QDir::Hidden,
                    QDirIterator::Subdirectories);
    while (it.hasNext())
        paths << it.next();
    std::sort(paths.begin(), paths.end());
    return paths;
}

QString canonicalDuration(const QString &raw)
{
    bool ok = false;
    const double value = raw.toDouble(&ok);
    if (!ok)
        return raw;
    if (value == qint64(value))
        return QString::number(qint64(value));
    return QString::number(value, 'g', 15);
}

struct MotionFound {
    QMap<QString, QMap<QString, QList<int>>> files;
};

MotionFound scanMotion(const QString &target, const QString &root)
{
    MotionFound found;
    static const QRegularExpression duration(
        QStringLiteral("\\bduration\\s*:\\s*(-?\\d+(?:\\.\\d+)?)\\b"));
    for (const QString &path : qmlFiles(target)) {
        const QString text = readText(path);
        const QString masked = maskQml(text);
        const QString rel = relative(root, path);
        auto it = duration.globalMatch(masked);
        while (it.hasNext()) {
            const QRegularExpressionMatch match = it.next();
            const double value = match.captured(1).toDouble();
            if (value <= 0)
                continue;
            const QString tail = masked.mid(match.capturedEnd()).trimmed();
            if (!tail.isEmpty() && QStringLiteral("+-*/%?").contains(tail.at(0)))
                continue;
            const QString key = canonicalDuration(match.captured(1));
            const int line = masked.left(match.capturedStart()).count(QLatin1Char('\n')) + 1;
            found.files[rel][key].append(line);
        }
    }
    return found;
}

QList<QString> sortedByNumber(const QMap<QString, QList<int>> &values)
{
    QList<QString> keys = values.keys();
    std::sort(keys.begin(), keys.end(), [](const QString &a, const QString &b) {
        return a.toDouble() < b.toDouble();
    });
    return keys;
}

bool loadMotionBaseline(const QString &path, QJsonObject *allow, QString *problem)
{
    const QFileInfo info(path);
    if (!info.exists()) {
        *allow = QJsonObject();
        return true;
    }
    const QString text = readText(path);
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(text.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError) {
        *problem = QStringLiteral("motion-literal-check: invalid baseline %1: %2")
                       .arg(path, error.errorString());
        return false;
    }
    if (!document.isObject() || document.object().value(QStringLiteral("version")).toInt() != 1) {
        *problem = QStringLiteral("motion-literal-check: unsupported baseline schema in %1").arg(path);
        return false;
    }
    const QJsonValue value = document.object().value(QStringLiteral("allow"));
    if (!value.isObject()) {
        *problem = QStringLiteral("motion-literal-check: 'allow' must be an object in %1").arg(path);
        return false;
    }
    *allow = value.toObject();
    return true;
}

QList<QString> motionProblems(const MotionFound &found, const QJsonObject &allow)
{
    QList<QString> problems;
    QStringList names = allow.keys();
    std::sort(names.begin(), names.end());
    for (const QString &rel : names) {
        const QJsonValue entryValue = allow.value(rel);
        if (!entryValue.isObject()) {
            problems << QStringLiteral("baseline: %1: entry must be an object").arg(rel);
            continue;
        }
        const QJsonObject entry = entryValue.toObject();
        const QString reason = entry.value(QStringLiteral("reason")).toString();
        if (reason.trimmed().isEmpty()
            || reason.trimmed().toUpper().startsWith(QLatin1String("UNREVIEWED"))) {
            problems << QStringLiteral("baseline: %1: missing or unreviewed reason").arg(rel);
        }
        const QJsonValue durationsValue = entry.value(QStringLiteral("durations"));
        if (!durationsValue.isObject()) {
            problems << QStringLiteral("baseline: %1: 'durations' must be an object").arg(rel);
            continue;
        }
        const QJsonObject durations = durationsValue.toObject();
        const auto actual = found.files.value(rel);
        QList<QString> values = durations.keys();
        std::sort(values.begin(), values.end(), [](const QString &a, const QString &b) {
            return a.toDouble() < b.toDouble();
        });
        for (const QString &value : values) {
            const double number = durations.value(value).toDouble();
            const int count = int(number);
            if (number != count || count < 0) {
                problems << QStringLiteral("baseline: %1: bad count for duration %2")
                                .arg(rel, value);
                continue;
            }
            const QList<int> lines = actual.value(value);
            if (lines.size() < count) {
                problems << QStringLiteral("baseline: %1: allows %2 x duration: %3 but found %4 (stale)")
                                .arg(rel).arg(count).arg(value).arg(lines.size());
            } else if (lines.size() > count) {
                for (int i = count; i < lines.size(); ++i) {
                    problems << QStringLiteral("%1:%2: unallowlisted animation duration: %3 "
                                               "(baseline has %4)")
                                    .arg(rel).arg(lines.at(i)).arg(value).arg(count);
                }
            }
        }
        for (const QString &value : sortedByNumber(actual)) {
            if (!durations.contains(value)) {
                for (int line : actual.value(value))
                    problems << QStringLiteral("%1:%2: unallowlisted animation duration: %3")
                                    .arg(rel).arg(line).arg(value);
            }
        }
    }
    QStringList foundNames = found.files.keys();
    std::sort(foundNames.begin(), foundNames.end());
    for (const QString &rel : foundNames) {
        if (allow.contains(rel))
            continue;
        const auto values = found.files.value(rel);
        for (const QString &value : sortedByNumber(values)) {
            for (int line : values.value(value))
                problems << QStringLiteral("%1:%2: unallowlisted animation duration: %3")
                                .arg(rel).arg(line).arg(value);
        }
    }
    return problems;
}

} // namespace

int motionCheckMain(const QStringList &arguments)
{
    QString root = Manifest::rootFromExecutable();
    const QStringList rootArgs = optionValues(arguments, QStringLiteral("--root"));
    if (!rootArgs.isEmpty())
        root = QDir::current().absoluteFilePath(rootArgs.first());
    root = QDir(root).absolutePath();

    QStringList paths = optionValues(arguments, QStringLiteral("--path"));
    QString defaultShellRel = QStringLiteral("desktop");
    if (paths.isEmpty()) {
        auto resolveShellRel = [](const QString &base) -> QString {
            if (QFileInfo::exists(QDir(base).absoluteFilePath(QStringLiteral("desktop"))))
                return QStringLiteral("desktop");
            if (QFileInfo::exists(QDir(base).absoluteFilePath(QStringLiteral("config/quickshell/Mac"))))
                return QStringLiteral("config/quickshell/Mac");
            return {};
        };
        QString rel = resolveShellRel(root);
        if (rel.isEmpty() && rootArgs.isEmpty()) {
            const QString macRoot = Manifest::repoRoot(QStringLiteral("mac"), root);
            rel = resolveShellRel(macRoot);
            if (!rel.isEmpty()) {
                root = macRoot;
            } else {
                out() << "SKIP: motion-literal-check: mac not present (set LERP_MAC_DIR)\n";
                return 0;
            }
        }
        if (!rel.isEmpty())
            defaultShellRel = rel;
        paths << defaultShellRel;
    } else {
        defaultShellRel = paths.first();
    }
    QString baseline = defaultShellRel + QStringLiteral("/tests/motion-literals.json");
    const QStringList baselineArgs = optionValues(arguments, QStringLiteral("--baseline"));
    if (!baselineArgs.isEmpty())
        baseline = baselineArgs.first();
    if (!QDir::isAbsolutePath(baseline))
        baseline = QDir(root).absoluteFilePath(baseline);
    const bool update = arguments.contains(QStringLiteral("--update"));
    const bool quiet = arguments.contains(QStringLiteral("--quiet"));
    const QStringList reasonArgs = optionValues(arguments, QStringLiteral("--reason"));

    MotionFound found;
    for (const QString &relPath : paths) {
        const QString target = QDir(root).absoluteFilePath(relPath);
        if (!QFileInfo::exists(target)) {
            err() << "motion-literal-check: path does not exist: " << target << '\n';
            return 2;
        }
        const MotionFound part = scanMotion(target, root);
        for (auto it = part.files.begin(); it != part.files.end(); ++it) {
            auto &destination = found.files[it.key()];
            for (auto value = it.value().begin(); value != it.value().end(); ++value)
                destination[value.key()].append(value.value());
        }
    }

    if (update) {
        QJsonObject old;
        QString problem;
        if (!loadMotionBaseline(baseline, &old, &problem)) {
            err() << problem << '\n';
            return 2;
        }
        QJsonObject allow;
        QStringList names = found.files.keys();
        std::sort(names.begin(), names.end());
        for (const QString &rel : names) {
            QString why;
            const QJsonValue previous = old.value(rel);
            if (previous.isObject())
                why = previous.toObject().value(QStringLiteral("reason")).toString();
            if (why.trimmed().isEmpty()) {
                why = reasonArgs.isEmpty()
                    ? QStringLiteral("UNREVIEWED: add a reason for this file")
                    : reasonArgs.first();
            }
            QJsonObject durations;
            const auto values = found.files.value(rel);
            for (const QString &value : sortedByNumber(values))
                durations.insert(value, values.value(value).size());
            QJsonObject entry;
            entry.insert(QStringLiteral("reason"), why);
            entry.insert(QStringLiteral("durations"), durations);
            allow.insert(rel, entry);
        }
        QJsonObject data;
        data.insert(QStringLiteral("version"), 1);
        data.insert(QStringLiteral("note"),
                    QStringLiteral("Intentional literal animation durations. Each file needs a "
                                   "reason. Theme.fast/base/slow are the accessible tokens; "
                                   "everything else must be reviewed here. Update explicitly "
                                   "with --update."));
        data.insert(QStringLiteral("allow"), allow);
        QDir().mkpath(QFileInfo(baseline).absolutePath());
        QFile file(baseline);
        if (!file.open(QIODevice::WriteOnly)) {
            err() << "motion-literal-check: cannot write " << baseline << '\n';
            return 2;
        }
        file.write((jsonPretty(data) + QLatin1Char('\n')).toUtf8());
        file.close();
        int total = 0;
        for (const auto &values : found.files)
            for (const auto &lines : values)
                total += lines.size();
        out() << "motion-literal-check: baseline updated (" << total
              << " literal durations in " << found.files.size() << " files)\n";
        return 0;
    }

    QJsonObject allow;
    QString problem;
    if (!loadMotionBaseline(baseline, &allow, &problem)) {
        err() << problem << '\n';
        return 2;
    }
    if (!QFileInfo::exists(baseline) && !found.files.isEmpty()) {
        err() << "motion-literal-check: no baseline at " << baseline
              << "; route durations through Theme.fast/base/slow or create one with --update\n";
        allow = QJsonObject();
    }
    const QList<QString> problems = motionProblems(found, allow);
    int total = 0;
    for (const auto &values : found.files)
        for (const auto &lines : values)
            total += lines.size();
    int allowed = 0;
    for (auto it = allow.begin(); it != allow.end(); ++it) {
        if (!it.value().isObject())
            continue;
        const QJsonObject durations =
            it.value().toObject().value(QStringLiteral("durations")).toObject();
        for (auto value = durations.begin(); value != durations.end(); ++value)
            if (value.value().isDouble())
                allowed += int(value.value().toDouble());
    }
    if (!problems.isEmpty()) {
        err() << "motion literal(s) need Theme.fast/base/slow or a baseline reason:\n";
        for (const QString &item : problems)
            err() << "  " << item << '\n';
        err() << "FAILED: " << problems.size() << " problem(s)\n";
        return 1;
    }
    if (!quiet) {
        out() << "motion-literal-check: ok (" << total << " literal durations, " << allowed
              << " allowlisted in " << allow.size() << " files)\n";
    }
    return 0;
}
