#include "AudioBridge.h"
#include "PosixHelpers.h"

#include <QByteArrayView>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QStringList>
#include <QTemporaryFile>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <sys/stat.h>
#include <unistd.h>

#ifdef LERP_HAVE_PULSE
#include <mutex>
#include <pulse/pulseaudio.h>
#endif

namespace {
QString findAudioPlayer(const QStringList &pathDirs)
{
    static constexpr const char *kPlayers[] = {
        "pw-play",
        "paplay",
        "canberra-gtk-play",
    };
    for (const char *player : kPlayers) {
        const QString name = QString::fromLatin1(player);
        if (!QStandardPaths::findExecutable(name, pathDirs).isEmpty())
            return name;
    }
    return QStringLiteral("none");
}

#ifdef LERP_HAVE_PULSE

constexpr const char *kMonoSinkName = "lerp_a11y_mono";

QString monoPrevSinkFilePath()
{
    const QString stateHome = lerp::core::posix::xdgDir("XDG_STATE_HOME", QStringLiteral(".local/state"));
    return stateHome + QStringLiteral("/lerp/a11y-audio-prev-sink");
}

bool writeMonoPrevSinkFile(const QString &filePath, const QString &sinkName)
{
    constexpr QFileDevice::Permissions kMode0600 =
        QFileDevice::ReadOwner | QFileDevice::WriteOwner;
    return lerp::core::posix::writeAtomicFile(filePath, sinkName.toUtf8() + '\n', 0700, kMode0600);
}

QString readMonoPrevSinkFile(const QString &filePath)
{
    const QString stateDir = QFileInfo(filePath).absolutePath();
    struct stat dirSt = {};
    const QByteArray nativeDir = QFile::encodeName(stateDir);
    if (::lstat(nativeDir.constData(), &dirSt) != 0
        || !S_ISDIR(dirSt.st_mode)
        || dirSt.st_uid != ::geteuid()) {
        return {};
    }

    constexpr qsizetype kMaxPrevSinkBytes = 512;
    const auto bytes = lerp::core::posix::readFileBoundedNoFollow(filePath, kMaxPrevSinkBytes, true);
    return bytes ? QString::fromUtf8(*bytes).trimmed() : QString();
}

bool hasExactSinkNameArg(QByteArrayView args, QByteArrayView expectedName)
{
    qsizetype i = 0;
    const qsizetype n = args.size();
    while (i < n) {
        while (i < n && (args[i] == ' ' || args[i] == '\t' || args[i] == '\r' || args[i] == '\n'))
            ++i;
        if (i >= n)
            break;

        QByteArray token;
        char quote = '\0';
        while (i < n) {
            const char c = args[i];
            if (quote != '\0') {
                if (c == quote) {
                    quote = '\0';
                    ++i;
                    continue;
                }
                if (quote == '"' && c == '\\' && i + 1 < n) {
                    token.append(args[i + 1]);
                    i += 2;
                    continue;
                }
                token.append(c);
                ++i;
            } else {
                if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
                    break;
                if (c == '"' || c == '\'') {
                    quote = c;
                    ++i;
                    continue;
                }
                token.append(c);
                ++i;
            }
        }

        const qsizetype eq = token.indexOf('=');
        if (eq > 0
            && QByteArrayView(token).first(eq) == "sink_name"
            && QByteArrayView(token).sliced(eq + 1) == expectedName) {
            return true;
        }
    }
    return false;
}

class PulseSession
{
public:
    PulseSession() = default;
    ~PulseSession() { close(); }

    PulseSession(const PulseSession &) = delete;
    PulseSession &operator=(const PulseSession &) = delete;

    bool connect(int timeoutMs = 500)
    {
        m_ml = pa_mainloop_new();
        if (!m_ml)
            return false;

        pa_mainloop_api *api = pa_mainloop_get_api(m_ml);
        {
            // pa_context_new() loads client.conf and probes X11 via libxcb/libXau,
            // where XauFileName() mutates an unlocked process-global static buffer.
            // Serialize context creation so concurrent QThreadPool refreshes never
            // race inside libXau.
            static std::mutex pulseContextNewMutex;
            std::lock_guard<std::mutex> lock(pulseContextNewMutex);
            m_ctx = pa_context_new(api, "lerp-system-info");
        }
        if (!m_ctx) {
            close();
            return false;
        }

        if (pa_context_connect(m_ctx, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) < 0) {
            close();
            return false;
        }

        const bool ready = waitUntil(
            [this]() {
                const pa_context_state_t st = pa_context_get_state(m_ctx);
                return st == PA_CONTEXT_READY
                    || st == PA_CONTEXT_FAILED
                    || st == PA_CONTEXT_TERMINATED;
            },
            timeoutMs);

        if (!ready || pa_context_get_state(m_ctx) != PA_CONTEXT_READY) {
            close();
            return false;
        }
        return true;
    }

    pa_context *context() const { return m_ctx; }

    bool waitOperation(pa_operation *op, int timeoutMs = 500)
    {
        if (!op)
            return false;

        const bool done = waitUntil(
            [this, op]() {
                const pa_context_state_t st = pa_context_get_state(m_ctx);
                if (st != PA_CONTEXT_READY)
                    return true;
                return pa_operation_get_state(op) != PA_OPERATION_RUNNING;
            },
            timeoutMs);

        const bool completed = done
            && pa_context_get_state(m_ctx) == PA_CONTEXT_READY
            && pa_operation_get_state(op) == PA_OPERATION_DONE;
        if (pa_operation_get_state(op) == PA_OPERATION_RUNNING)
            pa_operation_cancel(op);
        pa_operation_unref(op);
        return completed;
    }

    struct ServerDefaults
    {
        QString sink;
        QString source;
    };

    ServerDefaults serverDefaults()
    {
        ServerDefaults st;
        pa_operation *op = pa_context_get_server_info(
            m_ctx,
            [](pa_context *, const pa_server_info *info, void *userdata) {
                auto *s = static_cast<ServerDefaults *>(userdata);
                if (!info)
                    return;
                if (info->default_sink_name)
                    s->sink = QString::fromUtf8(info->default_sink_name);
                if (info->default_source_name)
                    s->source = QString::fromUtf8(info->default_source_name);
            },
            &st);
        waitOperation(op);
        return st;
    }

