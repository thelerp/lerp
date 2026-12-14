#include "checks.h"
#include "checks_internal.h"
#include "io.h"
#include "manifest.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QRegularExpression>

using namespace check_detail;

int licenseCheckMain(const QStringList &arguments)
{
    QString root = Manifest::rootFromExecutable();
    const QStringList rootArg = argumentsAfter(arguments, QStringLiteral("--root"));
    if (!rootArg.isEmpty())
        root = QDir::current().absoluteFilePath(rootArg.first());
    root = QDir(root).absolutePath();
    const bool isSessionRepo = QFileInfo::exists(QDir(root).filePath(QStringLiteral("manifest.toml")));

    struct Required {
        QString label;
        QString base;
        QString path;
    };
    QList<Required> required = {
        {QStringLiteral("root LICENSE"), root, QStringLiteral("LICENSE")},
        {QStringLiteral("third-party notices"), root, QStringLiteral("THIRD_PARTY_NOTICES.md")},
    };
    if (isSessionRepo) {
        required.append({
            {QStringLiteral("Hyprland BSD"), root, QStringLiteral("LICENSES/BSD-3-Hyprland.txt")},
        });
    }

    QString shellBase;
    bool lookLayout = false;
    QString shellDirName = QStringLiteral("Mac");
    if (QFileInfo(QDir(root).filePath(QStringLiteral("desktop"))).isDir()
        && QFileInfo(QDir(root).filePath(QStringLiteral("look.toml"))).isFile()) {
        shellBase = root;
        lookLayout = true;
    } else if (QFileInfo(QDir(root).filePath(QStringLiteral("config/quickshell/Mac"))).isDir()) {
        shellBase = root;
    } else if (isSessionRepo) {
        const QString macSibling = Manifest::repoRoot(QStringLiteral("mac"), root);
        if (QFileInfo(macSibling + QStringLiteral("/desktop")).isDir()
            && QFileInfo(macSibling + QStringLiteral("/look.toml")).isFile()) {
            shellBase = macSibling;
            lookLayout = true;
        } else if (QFileInfo(macSibling + QStringLiteral("/config/quickshell/Mac")).isDir()) {
            shellBase = macSibling;
        } else {
            out() << "license check: note: mac not present, skipping shell license/source scan\n";
        }
    }
    if (!shellBase.isEmpty()) {
        if (lookLayout) {
            required.append({
                {QStringLiteral("shell MIT notice"), shellBase, QStringLiteral("desktop/LICENSE")},
                {QStringLiteral("lock MIT notice"), shellBase, QStringLiteral("lock/LICENSE")},
                {QStringLiteral("MacShell MIT text (mac)"), shellBase, QStringLiteral("LICENSES/MIT-MacShell.txt")},
                {QStringLiteral("Open Runde OFL (mac)"), shellBase, QStringLiteral("LICENSES/OFL-1.1.txt")},
                {QStringLiteral("Hugeicons MIT (mac)"), shellBase, QStringLiteral("LICENSES/MIT-Hugeicons.txt")},
            });
        } else {
            required.append({
                {QStringLiteral("shell MIT notice"), shellBase,
                 QStringLiteral("config/quickshell/") + shellDirName + QStringLiteral("/LICENSE")},
                {QStringLiteral("lock MIT notice"), shellBase, QStringLiteral("config/quickshell/LerpLock/LICENSE")},
                {QStringLiteral("MacShell MIT text (mac)"), shellBase, QStringLiteral("LICENSES/MIT-MacShell.txt")},
                {QStringLiteral("Open Runde OFL (mac)"), shellBase, QStringLiteral("LICENSES/OFL-1.1.txt")},
                {QStringLiteral("Hugeicons MIT (mac)"), shellBase, QStringLiteral("LICENSES/MIT-Hugeicons.txt")},
            });
        }
    }

    QString coreBase;
    if (isSessionRepo) {
        const QString sibling = Manifest::repoRoot(QStringLiteral("core"), root);
        if (QFileInfo(sibling).isDir()) {
            coreBase = sibling;
            if (QFileInfo(coreBase + QStringLiteral("/LICENSE")).isFile()) {
                required.append({QStringLiteral("core LICENSE"), coreBase, QStringLiteral("LICENSE")});
            }
            required.append({
                {QStringLiteral("gemoji MIT (core)"), coreBase, QStringLiteral("LICENSES/MIT-gemoji.txt")},
                {QStringLiteral("MacShell MIT text (core)"), coreBase, QStringLiteral("LICENSES/MIT-MacShell.txt")},
            });
        } else {
            out() << "license check: note: core not present, skipping core license/source scan\n";
        }
    }

    const QStringList noticeTokens = {
        QStringLiteral("Quickshell"), QStringLiteral("Hyprland"),
    };
    const QStringList fontDirs = lookLayout
        ? QStringList{QStringLiteral("surface/fonts")}
        : QStringList{
            QStringLiteral("config/quickshell/") + shellDirName + QStringLiteral("/assets/fonts"),
            QStringLiteral("config/quickshell/LerpSettings/assets/fonts"),
        };
    const QStringList suffixes = {
        QStringLiteral("qml"), QStringLiteral("js"), QStringLiteral("cpp"),
        QStringLiteral("hpp"), QStringLiteral("h"), QStringLiteral("c"),
        QStringLiteral("cc"), QStringLiteral("py"), QStringLiteral("sh"),
        QStringLiteral("lua"),
    };
    const QStringList excludeParts = {
        QStringLiteral("LICENSES"), QStringLiteral("docs"), QStringLiteral("node_modules"),
        QStringLiteral("__pycache__"), QStringLiteral(".git"), QStringLiteral("build"),
    };
    const QStringList excludeFiles = {
        QStringLiteral("config/quickshell/Mac/LICENSE"),
        QStringLiteral("config/quickshell/LerpLock/LICENSE"),
    };
    static const QRegularExpression incompatible(
        QStringLiteral("SPDX-License-Identifier:\\s*(?:GPL-2\\.0-only|AGPL-|Proprietary)"),
        QRegularExpression::CaseInsensitiveOption);

    QStringList errors;
    for (const Required &item : required) {
        const QFileInfo info(QDir(item.base).filePath(item.path));
        if (!info.isFile())
            errors << QStringLiteral("missing %1: %2").arg(item.label, item.path);
        else if (info.size() < 32)
            errors << QStringLiteral("%1 looks empty: %2").arg(item.label, item.path);
    }

    const QString rootLicense = readText(QDir(root).filePath(QStringLiteral("LICENSE")));
    if (!rootLicense.contains(QLatin1String("GNU GENERAL PUBLIC LICENSE"))
        || !rootLicense.contains(QLatin1String("Version 3"))) {
        errors << QStringLiteral("root LICENSE does not appear to be GNU GPL v3");
    }

    if (isSessionRepo) {
        const QString notices = readText(QDir(root).filePath(QStringLiteral("THIRD_PARTY_NOTICES.md")));
        for (const QString &token : noticeTokens)
            if (!notices.contains(token))
                errors << QStringLiteral("THIRD_PARTY_NOTICES.md does not mention %1").arg(token);
    }

    if (!shellBase.isEmpty()) {
        for (const QString &rel : fontDirs) {
            const QDir directory(QDir(shellBase).filePath(rel));
            if (!directory.exists())
                continue;
            bool found = false;
            for (const QString &name : directory.entryList(QDir::Files)) {
                if (name.startsWith(QLatin1String("OFL"), Qt::CaseInsensitive)
                    || name.startsWith(QLatin1String("ofl"), Qt::CaseInsensitive)) {
                    found = true;
                    break;
                }
            }
            if (!found)
                errors << QStringLiteral("font directory has no OFL notice: %1").arg(rel);
        }
    }

    QList<QPair<QString, QString>> scanTargets;
    for (const QString &rel : {QStringLiteral("scripts"), QStringLiteral("bin"),
                               QStringLiteral("lib"), QStringLiteral("tools"),
                               QStringLiteral("config/hypr"),
                               QStringLiteral("config/hypr-lerp"), QStringLiteral("compositor"),
                               QStringLiteral("src")}) {
        scanTargets.append({root, rel});
    }
    if (!shellBase.isEmpty()) {
        for (const QString &rel : {QStringLiteral("config/quickshell/") + shellDirName,
                                   QStringLiteral("config/quickshell/LerpSettings"),
                                   QStringLiteral("config/quickshell/LerpLock"),
                                   QStringLiteral("settings-core")}) {
            scanTargets.append({shellBase, rel});
        }
    }
    if (!coreBase.isEmpty()) {
        for (const QString &rel : {QStringLiteral("qml/Lerp/Core"),
                                   QStringLiteral("settings-core"),
                                   QStringLiteral("bin")}) {
            scanTargets.append({coreBase, rel});
        }
    }
    int scanned = 0;
    for (const auto &target : scanTargets) {
        const QDir directory(QDir(target.first).filePath(target.second));
        if (!directory.exists())
            continue;
        QDirIterator it(directory.absolutePath(), QDir::Files | QDir::Hidden,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            const QFileInfo info(path);
            if (!suffixes.contains(info.suffix()))
                continue;
            const QString rel = relative(target.first, path);
            if (excludeFiles.contains(rel))
                continue;
            bool excluded = false;
            for (const QString &part : rel.split(QLatin1Char('/')))
                if (excludeParts.contains(part))
                    excluded = true;
            if (excluded)
                continue;
            ++scanned;
            const QString text = readText(path);
            if (incompatible.match(text).hasMatch())
                errors << QStringLiteral("GPL-3.0-incompatible license header in source: %1").arg(rel);
        }
    }

    out() << "license check: " << required.size() << " required files, " << scanned
          << " source files scanned\n";
    if (!errors.isEmpty()) {
        for (const QString &error : errors)
            out() << "error: " << error << '\n';
        out() << "FAILED: " << errors.size() << " license issue(s)\n";
        return 1;
    }
    out() << "license check: ok\n";
    return 0;
}
