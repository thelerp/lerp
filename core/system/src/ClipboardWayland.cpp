#include "ClipboardWayland.h"
#include "ClipboardStorage.h"

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <memory>
#include <mutex>
#include <poll.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>
#include <vector>

#ifdef LERP_HAVE_DATA_CONTROL
// libstdc++'s C++20+ <math.h> wrapper injects `using std::lerp;` into the global
// namespace, colliding with `namespace lerp`. `<wayland-util.h>` includes `<math.h>`
// solely for standard math helpers; pull in `<cmath>` instead.
#include <cmath>
#if defined(__GLIBCXX__) && !defined(_GLIBCXX_MATH_H)
#define _GLIBCXX_MATH_H 1
using std::round;
#endif
#include <wayland-client.h>
#include "ext-data-control-v1-client-protocol.h"
#include "wlr-data-control-unstable-v1-client-protocol.h"
#endif

namespace lerp::core::clipboard {

#ifdef LERP_HAVE_DATA_CONTROL

namespace {

constexpr qint64 kReceiveTimeoutMs = 500;
constexpr qint64 kSendTimeoutMs = 2000;
constexpr size_t kMaxOfferMimeTypes = 256;
constexpr size_t kMaxConcurrentIncoming = 4;
constexpr size_t kMaxConcurrentOutgoing = 16;

void blockAndDrainSigpipe()
{
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGPIPE);
    ::pthread_sigmask(SIG_BLOCK, &set, nullptr);
}

void drainPendingSigpipe()
{
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGPIPE);
    timespec ts{0, 0};
    while (::sigtimedwait(&set, nullptr, &ts) == SIGPIPE) {
    }
}

void writeWakeByte(int fd)
{
    if (fd < 0)
        return;
    const char b = 1;
    ssize_t r;
    do {
        r = ::write(fd, &b, 1);
    } while (r < 0 && errno == EINTR);
}

void drainWakePipe(int fd)
{
    if (fd < 0)
        return;
    char buf[64];
    for (;;) {
        const ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (n == 0)
            break;
    }
}

} // namespace

struct WaylandClipboardWorker::State {
    struct OfferState {
        void *proxy = nullptr;
        bool isExt = false;
        QStringList mimeTypes;
    };

    struct SourceState {
        State *owner = nullptr;
        void *proxy = nullptr;
        bool isExt = false;
        QString primaryMime;
        std::shared_ptr<const QByteArray> payload;
        std::shared_ptr<const QByteArray> pngFallback;
        QString hash;
    };

    struct IncomingTransfer {
        int fd = -1;
        QString kind;
        QString mime;
        QString ext;
        qsizetype maxBytes = 0;
        bool initialSelection = false;
        QByteArray data;
        std::chrono::steady_clock::time_point deadline;
    };

    struct OutgoingTransfer {
        int fd = -1;
        std::shared_ptr<const QByteArray> payload;
        qsizetype offset = 0;
        std::chrono::steady_clock::time_point deadline;
    };

    QString selfSentinelMime;
    WaylandCallbacks callbacks;

    std::thread workerThread;
    std::atomic<bool> stopRequested{false};
    std::atomic<bool> workerRunning{false};
    int wakeupPipe[2] = {-1, -1};

    std::mutex cmdMutex;
    std::deque<SetSelectionCmd> pendingCommands;

    quint64 generation = 0;

    wl_display *display = nullptr;
    wl_registry *registry = nullptr;
    wl_seat *seat = nullptr;
    ext_data_control_manager_v1 *extManager = nullptr;
    ext_data_control_device_v1 *extDevice = nullptr;
    zwlr_data_control_manager_v1 *wlrManager = nullptr;
    zwlr_data_control_device_v1 *wlrDevice = nullptr;

    uint32_t seatName = 0;
    uint32_t seatVersion = 0;
    bool hasSeat = false;

    uint32_t extMgrName = 0;
    uint32_t extMgrVersion = 0;
    bool hasExtMgr = false;

    uint32_t wlrMgrName = 0;
    uint32_t wlrMgrVersion = 0;
    bool hasWlrMgr = false;

    bool useExt = false;
    bool deviceFinished = false;
    bool seenFirstSelection = false;

