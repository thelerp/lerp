#include "checks.h"
#include "checks_internal.h"
#include "io.h"
#include "manifest.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>

#include <algorithm>

using namespace check_detail;

int namingCheckMain(const QStringList &arguments)
{
    QString root = Manifest::rootFromExecutable();
    const QStringList rootArg = argumentsAfter(arguments, QStringLiteral("--root"));
    if (!rootArg.isEmpty())
        root = QDir::current().absoluteFilePath(rootArg.first());
    root = QDir(root).absolutePath();

    QStringList tracked;
    QProcess git;
    git.setWorkingDirectory(root);
    git.start(QStringLiteral("git"), {QStringLiteral("ls-files"), QStringLiteral("-z")});
    git.waitForFinished(-1);
    if (git.exitCode() == 0) {
        const QByteArray listing = git.readAllStandardOutput();
        for (const QByteArray &item : listing.split('\0'))
            if (!item.isEmpty())
                tracked << QString::fromUtf8(item);
    } else {
        const QStringList skipDirs = {
            QStringLiteral(".git"), QStringLiteral("build"), QStringLiteral("node_modules"),
            QStringLiteral("__pycache__"), QStringLiteral("dist"),
        };
        QDirIterator it(root, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString rel = relative(root, it.next());
            bool skip = false;
            for (const QString &part : rel.split(QLatin1Char('/')))
                if (skipDirs.contains(part))
                    skip = true;
            if (!skip)
                tracked << rel;
        }
        std::sort(tracked.begin(), tracked.end());
    }

    static const QRegularExpression retired(QStringLiteral(
        R"(\b(?:MacBar|MacDock|MacWidgets|MacUI|MacSettings|MacLock|MACSHELL_|macshell-[a-z0-9-]+)|quickshell/MacShell\b)"));
    static const QRegularExpression history(QStringLiteral(
        R"(^(CHANGELOG\.md|LICENSES/|THIRD_PARTY_NOTICES\.md|docs/adr/|tools/lerp-dev/))"));

    int bad = 0;
    for (const QString &rel : tracked) {
        if (history.match(rel).hasMatch())
            continue;
        if (retired.match(rel).hasMatch()) {
            out() << rel << ": path uses a retired name\n";
            ++bad;
        }
        const QFileInfo info(QDir(root).filePath(rel));
        if (!info.isFile() || info.isSymLink())
            continue;
        const QString text = readText(info.absoluteFilePath());
        if (text.isNull())
            continue;
        const QStringList lines = text.split(QLatin1Char('\n'));
        for (int i = 0; i < lines.size(); ++i) {
            const QString &line = lines.at(i);
            if (line.contains(QLatin1String("legacy-name")))
                continue;
            const QRegularExpressionMatch match = retired.match(line);
            if (match.hasMatch()) {
                out() << rel << ':' << (i + 1) << ": `" << match.captured(0)
                      << "` is a retired internal name\n";
                ++bad;
            }
        }
    }
    if (bad) {
        err() << "naming-check: " << bad << " use(s) of retired names\n";
        return 1;
    }
    out() << "naming-check: ok\n";
    return 0;
}
