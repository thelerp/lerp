#include "checks.h"
#include "checks_internal.h"
#include "io.h"
#include "manifest.h"

#include <QDir>
#include <QDirIterator>
#include <QProcess>
#include <QStandardPaths>

#include <algorithm>

using namespace check_detail;

int luaCheckMain(const QStringList &arguments)
{
    Q_UNUSED(arguments);
    const QString root = Manifest::rootFromExecutable();
    const QDir config(root + QStringLiteral("/config/hypr"));
    QStringList files;
    QDirIterator it(config.absolutePath(), {QStringLiteral("*.lua")}, QDir::Files | QDir::Hidden,
                    QDirIterator::Subdirectories);
    while (it.hasNext())
        files << it.next();
    std::sort(files.begin(), files.end());
    if (files.isEmpty()) {
        err() << "lua-check: no Hyprland Lua files\n";
        return 1;
    }

    QString program;
    QStringList prefix;
    for (const QString &name : {QStringLiteral("luac"), QStringLiteral("luac5.5"),
                                QStringLiteral("luac5.4"), QStringLiteral("luac5.3"),
                                QStringLiteral("luac5.2"), QStringLiteral("luac5.1")}) {
        const QString path = QStandardPaths::findExecutable(name);
        if (!path.isEmpty()) {
            program = path;
            prefix = {QStringLiteral("-p")};
            break;
        }
    }
    if (program.isEmpty()) {
        for (const QString &name : {QStringLiteral("lua"), QStringLiteral("lua5.5"),
                                    QStringLiteral("lua5.4"), QStringLiteral("lua5.3"),
                                    QStringLiteral("lua5.2"), QStringLiteral("lua5.1"),
                                    QStringLiteral("luajit")}) {
            const QString path = QStandardPaths::findExecutable(name);
            if (!path.isEmpty()) {
                program = path;
                prefix = {QStringLiteral("-e"),
                          QStringLiteral("local f,e=loadfile(arg[1]); if not f then "
                                         "io.stderr:write(e..'\\n'); os.exit(1) end")};
                break;
            }
        }
    }
    if (program.isEmpty()) {
        err() << "lua-check: no Lua interpreter (install lua5.5 or luajit)\n";
        return 2;
    }

    int failed = 0;
    for (const QString &path : files) {
        QProcess process;
        process.start(program, prefix + QStringList{path});
        process.waitForFinished(-1);
        if (process.exitCode() != 0) {
            ++failed;
            QString message = QString::fromUtf8(process.readAllStandardError()).trimmed();
            if (message.isEmpty())
                message = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
            err() << relative(root, path) << ": " << message << '\n';
        }
    }
    if (failed) {
        err() << "lua-check: " << failed << " file(s) failed\n";
        return 1;
    }
    out() << "lua-check: ok (" << files.size() << " files)\n";
    return 0;
}
