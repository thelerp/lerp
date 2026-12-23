#pragma once

#include <QString>
#include <QStringList>

struct DialogOptions {
    QString title;
    QString text;
    QString kind;
    QString app;
    QString hint;
    QStringList buttons;
};

inline bool takeDialogOption(const QStringList &args, int &index, const QString &flag, QString *out)
{
    const QString &arg = args.at(index);
    if (arg == flag) {
        if (index + 1 < args.size()) {
            *out = args.at(++index);
            return true;
        }
        return false;
    }
    const QString prefix = flag + QLatin1Char('=');
    if (arg.startsWith(prefix)) {
        *out = arg.mid(prefix.size());
        return true;
    }
    return false;
}

inline DialogOptions parseDialogOptions(const QStringList &args,
                                        int startIndex = 0,
                                        bool applyDefaults = false)
{
    DialogOptions opts;
    QString rawButtons;
    for (int i = startIndex; i < args.size(); ++i) {
        if (takeDialogOption(args, i, QStringLiteral("--title"), &opts.title))
            continue;
        if (takeDialogOption(args, i, QStringLiteral("--text"), &opts.text))
            continue;
        if (takeDialogOption(args, i, QStringLiteral("--buttons"), &rawButtons))
            continue;
        if (takeDialogOption(args, i, QStringLiteral("--kind"), &opts.kind))
            continue;
        if (takeDialogOption(args, i, QStringLiteral("--app"), &opts.app))
            continue;
        if (takeDialogOption(args, i, QStringLiteral("--hint"), &opts.hint))
            continue;
    }
    if (!rawButtons.isEmpty()) {
        for (const QString &part : rawButtons.split(QLatin1Char(';'))) {
            const QString trimmed = part.trimmed();
            if (!trimmed.isEmpty())
                opts.buttons.append(trimmed);
        }
    }
    if (applyDefaults) {
        if (opts.title.isEmpty())
            opts.title = QStringLiteral("System Prompt");
        if (opts.buttons.isEmpty())
            opts.buttons = {QStringLiteral("Cancel"), QStringLiteral("OK")};
    }
    return opts;
}