    QString defaultSinkName()
    {
        return serverDefaults().sink;
    }

    struct SinkSnapshot
    {
        bool valid = false;
        QString name;
        QString description;
        int mute = 0;
        pa_cvolume volume{};
        pa_channel_map channelMap{};
    };

    static double averageVolume(const pa_cvolume &vol)
    {
        if (!pa_cvolume_valid(&vol) || vol.channels == 0)
            return 0.0;
        const double avg = static_cast<double>(pa_cvolume_avg(&vol))
            / static_cast<double>(PA_VOLUME_NORM);
        return std::isfinite(avg) ? std::clamp(avg, 0.0, 1.5) : 0.0;
    }

    static double channelVolume(const pa_cvolume &vol, const pa_channel_map &cmap,
                                bool wantRight, double fallback)
    {
        if (!pa_cvolume_valid(&vol) || vol.channels == 0)
            return fallback;
        double sum = 0.0;
        int count = 0;
        for (uint8_t i = 0; i < vol.channels && i < cmap.channels; ++i) {
            const pa_channel_position_t pos = cmap.map[i];
            const bool isLeft = pos == PA_CHANNEL_POSITION_FRONT_LEFT
                || pos == PA_CHANNEL_POSITION_REAR_LEFT
                || pos == PA_CHANNEL_POSITION_SIDE_LEFT
                || pos == PA_CHANNEL_POSITION_FRONT_LEFT_OF_CENTER
                || pos == PA_CHANNEL_POSITION_TOP_FRONT_LEFT
                || pos == PA_CHANNEL_POSITION_TOP_REAR_LEFT;
            const bool isRight = pos == PA_CHANNEL_POSITION_FRONT_RIGHT
                || pos == PA_CHANNEL_POSITION_REAR_RIGHT
                || pos == PA_CHANNEL_POSITION_SIDE_RIGHT
                || pos == PA_CHANNEL_POSITION_FRONT_RIGHT_OF_CENTER
                || pos == PA_CHANNEL_POSITION_TOP_FRONT_RIGHT
                || pos == PA_CHANNEL_POSITION_TOP_REAR_RIGHT;
            if ((wantRight && isRight) || (!wantRight && isLeft)) {
                sum += static_cast<double>(vol.values[i]) / static_cast<double>(PA_VOLUME_NORM);
                ++count;
            }
        }
        if (count == 0) {
            if (vol.channels >= 2) {
                const pa_volume_t v = wantRight ? vol.values[1] : vol.values[0];
                const double frac = static_cast<double>(v) / static_cast<double>(PA_VOLUME_NORM);
                return std::isfinite(frac) ? std::clamp(frac, 0.0, 1.5) : fallback;
            }
            return fallback;
        }
        const double avg = sum / static_cast<double>(count);
        return std::isfinite(avg) ? std::clamp(avg, 0.0, 1.5) : fallback;
    }

    static QString nodeIcon(pa_proplist *props, bool isSource)
    {
        if (props) {
            if (const char *icon = pa_proplist_gets(props, "device.icon_name")) {
                if (icon[0] != '\0')
                    return QString::fromUtf8(icon);
            }
        }
        return isSource ? QStringLiteral("audio-input-microphone")
                        : QStringLiteral("audio-speakers");
    }

    SinkSnapshot getSink(const QString &sinkName)
    {
        SinkSnapshot snap;
        if (sinkName.isEmpty())
            return snap;

        const QByteArray utf8 = sinkName.toUtf8();
        pa_operation *op = pa_context_get_sink_info_by_name(
            m_ctx,
            utf8.constData(),
            [](pa_context *, const pa_sink_info *info, int eol, void *userdata) {
                if (eol != 0 || !info)
                    return;
                auto *s = static_cast<SinkSnapshot *>(userdata);
                s->valid = true;
                s->name = info->name ? QString::fromUtf8(info->name) : QString();
                s->description = info->description ? QString::fromUtf8(info->description) : s->name;
                s->mute = info->mute;
                s->volume = info->volume;
                s->channelMap = info->channel_map;
            },
            &snap);
        waitOperation(op);
        return snap;
    }

    QVector<lerp::core::AudioNodeInfo> listSinks(const QString &defaultSinkName)
    {
        struct Ctx {
            QString defName;
            QVector<lerp::core::AudioNodeInfo> out;
        } ctx{defaultSinkName, {}};

        pa_operation *op = pa_context_get_sink_info_list(
            m_ctx,
            [](pa_context *, const pa_sink_info *info, int eol, void *userdata) {
                if (eol != 0 || !info || !info->name)
                    return;
                auto *c = static_cast<Ctx *>(userdata);
                lerp::core::AudioNodeInfo node;
                node.name = QString::fromUtf8(info->name);
                node.description = info->description ? QString::fromUtf8(info->description) : node.name;
                node.displayName = node.description;
                node.icon = nodeIcon(info->proplist, false);
                node.isDefault = !c->defName.isEmpty() && node.name == c->defName;
                node.muted = info->mute != 0;
                node.volume = averageVolume(info->volume);
                node.isSource = false;
                c->out.append(std::move(node));
            },
            &ctx);
        waitOperation(op);
        return ctx.out;
    }

