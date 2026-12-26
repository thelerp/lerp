#pragma once

#include "AsyncTask.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantMap>

#include <atomic>

class QThread;

// A11yBridge: native Hyprland IPC, state files, GSettings, and Orca/TTS helpers.
class A11yBridge : public QObject
{
    Q_OBJECT

public:
    explicit A11yBridge(QObject *parent = nullptr);
    ~A11yBridge() override;

    QVariantMap hyprStatus() const;
    void refreshHyprStatus();
    bool setZoom(double factor);
    bool setZoomRigid(bool rigid);
    bool setZoomBinds(bool kbd, bool scroll, const QString &mod,
                                  const QString &helperPath = QString());
    bool setShader(const QString &mode, const QString &assetsDir = QString());
    bool setBorders(bool on);
    bool setCursorSize(int size);

    QVariantMap shortcutStatus() const;
    void refreshShortcutStatus();
    bool setShortcutItems(const QStringList &items);
    bool setShortcutSpeak(bool speak);

    QVariantMap speechStatus() const;
    void refreshSpeechStatus();
    bool saveSpeech(const QString &key, const QString &value);
    bool setOrca(bool enabled);
    void speak(const QString &mode = QStringLiteral("sample"));
    void cancelPending();

    static QHash<QString, QString> parseEnvFile(const QString &path);
    static QVariant parseHyprOptionJson(const QByteArray &json,
                                        const QString &field = QString());
    static QStringList parseEspeakLangDir(
        const QString &dirPath = QStringLiteral("/usr/share/espeak-ng-data/lang/gmw"));
    static int mapWpmToSsipRate(int wpm);
    static QByteArray dotStuffSsipText(const QString &text);

signals:
    void hyprStatusReady(const QVariantMap &status);
    void shortcutStatusReady(const QVariantMap &status);
    void speechStatusReady(const QVariantMap &status);
    void speakFinished(bool ok, const QString &error);

private:
    lerp::core::async::Runner m_async{this};
    QList<QPointer<QThread>> m_workers;
    std::atomic<bool> m_speaking{false};
};