    std::unordered_map<void *, std::unique_ptr<OfferState>> pendingOffers;
    std::deque<void *> pendingOfferOrder;
    std::unique_ptr<OfferState> currentSelectionOffer;

    std::unordered_map<void *, std::unique_ptr<SourceState>> activeSources;
    void *activeSourceProxy = nullptr;
    QString activeSourceHash;

    std::vector<IncomingTransfer> incomingTransfers;
    std::vector<OutgoingTransfer> outgoingTransfers;

    State(QString sentinel, WaylandCallbacks cbs)
        : selfSentinelMime(std::move(sentinel))
        , callbacks(std::move(cbs))
    {
    }

    void destroyOfferProxy(void *proxy, bool isExt)
    {
        if (!proxy)
            return;
        if (isExt)
            ext_data_control_offer_v1_destroy(static_cast<ext_data_control_offer_v1 *>(proxy));
        else
            zwlr_data_control_offer_v1_destroy(static_cast<zwlr_data_control_offer_v1 *>(proxy));
    }

    void destroySourceProxy(void *proxy, bool isExt)
    {
        if (!proxy)
            return;
        if (isExt)
            ext_data_control_source_v1_destroy(static_cast<ext_data_control_source_v1 *>(proxy));
        else
            zwlr_data_control_source_v1_destroy(static_cast<zwlr_data_control_source_v1 *>(proxy));
    }

    void erasePendingOffer(void *proxy)
    {
        pendingOffers.erase(proxy);
        pendingOfferOrder.erase(
            std::remove(pendingOfferOrder.begin(), pendingOfferOrder.end(), proxy),
            pendingOfferOrder.end());
    }

    void evictOldestPendingOffer()
    {
        while (pendingOffers.size() >= 64) {
            void *victim = nullptr;
            while (!pendingOfferOrder.empty()) {
                void *cand = pendingOfferOrder.front();
                pendingOfferOrder.pop_front();
                if (pendingOffers.find(cand) != pendingOffers.end()) {
                    victim = cand;
                    break;
                }
            }
            if (!victim) {
                if (pendingOffers.empty())
                    break;
                victim = pendingOffers.begin()->first;
            }
            auto it = pendingOffers.find(victim);
            if (it != pendingOffers.end()) {
                destroyOfferProxy(it->first, it->second->isExt);
                pendingOffers.erase(it);
            }
        }
    }

    void handlePrimarySelection(void *offerProxy, bool isExt)
    {
        if (!offerProxy)
            return;
        if (currentSelectionOffer && currentSelectionOffer->proxy == offerProxy)
            return;
        destroyOfferProxy(offerProxy, isExt);
        erasePendingOffer(offerProxy);
    }

    void handleSelection(void *offerProxy, bool isExt)
    {
        const bool isInitial = !seenFirstSelection;
        seenFirstSelection = true;

        if (!currentSelectionOffer || currentSelectionOffer->proxy != offerProxy) {
            if (currentSelectionOffer) {
                destroyOfferProxy(currentSelectionOffer->proxy, currentSelectionOffer->isExt);
                currentSelectionOffer.reset();
            }

            if (!offerProxy)
                return;

            auto it = pendingOffers.find(offerProxy);
            if (it != pendingOffers.end()) {
                currentSelectionOffer = std::move(it->second);
                erasePendingOffer(offerProxy);
            } else {
                auto offer = std::make_unique<OfferState>();
                offer->proxy = offerProxy;
                offer->isExt = isExt;
                currentSelectionOffer = std::move(offer);
                return;
            }
        }

        OfferState *offer = currentSelectionOffer.get();
        if (!offer)
            return;

        if (offer->mimeTypes.contains(selfSentinelMime))
            return;

        if (callbacks.shouldIgnoreMimeTypes && callbacks.shouldIgnoreMimeTypes(offer->mimeTypes))
            return;

        const MimeChoice choice = pickPreferredMime(offer->mimeTypes);
        if (!choice.valid())
            return;

        if (incomingTransfers.size() >= kMaxConcurrentIncoming) {
            ::close(incomingTransfers.front().fd);
            incomingTransfers.erase(incomingTransfers.begin());
        }

        int fds[2] = {-1, -1};
        if (::pipe2(fds, O_CLOEXEC | O_NONBLOCK) != 0)
            return;

        const QByteArray mimeUtf8 = choice.offeredMime.toUtf8();
        if (isExt) {
            ext_data_control_offer_v1_receive(
                static_cast<ext_data_control_offer_v1 *>(offerProxy),
                mimeUtf8.constData(),
                fds[1]);
        } else {
            zwlr_data_control_offer_v1_receive(
                static_cast<zwlr_data_control_offer_v1 *>(offerProxy),
                mimeUtf8.constData(),
                fds[1]);
        }
        ::close(fds[1]);
        wl_display_flush(display);

        IncomingTransfer xfer;
        xfer.fd = fds[0];
        xfer.kind = choice.kind;
        xfer.mime = choice.normalizedMime;
        xfer.ext = choice.ext;
        xfer.maxBytes = choice.maxBytes;
        xfer.initialSelection = isInitial;
        xfer.deadline = std::chrono::steady_clock::now()
            + std::chrono::milliseconds(kReceiveTimeoutMs);
        incomingTransfers.push_back(std::move(xfer));
    }