    QVector<lerp::core::AudioNodeInfo> listSources(const QString &defaultSourceName)
    {
        struct Ctx {
            QString defName;
            QVector<lerp::core::AudioNodeInfo> out;
        } ctx{defaultSourceName, {}};

        pa_operation *op = pa_context_get_source_info_list(
            m_ctx,
            [](pa_context *, const pa_source_info *info, int eol, void *userdata) {
                if (eol != 0 || !info || !info->name)
                    return;
                if (info->monitor_of_sink != PA_INVALID_INDEX)
                    return;
                auto *c = static_cast<Ctx *>(userdata);
                lerp::core::AudioNodeInfo node;
                node.name = QString::fromUtf8(info->name);
                node.description = info->description ? QString::fromUtf8(info->description) : node.name;
                node.displayName = node.description;
                node.icon = nodeIcon(info->proplist, true);
                node.isDefault = !c->defName.isEmpty() && node.name == c->defName;
                node.muted = info->mute != 0;
                node.volume = averageVolume(info->volume);
                node.isSource = true;
                c->out.append(std::move(node));
            },
            &ctx);
        waitOperation(op);
        return ctx.out;
    }

    QStringList listSinkNames()
    {
        QStringList names;
        pa_operation *op = pa_context_get_sink_info_list(
            m_ctx,
            [](pa_context *, const pa_sink_info *info, int eol, void *userdata) {
                if (eol != 0 || !info || !info->name)
                    return;
                auto *list = static_cast<QStringList *>(userdata);
                list->append(QString::fromUtf8(info->name));
            },
            &names);
        waitOperation(op);
        return names;
    }

    QList<uint32_t> findMonoModuleIndices()
    {
        QList<uint32_t> indices;
        pa_operation *op = pa_context_get_module_info_list(
            m_ctx,
            [](pa_context *, const pa_module_info *info, int eol, void *userdata) {
                if (eol != 0 || !info || !info->name)
                    return;
                if (QByteArrayView(info->name) != "module-remap-sink")
                    return;
                if (!info->argument)
                    return;
                if (hasExactSinkNameArg(QByteArrayView(info->argument), kMonoSinkName)) {
                    auto *list = static_cast<QList<uint32_t> *>(userdata);
                    list->append(info->index);
                }
            },
            &indices);
        waitOperation(op);
        return indices;
    }

    bool setDefaultSink(const QString &sinkName)
    {
        if (sinkName.isEmpty())
            return false;
        int ok = 0;
        const QByteArray utf8 = sinkName.toUtf8();
        pa_operation *op = pa_context_set_default_sink(
            m_ctx,
            utf8.constData(),
            [](pa_context *, int success, void *userdata) {
                *static_cast<int *>(userdata) = success;
            },
            &ok);
        return waitOperation(op) && ok != 0;
    }

    bool setDefaultSource(const QString &sourceName)
    {
        if (sourceName.isEmpty())
            return false;
        int ok = 0;
        const QByteArray utf8 = sourceName.toUtf8();
        pa_operation *op = pa_context_set_default_source(
            m_ctx,
            utf8.constData(),
            [](pa_context *, int success, void *userdata) {
                *static_cast<int *>(userdata) = success;
            },
            &ok);
        return waitOperation(op) && ok != 0;
    }

    QString findSinkNameByObjectId(const QString &objectId)
    {
        struct Lookup {
            QByteArray wantId;
            QString foundName;
            QString fallbackIndexName;
        } st{objectId.toUtf8(), {}, {}};

        pa_operation *op = pa_context_get_sink_info_list(
            m_ctx,
            [](pa_context *, const pa_sink_info *info, int eol, void *userdata) {
                if (eol != 0 || !info || !info->name)
                    return;
                auto *s = static_cast<Lookup *>(userdata);
                if (!s->foundName.isEmpty())
                    return;
                const char *objId = info->proplist
                    ? pa_proplist_gets(info->proplist, "object.id")
                    : nullptr;
                if (objId && s->wantId == objId) {
                    s->foundName = QString::fromUtf8(info->name);
                    return;
                }
                if (!objId && s->fallbackIndexName.isEmpty()
                    && QString::number(info->index).toUtf8() == s->wantId) {
                    s->fallbackIndexName = QString::fromUtf8(info->name);
                }
            },
            &st);
        waitOperation(op);
        return !st.foundName.isEmpty() ? st.foundName : st.fallbackIndexName;
    }

    QString findSourceNameByObjectId(const QString &objectId)
    {
        struct Lookup {
            QByteArray wantId;
            QString foundName;
            QString fallbackIndexName;
        } st{objectId.toUtf8(), {}, {}};

        pa_operation *op = pa_context_get_source_info_list(
            m_ctx,
            [](pa_context *, const pa_source_info *info, int eol, void *userdata) {
                if (eol != 0 || !info || !info->name)
                    return;
                auto *s = static_cast<Lookup *>(userdata);
                if (!s->foundName.isEmpty())
                    return;
                const char *objId = info->proplist
                    ? pa_proplist_gets(info->proplist, "object.id")
                    : nullptr;
                if (objId && s->wantId == objId) {
                    s->foundName = QString::fromUtf8(info->name);
                    return;
                }
                if (!objId && s->fallbackIndexName.isEmpty()
                    && QString::number(info->index).toUtf8() == s->wantId) {
                    s->fallbackIndexName = QString::fromUtf8(info->name);
                }
            },
            &st);
        waitOperation(op);
        return !st.foundName.isEmpty() ? st.foundName : st.fallbackIndexName;
    }

    bool setSinkVolume(const QString &sinkName, const pa_cvolume &volume)
    {
        if (sinkName.isEmpty())
            return false;
        int ok = 0;
        const QByteArray utf8 = sinkName.toUtf8();
        pa_operation *op = pa_context_set_sink_volume_by_name(
            m_ctx,
            utf8.constData(),
            &volume,
            [](pa_context *, int success, void *userdata) {
                *static_cast<int *>(userdata) = success;
            },
            &ok);
        return waitOperation(op) && ok != 0;
    }

    uint32_t loadModule(const QString &moduleName, const QString &args)
    {
        uint32_t idx = PA_INVALID_INDEX;
        const QByteArray nameUtf8 = moduleName.toUtf8();
        const QByteArray argsUtf8 = args.toUtf8();
        pa_operation *op = pa_context_load_module(
            m_ctx,
            nameUtf8.constData(),
            argsUtf8.constData(),
            [](pa_context *, uint32_t index, void *userdata) {
                *static_cast<uint32_t *>(userdata) = index;
            },
            &idx);
        return waitOperation(op, 1000) ? idx : PA_INVALID_INDEX;
    }

