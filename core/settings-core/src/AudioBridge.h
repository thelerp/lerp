#pragma once

#include "AsyncTask.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

// LerpSystem.AudioBridge: PulseAudio/PipeWire sound facts, sink balance,
// channel volumes, mono-audio accessibility and default-node selection.
class AudioBridge : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit AudioBridge(QObject *parent = nullptr);
    ~AudioBridge() override = default;

    Q_INVOKABLE QVariantMap soundInfo() const;
    Q_INVOKABLE void refreshSoundInfo();
    Q_INVOKABLE bool setSinkBalance(double balance);
    Q_INVOKABLE bool setChannelVolumes(double left, double right);
    Q_INVOKABLE QVariantMap audioA11yStatus() const;
    Q_INVOKABLE void refreshAudioA11yStatus();
    Q_INVOKABLE bool setMonoAudio(bool enabled);
    Q_INVOKABLE bool setDefaultAudioNode(const QString &nodeName, bool isSource = false);
    Q_INVOKABLE void cancelPending();

    static QString formatSoundLabel(const QString &fileName);
    static QVariantList scanAlertSounds(const QStringList &directories);
    static bool isValidPulseSinkName(const QString &name);

signals:
    void soundInfoReady(const QVariantMap &info);
    void audioA11yStatusReady(const QVariantMap &status);

private:
    LerpAsync::Runner m_async{this};
};
