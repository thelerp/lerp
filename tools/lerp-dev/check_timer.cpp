#include "checks.h"
#include "checks_internal.h"
#include "io.h"
#include "manifest.h"
#include "util.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QRegularExpression>
#include <QtMath>

#include <algorithm>
#include <cmath>

using namespace check_detail;

namespace {

int blockEnd(const QString &masked, int start)
{
    int depth = 0;
    for (int i = start; i < masked.size(); ++i) {
        if (masked.at(i) == QLatin1Char('{'))
            ++depth;
        else if (masked.at(i) == QLatin1Char('}')) {
            --depth;
            if (depth == 0)
                return i;
        }
    }
    return masked.size() - 1;
}

// Arithmetic evaluator: numeric literals, parentheses, unary +/-, and + - * / // %.
class NumberParser
{
public:
    explicit NumberParser(const QString &text)
        : m_text(text)
    {
    }

    bool parse(double *value)
    {
        m_pos = 0;
        const bool ok = expression(value);
        skipSpace();
        return ok && m_pos == m_text.size();
    }

private:
    void skipSpace()
    {
        while (m_pos < m_text.size() && m_text.at(m_pos).isSpace())
            ++m_pos;
    }

    bool expression(double *value)
    {
        if (!term(value))
            return false;
        for (;;) {
            skipSpace();
            if (m_pos >= m_text.size())
                return true;
            const QChar op = m_text.at(m_pos);
            if (op != QLatin1Char('+') && op != QLatin1Char('-'))
                return true;
            ++m_pos;
            double right = 0;
            if (!term(&right))
                return false;
            *value = op == QLatin1Char('+') ? *value + right : *value - right;
        }
    }

    bool term(double *value)
    {
        if (!factor(value))
            return false;
        for (;;) {
            skipSpace();
            if (m_pos >= m_text.size())
                return true;
            const QChar op = m_text.at(m_pos);
            if (op == QLatin1Char('*') || op == QLatin1Char('/')) {
                bool floor = false;
                ++m_pos;
                if (op == QLatin1Char('/') && m_pos < m_text.size()
                    && m_text.at(m_pos) == QLatin1Char('/')) {
                    floor = true;
                    ++m_pos;
                }
                double right = 0;
                if (!factor(&right))
                    return false;
                if (op == QLatin1Char('*')) {
                    *value = *value * right;
                } else {
                    if (right == 0)
                        return false;
                    *value = floor ? qFloor(*value / right) : *value / right;
                }
                continue;
            }
            if (op == QLatin1Char('%')) {
                ++m_pos;
                double right = 0;
                if (!factor(&right) || right == 0)
                    return false;
                *value = std::fmod(*value, right);
                continue;
            }
            return true;
        }
    }

    bool factor(double *value)
    {
        skipSpace();
        if (m_pos >= m_text.size())
            return false;
        if (m_text.at(m_pos) == QLatin1Char('+') || m_text.at(m_pos) == QLatin1Char('-')) {
            const bool negative = m_text.at(m_pos) == QLatin1Char('-');
            ++m_pos;
            if (!factor(value))
                return false;
            if (negative)
                *value = -*value;
            return true;
        }
        if (m_text.at(m_pos) == QLatin1Char('(')) {
            ++m_pos;
            if (!expression(value))
                return false;
            skipSpace();
            if (m_pos >= m_text.size() || m_text.at(m_pos) != QLatin1Char(')'))
                return false;
            ++m_pos;
            return true;
        }
        const int start = m_pos;
        while (m_pos < m_text.size()
               && (m_text.at(m_pos).isDigit() || m_text.at(m_pos) == QLatin1Char('.')))
            ++m_pos;
        bool ok = false;
        const double number = m_text.mid(start, m_pos - start).toDouble(&ok);
        if (ok)
            *value = number;
        return ok;
    }