    bool unloadModule(uint32_t index)
    {
        int ok = 0;
        pa_operation *op = pa_context_unload_module(
            m_ctx,
            index,
            [](pa_context *, int success, void *userdata) {
                *static_cast<int *>(userdata) = success;
            },
            &ok);
        return waitOperation(op) && ok != 0;
    }

    static QString streamIcon(pa_proplist *props, bool isInput)
    {
        if (props) {
            if (const char *icon = pa_proplist_gets(props, PA_PROP_APPLICATION_ICON_NAME)) {
                if (icon[0] != '\0')
                    return QString::fromUtf8(icon);
            }
            if (const char *icon = pa_proplist_gets(props, PA_PROP_MEDIA_ICON_NAME)) {
                if (icon[0] != '\0')
                    return QString::fromUtf8(icon);
            }
        }
        return isInput ? QStringLiteral("audio-input-microphone")
                       : QStringLiteral("audio-volume-high");
    }

    static QString streamAppName(pa_proplist *props, const QString &fallback)
    {
        if (props) {
            if (const char *app = pa_proplist_gets(props, PA_PROP_APPLICATION_NAME)) {
                if (app[0] != '\0')
                    return QString::fromUtf8(app);
            }
            if (const char *bin = pa_proplist_gets(props, PA_PROP_APPLICATION_PROCESS_BINARY)) {
                if (bin[0] != '\0')
                    return QString::fromUtf8(bin);
            }
        }
        return fallback;
    }

    static bool shouldSkipStream(pa_proplist *props, const char *name, int hasVolume)
    {
        if (!hasVolume)
            return true;
        if (name && QByteArrayView(name) == "Peak detect")
            return true;
        if (props) {
            if (const char *role = pa_proplist_gets(props, PA_PROP_MEDIA_ROLE)) {
                if (QByteArrayView(role) == "event")
                    return true;
            }
            if (const char *appId = pa_proplist_gets(props, PA_PROP_APPLICATION_ID)) {
                if (QByteArrayView(appId) == "org.PulseAudio.pavucontrol")
                    return true;
            }
        }
        return false;
    }

    template <typename InfoT>
    static void appendStream(const InfoT *info, bool isInput,
                             QVector<lerp::core::AudioStreamInfo> *list)
    {
        if (shouldSkipStream(info->proplist, info->name, info->has_volume))
            return;
        lerp::core::AudioStreamInfo s;
        s.index = info->index;
        s.name = info->name ? QString::fromUtf8(info->name) : QString();
        if (s.name.isEmpty() && info->proplist) {
            if (const char *mn = pa_proplist_gets(info->proplist, PA_PROP_MEDIA_NAME))
                s.name = QString::fromUtf8(mn);
        }
        s.appName = streamAppName(info->proplist, s.name);
        s.iconName = streamIcon(info->proplist, isInput);
        s.volume = averageVolume(info->volume);
        s.muted = info->mute != 0;
        s.isInput = isInput;
        list->append(std::move(s));
    }

    QVector<lerp::core::AudioStreamInfo> listAppStreams()
    {
        QVector<lerp::core::AudioStreamInfo> out;

        pa_operation *opIn = pa_context_get_sink_input_info_list(
            m_ctx,
            [](pa_context *, const pa_sink_input_info *info, int eol, void *userdata) {
                if (eol != 0 || !info)
                    return;
                appendStream(info, false, static_cast<QVector<lerp::core::AudioStreamInfo> *>(userdata));
            },
            &out);
        waitOperation(opIn);

        pa_operation *opOut = pa_context_get_source_output_info_list(
            m_ctx,
            [](pa_context *, const pa_source_output_info *info, int eol, void *userdata) {
                if (eol != 0 || !info)
                    return;
                appendStream(info, true, static_cast<QVector<lerp::core::AudioStreamInfo> *>(userdata));
            },
            &out);
        waitOperation(opOut);

        return out;
    }

    struct StreamVolumeLookup
    {
        bool found = false;
        pa_cvolume volume{};
        uint8_t channels = 0;
    };

    template <typename InfoT>
    static void collectStreamVolume(pa_context *, const InfoT *info, int eol, void *userdata)
    {
        if (eol != 0 || !info)
            return;
        auto *s = static_cast<StreamVolumeLookup *>(userdata);
        s->found = true;
        s->volume = info->volume;
        s->channels = info->volume.channels > 0
            ? info->volume.channels
            : info->channel_map.channels;
    }

    bool setStreamVolume(uint32_t index, bool isInput, pa_volume_t paVol)
    {
        StreamVolumeLookup st;
        pa_operation *getOp = isInput
            ? pa_context_get_source_output_info(m_ctx, index, &collectStreamVolume<pa_source_output_info>, &st)
            : pa_context_get_sink_input_info(m_ctx, index, &collectStreamVolume<pa_sink_input_info>, &st);
        if (!waitOperation(getOp) || !st.found || !pa_channels_valid(st.channels))
            return false;

        pa_cvolume nextVol = st.volume;
        pa_cvolume_set(&nextVol, st.channels, paVol);

        int ok = 0;
        auto onSuccess = [](pa_context *, int success, void *userdata) {
            *static_cast<int *>(userdata) = success;
        };
        pa_operation *setOp = isInput
            ? pa_context_set_source_output_volume(m_ctx, index, &nextVol, onSuccess, &ok)
            : pa_context_set_sink_input_volume(m_ctx, index, &nextVol, onSuccess, &ok);
        return waitOperation(setOp) && ok != 0;
    }