    void handleSourceSend(SourceState *src, const char *mimeType, int32_t fd)
    {
        if (fd < 0)
            return;
        if (!src || !mimeType) {
            ::close(fd);
            return;
        }

        const QString requested = QString::fromUtf8(mimeType);
        if (requested == selfSentinelMime) {
            ::close(fd);
            return;
        }

        std::shared_ptr<const QByteArray> bytes = src->payload;
        if (requested.compare(QStringLiteral("image/png"), Qt::CaseInsensitive) == 0
            && src->primaryMime.compare(QStringLiteral("image/png"), Qt::CaseInsensitive) != 0
            && src->pngFallback && !src->pngFallback->isEmpty()) {
            bytes = src->pngFallback;
        }

        if (!bytes || bytes->isEmpty()) {
            ::close(fd);
            return;
        }

        const int flags = ::fcntl(fd, F_GETFL, 0);
        if (flags < 0 || ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
            ::close(fd);
            return;
        }

        qsizetype offset = 0;
        while (offset < bytes->size()) {
            const ssize_t n = ::write(fd, bytes->constData() + offset,
                                      static_cast<size_t>(bytes->size() - offset));
            if (n > 0) {
                offset += static_cast<qsizetype>(n);
                continue;
            }
            if (n < 0 && errno == EINTR)
                continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                if (outgoingTransfers.size() < kMaxConcurrentOutgoing) {
                    OutgoingTransfer out;
                    out.fd = fd;
                    out.payload = std::move(bytes);
                    out.offset = offset;
                    out.deadline = std::chrono::steady_clock::now()
                        + std::chrono::milliseconds(kSendTimeoutMs);
                    outgoingTransfers.push_back(std::move(out));
                    return;
                }
                break;
            }
            if (n < 0 && errno == EPIPE)
                drainPendingSigpipe();
            break;
        }

