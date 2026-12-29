#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <memory>

// ClipboardBridge: native Wayland data-control clipboard history,
// selection server, and local emoji/font helpers.
class ClipboardBridge : public QObject
{
    Q_OBJECT

public:
    explicit ClipboardBridge(QObject *parent = nullptr);
    ~ClipboardBridge() override;

    bool available() const { return m_available; }
    bool active() const { return m_active; }
    int count() const;

    void start(const QString &cacheDir = QString());
    void stop();
    void setMaxEntries(int limit);
    QVariantList entries() const;
    bool copyText(const QString &text);
    bool copyEntry(qint64 id);
    QString materializeText(qint64 id) const;
    bool removeEntry(qint64 id);
    void wipe();
    QVariantMap emojiFontInfo() const;
    QVariantList loadEmojiData(const QString &path = QString()) const;

    static bool shouldIgnoreMimeTypes(const QStringList &mimeTypes);
    static QString makeTextPreview(const QString &text);
    static QVariantList parseEmojiFile(const QString &content);

Q_SIGNALS:
    void availableChanged();
    void activeChanged();
    void entriesChanged();
    void entryAdded(qint64 id);

private:
    struct Entry;
    struct Impl;

    void setAvailable(bool value);
    void setActive(bool value);
    void notifyEntriesChanged();
    bool loadHistory();
    bool saveHistory() const;
    void pruneEntriesLocked(bool *changed);
    void recordCapturedPayload(const QString &kind, const QString &mime, const QString &ext,
                               const QByteArray &data, bool initialSelection);

    std::unique_ptr<Impl> d;
    QString m_cacheDir;
    int m_maxEntries = 50;
    qint64 m_nextId = 0;
    quint64 m_generation = 0;
    bool m_available = false;
    bool m_active = false;
};