    bool setStreamMuted(uint32_t index, bool isInput, bool muted)
    {
        int ok = 0;
        auto onSuccess = [](pa_context *, int success, void *userdata) {
            *static_cast<int *>(userdata) = success;
        };
        pa_operation *op = isInput
            ? pa_context_set_source_output_mute(m_ctx, index, muted ? 1 : 0, onSuccess, &ok)
            : pa_context_set_sink_input_mute(m_ctx, index, muted ? 1 : 0, onSuccess, &ok);
        return waitOperation(op) && ok != 0;
    }

private:
    bool waitUntil(const std::function<bool()> &done, int timeoutMs)
    {
        QElapsedTimer timer;
        timer.start();
        while (!done()) {
            const qint64 elapsed = timer.elapsed();
            if (elapsed >= timeoutMs)
                return false;
            const int remainingUs = static_cast<int>((timeoutMs - elapsed) * 1000);
            const int stepUs = std::min(remainingUs, 50000);
            if (pa_mainloop_prepare(m_ml, stepUs) < 0)
                return false;
            if (pa_mainloop_poll(m_ml) < 0)
                return false;
            if (pa_mainloop_dispatch(m_ml) < 0)
                return false;
        }
        return true;
    }

    void close()
    {
        if (m_ctx) {
            pa_context_disconnect(m_ctx);
            pa_context_unref(m_ctx);
            m_ctx = nullptr;
        }
        if (m_ml) {
            pa_mainloop_free(m_ml);
            m_ml = nullptr;
        }
    }

