#pragma once

#include "AsyncTask.h"
#include "SystemTypes.hpp"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

// AudioBridge: PulseAudio/PipeWire sound facts, sink balance,
// channel volumes, mono-audio accessibility and default-node selection.
class AudioBridge : public QObject
{
    Q_OBJECT

public:
    explicit AudioBridge(QObject *parent = nullptr);
    ~AudioBridge() override = default;

    lerp::core::AudioStateInfo soundState() const;
    void refreshSoundInfo();
    bool setSinkBalance(double balance);
    bool setChannelVolumes(double left, double right);
    QVariantMap audioA11yStatus() const;
    void refreshAudioA11yStatus();
    bool setMonoAudio(bool enabled);
    bool setDefaultAudioNode(const QString &nodeName, bool isSource = false);
    QVector<lerp::core::AudioStreamInfo> appStreams() const;
    void refreshAppStreams();
    bool setAppStreamVolume(quint32 index, bool isInput, double volume);
    bool setAppStreamMuted(quint32 index, bool isInput, bool muted);
    void playTestSound(const QString &channel = QStringLiteral("both"));
    void cancelPending();

    static QString formatSoundLabel(const QString &fileName);
    static QVariantList scanAlertSounds(const QStringList &directories);
    static bool isValidPulseSinkName(const QString &name);

signals:
    void soundStateReady(const lerp::core::AudioStateInfo &state);
    void audioA11yStatusReady(const QVariantMap &status);
    void appStreamsReady(const QVector<lerp::core::AudioStreamInfo> &streams);

private:
    lerp::core::async::Runner m_async{this};
};
