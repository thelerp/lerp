#pragma once

#include <QObject>
#include <QString>

// AtomicFile: QSaveFile-backed writes for small JSON state files.
class AtomicFile : public QObject
{
    Q_OBJECT

public:
    explicit AtomicFile(QObject *parent = nullptr);
    bool write(const QString &path, const QString &contents);
};