        ::close(fd);
    }

    void handleSourceCancelled(void *sourceProxy, bool isExt)
    {
        auto it = activeSources.find(sourceProxy);
        if (it != activeSources.end()) {
            if (activeSourceProxy == sourceProxy) {
                activeSourceProxy = nullptr;
                activeSourceHash.clear();
            }
            activeSources.erase(it);
        }
        destroySourceProxy(sourceProxy, isExt);
    }

    void applySetSelection(SetSelectionCmd cmd)
    {
        if (deviceFinished)
            return;

        if (useExt) {
            if (!extManager || !extDevice)
                return;
            ext_data_control_source_v1 *src = ext_data_control_manager_v1_create_data_source(extManager);
            if (!src)
                return;

            auto state = std::make_unique<SourceState>();
            state->owner = this;
            state->proxy = src;
            state->isExt = true;
            state->primaryMime = cmd.primaryMime;
            state->payload = std::move(cmd.payload);
            state->pngFallback = std::move(cmd.pngFallback);
            state->hash = cmd.hash;

            static const ext_data_control_source_v1_listener kExtSourceListener = {
                [](void *data, ext_data_control_source_v1 *, const char *mime, int32_t fd) {
                    auto *s = static_cast<SourceState *>(data);
                    s->owner->handleSourceSend(s, mime, fd);
                },
                [](void *data, ext_data_control_source_v1 *proxy) {
                    auto *s = static_cast<SourceState *>(data);
                    s->owner->handleSourceCancelled(proxy, true);
                },
            };

            ext_data_control_source_v1_add_listener(src, &kExtSourceListener, state.get());
            for (const QString &mime : cmd.mimeTypes) {
                const QByteArray utf8 = mime.toUtf8();
                ext_data_control_source_v1_offer(src, utf8.constData());
            }
            const QByteArray sentinel = selfSentinelMime.toUtf8();
            ext_data_control_source_v1_offer(src, sentinel.constData());

            activeSourceProxy = src;
            activeSourceHash = state->hash;
            activeSources.emplace(src, std::move(state));
            ext_data_control_device_v1_set_selection(extDevice, src);
            wl_display_flush(display);
        } else {
            if (!wlrManager || !wlrDevice)
                return;
            zwlr_data_control_source_v1 *src = zwlr_data_control_manager_v1_create_data_source(wlrManager);
            if (!src)
                return;

            auto state = std::make_unique<SourceState>();
            state->owner = this;
            state->proxy = src;
            state->isExt = false;
            state->primaryMime = cmd.primaryMime;
            state->payload = std::move(cmd.payload);
            state->pngFallback = std::move(cmd.pngFallback);
            state->hash = cmd.hash;

            static const zwlr_data_control_source_v1_listener kWlrSourceListener = {
                [](void *data, zwlr_data_control_source_v1 *, const char *mime, int32_t fd) {
                    auto *s = static_cast<SourceState *>(data);
                    s->owner->handleSourceSend(s, mime, fd);
                },
                [](void *data, zwlr_data_control_source_v1 *proxy) {
                    auto *s = static_cast<SourceState *>(data);
                    s->owner->handleSourceCancelled(proxy, false);
                },
            };

            zwlr_data_control_source_v1_add_listener(src, &kWlrSourceListener, state.get());
            for (const QString &mime : cmd.mimeTypes) {
                const QByteArray utf8 = mime.toUtf8();
                zwlr_data_control_source_v1_offer(src, utf8.constData());
            }
            const QByteArray sentinel = selfSentinelMime.toUtf8();
            zwlr_data_control_source_v1_offer(src, sentinel.constData());

            activeSourceProxy = src;
            activeSourceHash = state->hash;
            activeSources.emplace(src, std::move(state));
            zwlr_data_control_device_v1_set_selection(wlrDevice, src);
            wl_display_flush(display);
        }
    }

    void processPendingCommands()
    {
        std::deque<SetSelectionCmd> batch;
        {
            std::lock_guard<std::mutex> lock(cmdMutex);
            batch.swap(pendingCommands);
        }
        while (!batch.empty()) {
            applySetSelection(std::move(batch.front()));
            batch.pop_front();
        }
    }

    void postStateUpdate(bool hasAvailable, bool availableVal, bool activeVal)
    {
        if (callbacks.onStateUpdate)
            callbacks.onStateUpdate(generation, hasAvailable, availableVal, activeVal);
    }

    void postCaptured(const QString &kind, const QString &mime, const QString &ext,
                      QByteArray data, bool initialSelection)
    {
        if (data.isEmpty())
            return;
        if (!activeSourceHash.isEmpty() && computeSha256Hex(data) == activeSourceHash)
            return;

        if (callbacks.onCaptured)
            callbacks.onCaptured(generation, kind, mime, ext, std::move(data), initialSelection);
    }

    void cleanupWayland()
    {
        for (auto &in : incomingTransfers) {
            if (in.fd >= 0)
                ::close(in.fd);
        }
        incomingTransfers.clear();

        for (auto &out : outgoingTransfers) {
            if (out.fd >= 0)
                ::close(out.fd);
        }
        outgoingTransfers.clear();

        for (auto &kv : pendingOffers)
            destroyOfferProxy(kv.first, kv.second->isExt);
        pendingOffers.clear();
        pendingOfferOrder.clear();

        if (currentSelectionOffer) {
            destroyOfferProxy(currentSelectionOffer->proxy, currentSelectionOffer->isExt);
            currentSelectionOffer.reset();
        }

        for (auto &kv : activeSources)
            destroySourceProxy(kv.first, kv.second->isExt);
        activeSources.clear();
        activeSourceProxy = nullptr;
        activeSourceHash.clear();

        if (extDevice) {
            ext_data_control_device_v1_destroy(extDevice);
            extDevice = nullptr;
        }
        if (extManager) {
            ext_data_control_manager_v1_destroy(extManager);
            extManager = nullptr;
        }
        if (wlrDevice) {
            zwlr_data_control_device_v1_destroy(wlrDevice);
            wlrDevice = nullptr;
        }
        if (wlrManager) {
            zwlr_data_control_manager_v1_destroy(wlrManager);
            wlrManager = nullptr;
        }
        if (seat) {
            wl_seat_destroy(seat);
            seat = nullptr;
        }
        if (registry) {
            wl_registry_destroy(registry);
            registry = nullptr;
        }
        if (display) {
            wl_display_disconnect(display);
            display = nullptr;
        }

        hasSeat = false;
        hasExtMgr = false;
        hasWlrMgr = false;
        useExt = false;
        deviceFinished = false;
        seenFirstSelection = false;
    }

    void runWorker()
    {
        blockAndDrainSigpipe();

        display = wl_display_connect(nullptr);
        if (!display) {
            workerRunning.store(false);
            postStateUpdate(true, false, false);
            return;
        }

        registry = wl_display_get_registry(display);
        if (!registry) {
            cleanupWayland();
            workerRunning.store(false);
            postStateUpdate(true, false, false);
            return;
        }

        static const wl_registry_listener kRegistryListener = {
            [](void *data, wl_registry *, uint32_t name, const char *iface, uint32_t version) {
                auto *self = static_cast<State *>(data);
                if (!self->hasSeat && std::strcmp(iface, wl_seat_interface.name) == 0) {
                    self->seatName = name;
                    self->seatVersion = version;
                    self->hasSeat = true;
                } else if (!self->hasExtMgr
                           && std::strcmp(iface, ext_data_control_manager_v1_interface.name) == 0) {
                    self->extMgrName = name;
                    self->extMgrVersion = version;
                    self->hasExtMgr = true;
                } else if (!self->hasWlrMgr
                           && std::strcmp(iface, zwlr_data_control_manager_v1_interface.name) == 0) {
                    self->wlrMgrName = name;
                    self->wlrMgrVersion = version;
                    self->hasWlrMgr = true;
                }
            },
            [](void *data, wl_registry *, uint32_t name) {
                auto *self = static_cast<State *>(data);
                if (self->hasSeat && self->seatName == name)
                    self->hasSeat = false;
                if (self->hasExtMgr && self->extMgrName == name)
                    self->hasExtMgr = false;
                if (self->hasWlrMgr && self->wlrMgrName == name)
                    self->hasWlrMgr = false;
            },
        };

        wl_registry_add_listener(registry, &kRegistryListener, this);
        if (wl_display_roundtrip(display) < 0) {
            cleanupWayland();
            workerRunning.store(false);
            postStateUpdate(true, false, false);
            return;
        }

        if (!hasSeat || (!hasExtMgr && !hasWlrMgr)) {
            cleanupWayland();
            workerRunning.store(false);
            postStateUpdate(true, false, false);
            return;
        }

        seat = static_cast<wl_seat *>(
            wl_registry_bind(registry, seatName, &wl_seat_interface, std::min<uint32_t>(seatVersion, 1u)));

        if (hasExtMgr) {
            useExt = true;
            extManager = static_cast<ext_data_control_manager_v1 *>(
                wl_registry_bind(registry, extMgrName, &ext_data_control_manager_v1_interface,
                                 std::min<uint32_t>(extMgrVersion, 1u)));
            if (seat && extManager)
                extDevice = ext_data_control_manager_v1_get_data_device(extManager, seat);
        } else {
            useExt = false;
            wlrManager = static_cast<zwlr_data_control_manager_v1 *>(
                wl_registry_bind(registry, wlrMgrName, &zwlr_data_control_manager_v1_interface,
                                 std::min<uint32_t>(wlrMgrVersion, 2u)));
            if (seat && wlrManager)
                wlrDevice = zwlr_data_control_manager_v1_get_data_device(wlrManager, seat);
        }

        if (!seat || (useExt ? !extDevice : !wlrDevice)) {
            cleanupWayland();
            workerRunning.store(false);
            postStateUpdate(true, false, false);
            return;
        }

        if (useExt) {
            static const ext_data_control_offer_v1_listener kExtOfferListener = {
                [](void *data, ext_data_control_offer_v1 *, const char *mime) {
                    auto *offer = static_cast<OfferState *>(data);
                    if (offer->mimeTypes.size() < static_cast<qsizetype>(kMaxOfferMimeTypes) && mime)
                        offer->mimeTypes.append(QString::fromUtf8(mime));
                },
            };
            static const ext_data_control_device_v1_listener kExtDeviceListener = {
                [](void *data, ext_data_control_device_v1 *, ext_data_control_offer_v1 *id) {
                    auto *self = static_cast<State *>(data);
                    if (!id)
                        return;
                    if (self->pendingOffers.size() >= 64)
                        self->evictOldestPendingOffer();
                    auto offer = std::make_unique<OfferState>();
                    offer->proxy = id;
                    offer->isExt = true;
                    ext_data_control_offer_v1_add_listener(id, &kExtOfferListener, offer.get());
                    self->pendingOffers.emplace(id, std::move(offer));
                    self->pendingOfferOrder.push_back(id);
                },
                [](void *data, ext_data_control_device_v1 *, ext_data_control_offer_v1 *id) {
                    static_cast<State *>(data)->handleSelection(id, true);
                },
                [](void *data, ext_data_control_device_v1 *) {
                    static_cast<State *>(data)->deviceFinished = true;
                },
                [](void *data, ext_data_control_device_v1 *, ext_data_control_offer_v1 *id) {
                    static_cast<State *>(data)->handlePrimarySelection(id, true);
                },
            };
            ext_data_control_device_v1_add_listener(extDevice, &kExtDeviceListener, this);
        } else {
            static const zwlr_data_control_offer_v1_listener kWlrOfferListener = {
                [](void *data, zwlr_data_control_offer_v1 *, const char *mime) {
                    auto *offer = static_cast<OfferState *>(data);
                    if (offer->mimeTypes.size() < static_cast<qsizetype>(kMaxOfferMimeTypes) && mime)
                        offer->mimeTypes.append(QString::fromUtf8(mime));
                },
            };
            static const zwlr_data_control_device_v1_listener kWlrDeviceListener = {
                [](void *data, zwlr_data_control_device_v1 *, zwlr_data_control_offer_v1 *id) {
                    auto *self = static_cast<State *>(data);
                    if (!id)
                        return;
                    if (self->pendingOffers.size() >= 64)
                        self->evictOldestPendingOffer();
                    auto offer = std::make_unique<OfferState>();
                    offer->proxy = id;
                    offer->isExt = false;
                    zwlr_data_control_offer_v1_add_listener(id, &kWlrOfferListener, offer.get());
                    self->pendingOffers.emplace(id, std::move(offer));
                    self->pendingOfferOrder.push_back(id);
                },
                [](void *data, zwlr_data_control_device_v1 *, zwlr_data_control_offer_v1 *id) {
                    static_cast<State *>(data)->handleSelection(id, false);
                },
                [](void *data, zwlr_data_control_device_v1 *) {
                    static_cast<State *>(data)->deviceFinished = true;
                },
                [](void *data, zwlr_data_control_device_v1 *, zwlr_data_control_offer_v1 *id) {
                    static_cast<State *>(data)->handlePrimarySelection(id, false);
                },
            };
            zwlr_data_control_device_v1_add_listener(wlrDevice, &kWlrDeviceListener, this);
        }

        if (wl_display_flush(display) < 0 && errno != EAGAIN) {
            cleanupWayland();
            workerRunning.store(false);
            postStateUpdate(true, false, false);
            return;
        }

        postStateUpdate(true, true, true);

        const int displayFd = wl_display_get_fd(display);
        bool disconnected = false;

        while (!stopRequested.load() && !deviceFinished && !disconnected) {
            processPendingCommands();
            if (stopRequested.load() || deviceFinished)
                break;

            while (wl_display_prepare_read(display) != 0) {
                if (wl_display_dispatch_pending(display) < 0) {
                    disconnected = true;
                    break;
                }
            }
            if (disconnected)
                break;
            if (stopRequested.load() || deviceFinished) {
                wl_display_cancel_read(display);
                break;
            }

            bool needFlush = false;
            if (wl_display_flush(display) < 0) {
                if (errno == EAGAIN) {
                    needFlush = true;
                } else if (errno != EPIPE) {
                    wl_display_cancel_read(display);
                    disconnected = true;
                    break;
                }
            }

            std::vector<pollfd> pfds;
            pfds.reserve(2 + incomingTransfers.size() + outgoingTransfers.size());
            pfds.push_back({displayFd, static_cast<short>(POLLIN | (needFlush ? POLLOUT : 0)), 0});
            pfds.push_back({wakeupPipe[0], POLLIN, 0});

            const size_t inBase = pfds.size();
            for (const auto &in : incomingTransfers)
                pfds.push_back({in.fd, POLLIN, 0});

            const size_t outBase = pfds.size();
            for (const auto &out : outgoingTransfers)
                pfds.push_back({out.fd, POLLOUT, 0});

            int timeoutMs = -1;
            if (!incomingTransfers.empty() || !outgoingTransfers.empty()) {
                const auto now = std::chrono::steady_clock::now();
                auto earliest = now + std::chrono::hours(1);
                for (const auto &in : incomingTransfers)
                    earliest = std::min(earliest, in.deadline);
                for (const auto &out : outgoingTransfers)
                    earliest = std::min(earliest, out.deadline);
                const auto diff = std::chrono::duration_cast<std::chrono::milliseconds>(earliest - now).count();
                timeoutMs = static_cast<int>(std::clamp<qint64>(diff, 0, 10000));
            }

            const int ret = ::poll(pfds.data(), pfds.size(), timeoutMs);
            if (ret < 0) {
                wl_display_cancel_read(display);
                if (errno == EINTR)
                    continue;
                disconnected = true;
                break;
            }

            bool shouldDispatch = false;
            if (pfds[0].revents & POLLNVAL) {
                wl_display_cancel_read(display);
                disconnected = true;
                break;
            } else if (pfds[0].revents & (POLLIN | POLLERR | POLLHUP)) {
                if (wl_display_read_events(display) < 0) {
                    disconnected = true;
                    break;
                }
                shouldDispatch = true;
            } else {
                wl_display_cancel_read(display);
            }

            if (needFlush && (pfds[0].revents & POLLOUT)) {
                if (wl_display_flush(display) < 0 && errno != EAGAIN && errno != EPIPE) {
                    disconnected = true;
                    break;
                }
            }

            if (pfds[1].revents & POLLIN)
                drainWakePipe(wakeupPipe[0]);

            const auto now = std::chrono::steady_clock::now();

            for (size_t i = incomingTransfers.size(); i > 0; --i) {
                const size_t idx = i - 1;
                auto &xfer = incomingTransfers[idx];
                const short revents = pfds[inBase + idx].revents;
                bool done = false;
                bool failed = false;

                if (revents & POLLNVAL) {
                    failed = true;
                    done = true;
                } else if (revents & (POLLIN | POLLHUP | POLLERR)) {
                    char chunk[16384];
                    for (;;) {
                        const ssize_t n = ::read(xfer.fd, chunk, sizeof(chunk));
                        if (n > 0) {
                            if (xfer.data.size() + static_cast<qsizetype>(n) > xfer.maxBytes) {
                                failed = true;
                                done = true;
                                break;
                            }
                            xfer.data.append(chunk, static_cast<qsizetype>(n));
                            continue;
                        }
                        if (n == 0) {
                            done = true;
                            break;
                        }
                        if (errno == EINTR)
                            continue;
                        if (errno == EAGAIN || errno == EWOULDBLOCK)
                            break;
                        failed = true;
                        done = true;
                        break;
                    }
                }

                if (!done && now >= xfer.deadline) {
                    failed = true;
                    done = true;
                }

                if (done) {
                    if (!(revents & POLLNVAL) && xfer.fd >= 0)
                        ::close(xfer.fd);
                    if (!failed && !xfer.data.isEmpty()) {
                        postCaptured(xfer.kind, xfer.mime, xfer.ext,
                                     std::move(xfer.data), xfer.initialSelection);
                    }
                    incomingTransfers.erase(incomingTransfers.begin() + static_cast<ptrdiff_t>(idx));
                }
            }

            for (size_t i = outgoingTransfers.size(); i > 0; --i) {
                const size_t idx = i - 1;
                auto &xfer = outgoingTransfers[idx];
                const short revents = pfds[outBase + idx].revents;
                bool done = false;

                if (revents & (POLLERR | POLLHUP | POLLNVAL)) {
                    done = true;
                } else if (revents & POLLOUT) {
                    while (xfer.offset < xfer.payload->size()) {
                        const ssize_t n = ::write(
                            xfer.fd,
                            xfer.payload->constData() + xfer.offset,
                            static_cast<size_t>(xfer.payload->size() - xfer.offset));
                        if (n > 0) {
                            xfer.offset += static_cast<qsizetype>(n);
                            continue;
                        }
                        if (n < 0 && errno == EINTR)
                            continue;
                        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
                            break;
                        if (n < 0 && errno == EPIPE)
                            drainPendingSigpipe();
                        done = true;
                        break;
                    }
                    if (xfer.offset >= xfer.payload->size())
                        done = true;
                }

                if (!done && now >= xfer.deadline)
                    done = true;

                if (done) {
                    ::close(xfer.fd);
                    outgoingTransfers.erase(outgoingTransfers.begin() + static_cast<ptrdiff_t>(idx));
                }
            }

            if (shouldDispatch) {
                if (wl_display_dispatch_pending(display) < 0) {
                    disconnected = true;
                    break;
                }
            }
        }

        cleanupWayland();
        workerRunning.store(false);
        if (!stopRequested.load())
            postStateUpdate(true, false, false);
    }
};

