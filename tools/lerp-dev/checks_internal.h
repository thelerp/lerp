#pragma once

#include <QDir>
#include <QFile>
#include <QString>
#include <QStringList>

namespace check_detail {

inline QString readText(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromUtf8(file.readAll());
}

inline QString relative(const QString &root, const QString &path)
{
    return QDir(root).relativeFilePath(path);
}

inline QStringList argumentsAfter(const QStringList &arguments, const QString &option)
{
    const int at = arguments.indexOf(option);
    if (at >= 0 && at + 1 < arguments.size())
        return {arguments.at(at + 1)};
    return {};
}

inline QStringList optionValues(const QStringList &arguments, const QString &option)
{
    QStringList values;
    for (int i = 0; i < arguments.size(); ++i) {
        if (arguments.at(i) != option)
            continue;
        if (i + 1 < arguments.size()) {
            values << arguments.at(i + 1);
            ++i;
        }
    }
    return values;
}

} // namespace check_detail
