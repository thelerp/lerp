#pragma once

// Internal Wayland data-control worker for ClipboardBridge.
// Not part of the public C++ API.

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

namespace lerp::core::clipboard {

struct SetSelectionCmd {
    QStringList mimeTypes;
    QString primaryMime;
    std::shared_ptr<const QByteArray> payload;
    std::shared_ptr<const QByteArray> pngFallback;
    QString hash;
};

struct WaylandCallbacks {
    std::function<void(quint64 generation, bool hasAvailable, bool availableVal, bool activeVal)> onStateUpdate;
    std::function<void(quint64 generation, const QString &kind, const QString &mime, const QString &ext,
                       QByteArray data, bool initialSelection)> onCaptured;
    std::function<bool(const QStringList &mimeTypes)> shouldIgnoreMimeTypes;
};

class WaylandClipboardWorker
{
public:
    WaylandClipboardWorker(QString selfSentinelMime, WaylandCallbacks callbacks);
    ~WaylandClipboardWorker();

    WaylandClipboardWorker(const WaylandClipboardWorker &) = delete;
    WaylandClipboardWorker &operator=(const WaylandClipboardWorker &) = delete;

    bool start(quint64 generation);
    void stop();
    bool isRunning() const;
    void submitSelection(SetSelectionCmd cmd);

private:
    struct State;
    std::unique_ptr<State> s;
};

} // namespace lerp::core::clipboard
