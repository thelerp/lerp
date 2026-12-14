#pragma once

#include <QByteArray>
#include <QFileSystemWatcher>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTimer>

namespace SettingsCore {

// Persistence for one JSON object: atomic QSaveFile writes, a debounced
// write-behind handle and a file watcher. It never interprets the document.
class SettingsFile : public QObject
{
    Q_OBJECT

public:
    explicit SettingsFile(QString path, QObject *parent = nullptr);

    bool exists() const;

    // Reads and parses the file. Missing files return false with an empty
    // error. Malformed JSON returns false with a non-empty error.
    bool load(QJsonObject *object, QString *error);

    // Writes immediately, atomically. Returns false on I/O failure.
    bool saveNow(const QJsonObject &object, QString *error);
    void scheduleSave(const QJsonObject &object);
    void flush();
    bool hasPendingSave() const;
    void setSavePaused(bool paused);

    void setDebounceInterval(int milliseconds);

    QByteArray lastWritten() const;

signals:
    void externalChange();
    void saveFinished(bool ok, const QString &message);

private slots:
    void onWatcherChanged();
    void onDebounceTimeout();

private:
    void updateWatches();

    QString m_path;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QJsonObject m_pending;
    QByteArray m_lastWritten;
    bool m_hasPending = false;
    bool m_savePaused = false;
    bool m_seenFile = false;
};

} // namespace SettingsCore
