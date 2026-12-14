#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

// LerpFiles.AtomicFile: QSaveFile-backed writes for small JSON state files.
class AtomicFile : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit AtomicFile(QObject *parent = nullptr);
    Q_INVOKABLE bool write(const QString &path, const QString &contents);
};