WaylandClipboardWorker::WaylandClipboardWorker(QString selfSentinelMime, WaylandCallbacks callbacks)
    : s(std::make_unique<State>(std::move(selfSentinelMime), std::move(callbacks)))
{
}

WaylandClipboardWorker::~WaylandClipboardWorker()
{
    stop();
}

bool WaylandClipboardWorker::start(quint64 generation)
{
    if (::pipe2(s->wakeupPipe, O_CLOEXEC | O_NONBLOCK) != 0)
        return false;

    s->generation = generation;
    s->stopRequested.store(false);
    s->workerRunning.store(true);
    {
        std::lock_guard<std::mutex> lock(s->cmdMutex);
        s->pendingCommands.clear();
    }

    s->workerThread = std::thread([state = s.get()]() {
        state->runWorker();
    });
    return true;
}

void WaylandClipboardWorker::stop()
{
    s->stopRequested.store(true);
    if (s->wakeupPipe[1] >= 0)
        writeWakeByte(s->wakeupPipe[1]);
    if (s->workerThread.joinable())
        s->workerThread.join();
    s->workerRunning.store(false);
    if (s->wakeupPipe[0] >= 0) {
        ::close(s->wakeupPipe[0]);
        s->wakeupPipe[0] = -1;
    }
    if (s->wakeupPipe[1] >= 0) {
        ::close(s->wakeupPipe[1]);
        s->wakeupPipe[1] = -1;
    }
    {
        std::lock_guard<std::mutex> lock(s->cmdMutex);
        s->pendingCommands.clear();
    }
}

bool WaylandClipboardWorker::isRunning() const
{
    return s->workerRunning.load();
}

void WaylandClipboardWorker::submitSelection(SetSelectionCmd cmd)
{
    {
        std::lock_guard<std::mutex> lock(s->cmdMutex);
        s->pendingCommands.clear();
        s->pendingCommands.push_back(std::move(cmd));
    }
    writeWakeByte(s->wakeupPipe[1]);
}

#else

struct WaylandClipboardWorker::State {
};

WaylandClipboardWorker::WaylandClipboardWorker(QString, WaylandCallbacks)
{
}

WaylandClipboardWorker::~WaylandClipboardWorker() = default;

bool WaylandClipboardWorker::start(quint64)
{
    return false;
}

void WaylandClipboardWorker::stop()
{
}

bool WaylandClipboardWorker::isRunning() const
{
    return false;
}

void WaylandClipboardWorker::submitSelection(SetSelectionCmd)
{
}

#endif

} // namespace lerp::core::clipboard