    pa_mainloop *m_ml = nullptr;
    pa_context *m_ctx = nullptr;
};

bool isAllAsciiDigits(const QString &s)
{
    if (s.isEmpty())
        return false;
    for (const QChar ch : s) {
        const char16_t u = ch.unicode();
        if (u < '0' || u > '9')
            return false;
    }
    return true;
}

#endif // LERP_HAVE_PULSE

struct SoundContext
{
    QString dataHome;
    QStringList pathDirs;
};

SoundContext captureSoundContext()
{
    return {
        lerp::core::posix::xdgDir("XDG_DATA_HOME", QStringLiteral(".local/share")),
        qEnvironmentVariable("PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts),
    };
}

lerp::core::AudioStateInfo buildSoundState(const SoundContext &ctx)
{
    lerp::core::AudioStateInfo out;
    out.player = findAudioPlayer(ctx.pathDirs);

#ifdef LERP_HAVE_PULSE
    PulseSession pa;
    if (pa.connect()) {
        out.available = true;
        const PulseSession::ServerDefaults defaults = pa.serverDefaults();
        const PulseSession::SinkSnapshot snap = pa.getSink(defaults.sink);
        if (snap.valid) {
            out.sinkName = snap.name;
            out.sinkDescription = snap.description;
            out.muted = snap.mute != 0;
            out.volume = PulseSession::averageVolume(snap.volume);
            out.leftVolume = PulseSession::channelVolume(snap.volume, snap.channelMap, false, out.volume);
            out.rightVolume = PulseSession::channelVolume(snap.volume, snap.channelMap, true, out.volume);
            if (pa_cvolume_valid(&snap.volume)
                && pa_channel_map_valid(&snap.channelMap)
                && pa_cvolume_compatible_with_channel_map(&snap.volume, &snap.channelMap)
                && pa_channel_map_can_balance(&snap.channelMap)) {
                const float b = pa_cvolume_get_balance(&snap.volume, &snap.channelMap);
                if (std::isfinite(b))
                    out.balance = std::clamp(static_cast<double>(b), -1.0, 1.0);
            }
        }
        out.outputs = pa.listSinks(defaults.sink);
        out.inputs = pa.listSources(defaults.source);
        out.sourceName = defaults.source;
        for (const lerp::core::AudioNodeInfo &node : std::as_const(out.inputs)) {
            if (node.isDefault || (!defaults.source.isEmpty() && node.name == defaults.source)) {
                out.sourceName = node.name;
                out.sourceDescription = node.description;
                out.sourceVolume = node.volume;
                out.sourceMuted = node.muted;
                break;
            }
        }
    }
#endif

    const QStringList soundDirs = {
        ctx.dataHome + QStringLiteral("/sounds/lerp"),
        QStringLiteral("/usr/share/sounds/freedesktop/stereo"),
    };
    out.sounds = lerp::core::AudioAlertSoundInfo::fromVariantList(AudioBridge::scanAlertSounds(soundDirs));

    return out;
}

QVariantMap buildAudioA11yStatus()
{
    QVariantMap out;
    bool audioOk = false;
    bool monoActive = false;
    QString defaultSink;

#ifdef LERP_HAVE_PULSE
    PulseSession pa;
    if (pa.connect()) {
        audioOk = true;
        defaultSink = pa.defaultSinkName();
        const QList<uint32_t> mods = pa.findMonoModuleIndices();
        monoActive = (defaultSink == QLatin1String(kMonoSinkName)) || !mods.isEmpty();
    }
#endif

    out.insert(QStringLiteral("audio"), audioOk ? QStringLiteral("1") : QStringLiteral("0"));
    out.insert(QStringLiteral("audioAvailable"), audioOk);
    out.insert(QStringLiteral("mono"), monoActive ? QStringLiteral("1") : QStringLiteral("0"));
    out.insert(QStringLiteral("monoActive"), monoActive);
    out.insert(QStringLiteral("default_sink"), defaultSink);
    return out;
}

QVector<lerp::core::AudioStreamInfo> buildAppStreams()
{
#ifdef LERP_HAVE_PULSE
    PulseSession pa;
    if (pa.connect())
        return pa.listAppStreams();
#endif
    return {};
}

QByteArray synthesizeTestWav(const QString &normChannel)
{
    constexpr quint32 kSampleRate = 44100;
    constexpr quint16 kChannels = 2;
    constexpr quint16 kBitsPerSample = 16;
    constexpr quint16 kBlockAlign = kChannels * (kBitsPerSample / 8);
    constexpr quint32 kByteRate = kSampleRate * kBlockAlign;
    constexpr quint32 kFrameCount = (kSampleRate * 180U) / 1000U; // 180 ms
    constexpr quint32 kDataBytes = kFrameCount * kBlockAlign;
    constexpr quint32 kRiffSize = 36U + kDataBytes;

    const double leftGain = (normChannel == QLatin1String("right")) ? 0.0 : 1.0;
    const double rightGain = (normChannel == QLatin1String("left")) ? 0.0 : 1.0;
    constexpr double kFreqHz = 440.0;
    constexpr double kAmplitude = 0.30 * 32767.0;
    constexpr quint32 kFadeInFrames = (kSampleRate * 15U) / 1000U;
    constexpr quint32 kFadeOutFrames = (kSampleRate * 30U) / 1000U;

    QByteArray wav;
    wav.reserve(static_cast<qsizetype>(44U + kDataBytes));

    auto appendU16 = [&wav](quint16 v) {
        char buf[2];
        qToLittleEndian(v, buf);
        wav.append(buf, 2);
    };
    auto appendU32 = [&wav](quint32 v) {
        char buf[4];
        qToLittleEndian(v, buf);
        wav.append(buf, 4);
    };
    auto appendS16 = [&wav](qint16 v) {
        char buf[2];
        qToLittleEndian(v, buf);
        wav.append(buf, 2);
    };

    wav.append("RIFF", 4);
    appendU32(kRiffSize);
    wav.append("WAVE", 4);
    wav.append("fmt ", 4);
    appendU32(16U);
    appendU16(1U); // PCM
    appendU16(kChannels);
    appendU32(kSampleRate);
    appendU32(kByteRate);
    appendU16(kBlockAlign);
    appendU16(kBitsPerSample);
    wav.append("data", 4);
    appendU32(kDataBytes);

    for (quint32 i = 0; i < kFrameCount; ++i) {
        double env = 1.0;
        if (i < kFadeInFrames) {
            env = static_cast<double>(i) / static_cast<double>(kFadeInFrames);
        } else if (i + kFadeOutFrames > kFrameCount) {
            env = static_cast<double>(kFrameCount - i) / static_cast<double>(kFadeOutFrames);
        }
        const double t = static_cast<double>(i) / static_cast<double>(kSampleRate);
        const double sample = std::sin(2.0 * std::numbers::pi * kFreqHz * t) * kAmplitude * env;
        const auto lSample = static_cast<qint16>(std::clamp(std::llround(sample * leftGain), -32768LL, 32767LL));
        const auto rSample = static_cast<qint16>(std::clamp(std::llround(sample * rightGain), -32768LL, 32767LL));
        appendS16(lSample);
        appendS16(rSample);
    }
    return wav;
}

QString findFreedesktopSound(const QStringList &baseNames)
{
    static const QString kDir = QStringLiteral("/usr/share/sounds/freedesktop/stereo/");
    static const QStringList kExts = {
        QStringLiteral(".oga"),
        QStringLiteral(".ogg"),
        QStringLiteral(".wav"),
    };
    for (const QString &base : baseNames) {
        for (const QString &ext : kExts) {
            const QString candidate = kDir + base + ext;
            if (QFileInfo::exists(candidate))
                return candidate;
        }
    }
    return {};
}

bool runAudioPlayer(const QString &program, const QStringList &args)
{
    QProcess proc;
    proc.setStandardInputFile(QProcess::nullDevice());
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start(program, args);
    if (!proc.waitForStarted(1500))
        return false;
    if (!proc.waitForFinished(4000)) {
        proc.kill();
        proc.waitForFinished(500);
        return false;
    }
    return proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0;
}

bool isAllowedAlertSoundExt(const QFileInfo &fi)
{
    const QString ext = fi.suffix().toLower();
    return ext == QLatin1String("oga")
        || ext == QLatin1String("ogg")
        || ext == QLatin1String("wav")
        || ext == QLatin1String("flac");
}

void playTestSoundSync(const QString &target, const QStringList &pathDirs)
{
    QString playerBin = QStandardPaths::findExecutable(QStringLiteral("pw-play"), pathDirs);
    const bool isPwPlay = !playerBin.isEmpty();
    if (!isPwPlay)
        playerBin = QStandardPaths::findExecutable(QStringLiteral("paplay"), pathDirs);
    if (playerBin.isEmpty())
        return;

    if (target.startsWith(QLatin1Char('/'))) {
        const QFileInfo fi(target);
        if (!fi.exists() || !fi.isFile() || !isAllowedAlertSoundExt(fi))
            return;
        const QString canon = fi.canonicalFilePath();
        if (canon.isEmpty())
            return;
        const QFileInfo canonFi(canon);
        if (!canonFi.exists() || !canonFi.isFile() || !isAllowedAlertSoundExt(canonFi))
            return;
        runAudioPlayer(playerBin, {QStringLiteral("--"), canon});
        return;
    }

    const QString normChannel = target.toLower();
    QStringList themeCandidates;
    if (normChannel == QLatin1String("left")) {
        themeCandidates = {QStringLiteral("audio-channel-front-left")};
    } else if (normChannel == QLatin1String("right")) {
        themeCandidates = {QStringLiteral("audio-channel-front-right")};
    } else {
        themeCandidates = {QStringLiteral("audio-volume-change"), QStringLiteral("bell")};
    }

    const QString themePath = findFreedesktopSound(themeCandidates);
    if (!themePath.isEmpty()) {
        QStringList args;
        if (normChannel == QLatin1String("left")) {
            args << (isPwPlay ? QStringLiteral("--channel-map=FL")
                              : QStringLiteral("--channel-map=front-left"));
        } else if (normChannel == QLatin1String("right")) {
            args << (isPwPlay ? QStringLiteral("--channel-map=FR")
                              : QStringLiteral("--channel-map=front-right"));
        }
        args << QStringLiteral("--") << themePath;
        if (runAudioPlayer(playerBin, args))
            return;
    }

    // Fallback: synthesize a gentle 180ms 440Hz stereo WAV so L/R/both test always works.
    QTemporaryFile wavFile(QDir::tempPath() + QStringLiteral("/lerp-test-sound-XXXXXX.wav"));
    wavFile.setAutoRemove(true);
    if (!wavFile.open())
        return;
    const QByteArray wavBytes = synthesizeTestWav(normChannel);
    if (wavFile.write(wavBytes) != wavBytes.size())
        return;
    wavFile.flush();
    const QString wavPath = wavFile.fileName();
    wavFile.close();

    runAudioPlayer(playerBin, {QStringLiteral("--"), wavPath});
}


} // namespace

QString AudioBridge::formatSoundLabel(const QString &fileName)
{
    QString base = fileName;
    const qsizetype dot = base.lastIndexOf(QLatin1Char('.'));
    if (dot > 0)
        base.truncate(dot);

    for (QChar &ch : base) {
        if (ch == QLatin1Char('_') || ch == QLatin1Char('-'))
            ch = QLatin1Char(' ');
    }

    const QStringList words = base.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QStringList titled;
    titled.reserve(words.size());
    for (const QString &w : words) {
        if (w.isEmpty())
            continue;
        titled.append(w.at(0).toUpper() + w.mid(1));
    }
    return titled.join(QLatin1Char(' '));
}

QVariantList AudioBridge::scanAlertSounds(const QStringList &directories)
{
    static const QStringList kExcludedPrefixes = {
        QStringLiteral("audio-channel-"),
        QStringLiteral("audio-test-"),
        QStringLiteral("service-"),
        QStringLiteral("network-"),
        QStringLiteral("power-"),
        QStringLiteral("suspend-"),
        QStringLiteral("screen-"),
        QStringLiteral("window-"),
        QStringLiteral("phone-"),
        QStringLiteral("trash-"),
    };
    static const QStringList kFilters = {
        QStringLiteral("*.wav"),
        QStringLiteral("*.oga"),
        QStringLiteral("*.ogg"),
    };

    QVariantList sounds;
    QSet<QString> seenLabels;

    for (const QString &dirPath : directories) {
        QDir dir(dirPath);
        if (!dir.exists())
            continue;

        for (const QString &pattern : kFilters) {
            const QFileInfoList files =
                dir.entryInfoList(QStringList{pattern}, QDir::Files, QDir::Name);
            for (const QFileInfo &fi : files) {
                const QString base = fi.fileName();
                bool skip = false;
                for (const QString &prefix : kExcludedPrefixes) {
                    if (base.startsWith(prefix)) {
                        skip = true;
                        break;
                    }
                }
                if (skip)
                    continue;

                const QString label = formatSoundLabel(base);
                if (label.isEmpty() || seenLabels.contains(label))
                    continue;
                seenLabels.insert(label);

                QVariantMap item;
                item.insert(QStringLiteral("label"), label);
                item.insert(QStringLiteral("path"), fi.filePath());
                sounds.append(item);
            }
        }
    }

    return sounds;
}

bool AudioBridge::isValidPulseSinkName(const QString &name)
{
    if (name.isEmpty() || name.size() > 256)
        return false;
    static const QRegularExpression kSinkNameRe(QStringLiteral("^[A-Za-z0-9._:@/+~-]+$"));
    return kSinkNameRe.match(name).hasMatch();
}


lerp::core::AudioStateInfo AudioBridge::soundState() const
{
    return buildSoundState(captureSoundContext());
}

void AudioBridge::refreshSoundInfo()
{
    const SoundContext ctx = captureSoundContext();
    m_async.run(
        QStringLiteral("soundInfo"),
        [ctx]() { return buildSoundState(ctx); },
        [this](lerp::core::AudioStateInfo state) {
            emit soundStateReady(state);
        });
}

bool AudioBridge::setSinkBalance(double balance)
{
    if (!std::isfinite(balance))
        return false;
    const double clamped = std::clamp(balance, -1.0, 1.0);

#ifdef LERP_HAVE_PULSE
    PulseSession pa;
    if (!pa.connect())
        return false;
    const QString defSink = pa.defaultSinkName();
    const PulseSession::SinkSnapshot snap = pa.getSink(defSink);
    if (!snap.valid
        || !pa_cvolume_valid(&snap.volume)
        || !pa_channel_map_valid(&snap.channelMap)
        || !pa_cvolume_compatible_with_channel_map(&snap.volume, &snap.channelMap)
        || !pa_channel_map_can_balance(&snap.channelMap)) {
        return false;
    }

    pa_cvolume vol = snap.volume;
    if (!pa_cvolume_set_balance(&vol, &snap.channelMap, static_cast<float>(clamped)))
        return false;
    return pa.setSinkVolume(snap.name, vol);
#else
    Q_UNUSED(clamped);
    return false;
#endif
}

bool AudioBridge::setChannelVolumes(double left, double right)
{
    if (!std::isfinite(left) || !std::isfinite(right))
        return false;
    const double clampedLeft = std::clamp(left, 0.0, 1.5);
    const double clampedRight = std::clamp(right, 0.0, 1.5);

#ifdef LERP_HAVE_PULSE
    PulseSession pa;
    if (!pa.connect())
        return false;
    const QString defSink = pa.defaultSinkName();
    const PulseSession::SinkSnapshot snap = pa.getSink(defSink);
    if (!snap.valid || snap.volume.channels == 0)
        return false;

    const auto leftVol = static_cast<pa_volume_t>(
        std::llround(clampedLeft * static_cast<double>(PA_VOLUME_NORM)));
    const auto rightVol = static_cast<pa_volume_t>(
        std::llround(clampedRight * static_cast<double>(PA_VOLUME_NORM)));

    pa_cvolume vol = snap.volume;
    bool mappedAny = false;
    for (uint8_t i = 0; i < vol.channels && i < snap.channelMap.channels; ++i) {
        switch (snap.channelMap.map[i]) {
        case PA_CHANNEL_POSITION_FRONT_LEFT:
        case PA_CHANNEL_POSITION_REAR_LEFT:
        case PA_CHANNEL_POSITION_SIDE_LEFT:
        case PA_CHANNEL_POSITION_FRONT_LEFT_OF_CENTER:
        case PA_CHANNEL_POSITION_TOP_FRONT_LEFT:
        case PA_CHANNEL_POSITION_TOP_REAR_LEFT:
            vol.values[i] = leftVol;
            mappedAny = true;
            break;
        case PA_CHANNEL_POSITION_FRONT_RIGHT:
        case PA_CHANNEL_POSITION_REAR_RIGHT:
        case PA_CHANNEL_POSITION_SIDE_RIGHT:
        case PA_CHANNEL_POSITION_FRONT_RIGHT_OF_CENTER:
        case PA_CHANNEL_POSITION_TOP_FRONT_RIGHT:
        case PA_CHANNEL_POSITION_TOP_REAR_RIGHT:
            vol.values[i] = rightVol;
            mappedAny = true;
            break;
        default:
            break;
        }
    }

    if (!mappedAny) {
        if (vol.channels >= 2) {
            vol.values[0] = leftVol;
            vol.values[1] = rightVol;
        } else {
            vol.values[0] = std::max(leftVol, rightVol);
        }
    }

    return pa.setSinkVolume(snap.name, vol);
#else
    Q_UNUSED(clampedLeft);
    Q_UNUSED(clampedRight);
    return false;
#endif
}

QVariantMap AudioBridge::audioA11yStatus() const
{
    return buildAudioA11yStatus();
}

void AudioBridge::refreshAudioA11yStatus()
{
    m_async.run(
        QStringLiteral("audioA11y"),
        []() { return buildAudioA11yStatus(); },
        [this](QVariantMap status) { emit audioA11yStatusReady(status); });
}

bool AudioBridge::setMonoAudio(bool enabled)
{
#ifdef LERP_HAVE_PULSE
    PulseSession pa;
    if (!pa.connect())
        return false;

    const QString monoSink = QString::fromLatin1(kMonoSinkName);
    const QString prevFile = monoPrevSinkFilePath();

    if (enabled) {
        if (!pa.findMonoModuleIndices().isEmpty())
            return pa.setDefaultSink(monoSink);

        QString master = pa.defaultSinkName();
        if (master.isEmpty() || master == monoSink || !isValidPulseSinkName(master)) {
            master.clear();
            const QStringList sinks = pa.listSinkNames();
            for (const QString &sink : sinks) {
                if (sink != monoSink && isValidPulseSinkName(sink)) {
                    master = sink;
                    break;
                }
            }
        }
        if (master.isEmpty() || !isValidPulseSinkName(master))
            return false;

        writeMonoPrevSinkFile(prevFile, master);

        const QString args = QStringLiteral(
            "sink_name=%1 master=%2 channels=2 channel_map=mono,mono "
            "sink_properties=device.description=Mono_Audio")
                                 .arg(monoSink, master);
        const uint32_t modIdx = pa.loadModule(QStringLiteral("module-remap-sink"), args);
        if (modIdx == PA_INVALID_INDEX)
            return false;

        pa.setDefaultSink(monoSink);
        return true;
    }

    const QList<uint32_t> mods = pa.findMonoModuleIndices();
    bool allUnloaded = true;
    for (uint32_t idx : mods) {
        if (!pa.unloadModule(idx))
            allUnloaded = false;
    }

    const QString prev = readMonoPrevSinkFile(prevFile);
    if (!prev.isEmpty() && prev != monoSink && isValidPulseSinkName(prev))
        pa.setDefaultSink(prev);
    return allUnloaded;
#else
    Q_UNUSED(enabled);
    return false;
#endif
}

bool AudioBridge::setDefaultAudioNode(const QString &nodeName, bool isSource)
{
    if (!isValidPulseSinkName(nodeName))
        return false;

#ifdef LERP_HAVE_PULSE
    PulseSession pa;
    if (!pa.connect())
        return false;

    QString targetName = nodeName;
    if (isAllAsciiDigits(nodeName)) {
        const QString byId = isSource
            ? pa.findSourceNameByObjectId(nodeName)
            : pa.findSinkNameByObjectId(nodeName);
        if (byId.isEmpty() || !isValidPulseSinkName(byId))
            return false;
        targetName = byId;
    }

    return isSource ? pa.setDefaultSource(targetName) : pa.setDefaultSink(targetName);
#else
    Q_UNUSED(isSource);
    return false;
#endif
}

QVector<lerp::core::AudioStreamInfo> AudioBridge::appStreams() const
{
    return buildAppStreams();
}

void AudioBridge::refreshAppStreams()
{
    m_async.run(
        QStringLiteral("appStreams"),
        []() { return buildAppStreams(); },
        [this](QVector<lerp::core::AudioStreamInfo> streams) {
            emit appStreamsReady(streams);
        });
}

bool AudioBridge::setAppStreamVolume(quint32 index, bool isInput, double volume)
{
    if (!std::isfinite(volume))
        return false;
    const double clamped = std::clamp(volume, 0.0, 1.5);

#ifdef LERP_HAVE_PULSE
    PulseSession pa;
    if (!pa.connect())
        return false;
    const auto paVol = static_cast<pa_volume_t>(
        std::llround(clamped * static_cast<double>(PA_VOLUME_NORM)));
    return pa.setStreamVolume(index, isInput, paVol);
#else
    Q_UNUSED(index);
    Q_UNUSED(isInput);
    Q_UNUSED(clamped);
    return false;
#endif
}

bool AudioBridge::setAppStreamMuted(quint32 index, bool isInput, bool muted)
{
#ifdef LERP_HAVE_PULSE
    PulseSession pa;
    if (!pa.connect())
        return false;
    return pa.setStreamMuted(index, isInput, muted);
#else
    Q_UNUSED(index);
    Q_UNUSED(isInput);
    Q_UNUSED(muted);
    return false;
#endif
}

void AudioBridge::playTestSound(const QString &channel)
{
    const QString target = channel.trimmed();
    const QStringList pathDirs =
        qEnvironmentVariable("PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts);
    m_async.run(
        QStringLiteral("testSound"),
        [target, pathDirs]() {
            playTestSoundSync(target, pathDirs);
            return true;
        },
        [](bool) {});
}


AudioBridge::AudioBridge(QObject *parent)
    : QObject(parent)
{
}

void AudioBridge::cancelPending()
{
    m_async.cancelAll();
}