    QString m_text;
    int m_pos = 0;
};

struct TimerScan {
    QStringList problems;
    QStringList notes;
};

TimerScan scanTimerFile(const QString &path, const QString &root)
{
    TimerScan result;
    const QString text = readText(path);
    const QString masked = maskQml(text);
    static const QRegularExpression timer(QStringLiteral("\\bTimer\\s*\\{"));
    static const QRegularExpression intervalRe(QStringLiteral("\\binterval\\s*:\\s*([^;\\n]+)"));
    static const QRegularExpression repeatRe(QStringLiteral("\\brepeat\\s*:\\s*true\\b"));
    static const QRegularExpression runningRe(QStringLiteral("\\brunning\\s*:\\s*([^;\\n]+)"));
    auto it = timer.globalMatch(masked);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        const int start = match.capturedEnd() - 1;
        const int end = blockEnd(masked, start);
        const QString block = text.mid(start, end - start + 1);
        const QRegularExpressionMatch interval = intervalRe.match(block);
        if (!interval.hasMatch())
            continue;
        const QString raw = interval.captured(1).trimmed();
        double value = 0;
        NumberParser parser(raw);
        if (!parser.parse(&value) || value > 200)
            continue;
        const bool repeating = repeatRe.match(block).hasMatch();
        const QRegularExpressionMatch running = runningRe.match(block);
        const int line = text.left(match.capturedStart()).count(QLatin1Char('\n')) + 1;
        const QString label = relative(root, path);
        if (repeating && !running.hasMatch()) {
            result.problems << QStringLiteral("%1:%2: repeating interval %3 ms without running:")
                                   .arg(label).arg(line).arg(raw);
        } else if (repeating && running.hasMatch()
                   && running.captured(1).trimmed() == QLatin1String("true")) {
            result.notes << QStringLiteral("%1:%2: repeating interval %3 ms is always running: true")
                                .arg(label).arg(line).arg(raw);
        }
    }
    return result;
}

} // namespace

int timerCheckMain(const QStringList &arguments)
{
    QString root = Manifest::rootFromExecutable();
    QString path = QStringLiteral("config/quickshell");
    const QStringList rootArg = argumentsAfter(arguments, QStringLiteral("--root"));
    if (!rootArg.isEmpty())
        root = QDir::current().absoluteFilePath(rootArg.first());
    const QStringList pathArg = argumentsAfter(arguments, QStringLiteral("--path"));
    if (!pathArg.isEmpty())
        path = pathArg.first();
    root = QDir(root).absolutePath();
    QString target = QDir(root).absoluteFilePath(path);
    QList<QPair<QString, QString>> targets;
    if (QFileInfo::exists(target)) {
        targets.append({root, target});
    } else if (rootArg.isEmpty() && pathArg.isEmpty()) {
        const QString classicRoot = Manifest::repoRoot(QStringLiteral("mac"), root);
        const QString classicTarget = QDir(classicRoot).absoluteFilePath(path);
        if (QFileInfo::exists(classicTarget))
            targets.append({classicRoot, classicTarget});
        const QString coreRoot = Manifest::repoRoot(QStringLiteral("core"), root);
        const QString coreTarget = QDir(coreRoot).absoluteFilePath(QStringLiteral("qml/LerpCore"));
        if (QFileInfo::exists(coreTarget))
            targets.append({coreRoot, coreTarget});
        if (targets.isEmpty()) {
            out() << "SKIP: timer-check: mac and core not present "
                     "(set LERP_MAC_DIR / LERP_CORE_DIR)\n";
            return 0;
        }
    } else {
        err() << "timer-check: path does not exist: " << target << '\n';
        return 2;
    }

    QStringList problems;
    QStringList warnings;
    int files = 0;
    for (const auto &entry : targets) {
        QDirIterator it(entry.second, {QStringLiteral("*.qml")}, QDir::Files | QDir::Hidden,
                        QDirIterator::Subdirectories);
        QStringList paths;
        while (it.hasNext())
            paths << it.next();
        std::sort(paths.begin(), paths.end());
        for (const QString &file : paths) {
            ++files;
            const TimerScan scan = scanTimerFile(file, entry.first);
            problems += scan.problems;
            warnings += scan.notes;
        }
    }
    if (!warnings.isEmpty()) {
        err() << "always-on fast timer(s) (review):\n";
        for (const QString &warning : warnings)
            err() << "  " << warning << '\n';
    }
    if (!problems.isEmpty()) {
        err() << "ungated fast timer(s):\n";
        for (const QString &problem : problems)
            err() << "  " << problem << '\n';
        err() << "FAILED: " << problems.size() << " timer(s)\n";
        return 1;
    }
    out() << "timer-check: ok (" << files << " QML files)\n";
    return 0;
}
