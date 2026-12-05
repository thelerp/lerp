#include "checks.h"
#include "checks_internal.h"
#include "io.h"
#include "manifest.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QRegularExpression>

using namespace check_detail;

int exportScanMain(const QStringList &arguments)
{
    QString root = Manifest::rootFromExecutable();
    const QStringList rootArgs = optionValues(arguments, QStringLiteral("--root"));
    if (!rootArgs.isEmpty())
        root = QDir::current().absoluteFilePath(rootArgs.first());
    root = QDir(root).absolutePath();
    const bool quiet = arguments.contains(QStringLiteral("--quiet"));

    const QStringList roots = {
        QStringLiteral("applications"), QStringLiteral("bin"), QStringLiteral("lib"),
        QStringLiteral("config"),
        QStringLiteral("compositor"), QStringLiteral("qml"), QStringLiteral("src"),
        QStringLiteral("scripts"), QStringLiteral("settings-core"),
        QStringLiteral("tools"),
        QStringLiteral("examples"), QStringLiteral("tests"), QStringLiteral("docs"),
        QStringLiteral("LICENSES"), QStringLiteral(".github"), QStringLiteral("manifest.toml"),
        QStringLiteral("install.sh"), QStringLiteral("uninstall.sh"), QStringLiteral("README.md"),
        QStringLiteral("SECURITY.md"), QStringLiteral("CONTRIBUTING.md"),
        QStringLiteral("CHANGELOG.md"), QStringLiteral("THIRD_PARTY_NOTICES.md"),
        QStringLiteral("justfile"), QStringLiteral("LICENSE"),
    };
    const QStringList skipDirs = {
        QStringLiteral(".git"), QStringLiteral("node_modules"), QStringLiteral("__pycache__"),
        QStringLiteral("build"),
    };
    const QStringList skipSuffix = {
        QStringLiteral("qsb"), QStringLiteral("so"), QStringLiteral("o"),
        QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
        QStringLiteral("webp"), QStringLiteral("ttf"), QStringLiteral("otf"),
        QStringLiteral("ttc"), QStringLiteral("woff"), QStringLiteral("woff2"),
    };
    static const QRegularExpression secret(
        QStringLiteral("BEGIN (?:OPENSSH|RSA|EC|PGP) PRIVATE KEY|"
                       "ghp_[A-Za-z0-9]{20,}|sk-[A-Za-z0-9]{20,}|"
                       "xox[baprs]-[A-Za-z0-9-]{10,}"));
    static const QRegularExpression home(
        QStringLiteral("/(?:home|Users|var/home)/([A-Za-z0-9._-]+)"));
    const QStringList placeholders = {
        QStringLiteral("user"), QStringLiteral("username"), QStringLiteral("yourname"),
        QStringLiteral("you"), QStringLiteral("example"), QStringLiteral("me"),
        QStringLiteral("..."),
    };

    QStringList problems;
    const auto scanFile = [&problems, &placeholders, &root](const QString &path) {
        const QString text = readText(path);
        if (text.isNull())
            return;
        const QString rel = relative(root, path);
        const QStringList lines = text.split(QLatin1Char('\n'));
        for (int i = 0; i < lines.size(); ++i) {
            const QString &line = lines.at(i);
            if (secret.match(line).hasMatch())
                problems << QStringLiteral("%1:%2: possible secret material").arg(rel).arg(i + 1);
            auto it = home.globalMatch(line);
            while (it.hasNext()) {
                const QString name = it.next().captured(1);
                if (!placeholders.contains(name)) {
                    problems << QStringLiteral("%1:%2: absolute home path for '%3'")
                                    .arg(rel).arg(i + 1).arg(name);
                }
            }
        }
    };

    for (const QString &name : roots) {
        const QFileInfo info(QDir(root).filePath(name));
        if (!info.exists())
            continue;
        if (info.isFile()) {
            scanFile(info.absoluteFilePath());
            continue;
        }
        QDirIterator it(info.absoluteFilePath(), QDir::Files | QDir::Hidden,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            const QString rel = relative(root, path);
            bool skip = false;
            for (const QString &part : rel.split(QLatin1Char('/')))
                if (skipDirs.contains(part))
                    skip = true;
            if (skip || skipSuffix.contains(QFileInfo(path).suffix().toLower()))
                continue;
            scanFile(path);
        }
    }

    if (!problems.isEmpty()) {
        for (const QString &problem : problems)
            err() << problem << '\n';
        err() << "export-scan: " << problems.size() << " problem(s)\n";
        return 1;
    }
    if (!quiet)
        out() << "export-scan: ok\n";
    return 0;
}
