#include "AudioBridge.h"
#include "DBusHelpers.h"
#include "PosixHelpers.h"

#include <QByteArrayView>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QStringList>

#include <algorithm>
#include <cmath>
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
    const QString stateHome = LerpPosix::xdgDir("XDG_STATE_HOME", QStringLiteral(".local/state"));
    return stateHome + QStringLiteral("/lerp/a11y-audio-prev-sink");
}

bool writeMonoPrevSinkFile(const QString &filePath, const QString &sinkName)
{
    constexpr QFileDevice::Permissions kMode0600 =
        QFileDevice::ReadOwner | QFileDevice::WriteOwner;
    return LerpPosix::writeAtomicFile(filePath, sinkName.toUtf8() + '\n', 0700, kMode0600);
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
    const auto bytes = LerpPosix::readFileBoundedNoFollow(filePath, kMaxPrevSinkBytes, true);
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

    QString defaultSinkName()
    {
        struct State
        {
            QString sink;
        } st;

        pa_operation *op = pa_context_get_server_info(
            m_ctx,
            [](pa_context *, const pa_server_info *info, void *userdata) {
                auto *s = static_cast<State *>(userdata);
                if (info && info->default_sink_name)
                    s->sink = QString::fromUtf8(info->default_sink_name);
            },
            &st);
        waitOperation(op);
        return st.sink;
    }

    struct SinkSnapshot
    {
        bool valid = false;
        QString name;
        pa_cvolume volume{};
        pa_channel_map channelMap{};
    };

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
                s->volume = info->volume;
                s->channelMap = info->channel_map;
            },
            &snap);
        waitOperation(op);
        return snap;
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
        LerpPosix::xdgDir("XDG_DATA_HOME", QStringLiteral(".local/share")),
        qEnvironmentVariable("PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts),
    };
}

QVariantMap buildSoundInfo(const SoundContext &ctx)
{
    QVariantMap out;
    out.insert(QStringLiteral("player"), findAudioPlayer(ctx.pathDirs));

    bool pulseOk = false;
    double balance = 0.0;

#ifdef LERP_HAVE_PULSE
    PulseSession pa;
    if (pa.connect()) {
        pulseOk = true;
        const QString defSink = pa.defaultSinkName();
        const PulseSession::SinkSnapshot snap = pa.getSink(defSink);
        if (snap.valid
            && pa_cvolume_valid(&snap.volume)
            && pa_channel_map_valid(&snap.channelMap)
            && pa_cvolume_compatible_with_channel_map(&snap.volume, &snap.channelMap)
            && pa_channel_map_can_balance(&snap.channelMap)) {
            const float b = pa_cvolume_get_balance(&snap.volume, &snap.channelMap);
            if (std::isfinite(b))
                balance = std::clamp(static_cast<double>(b), -1.0, 1.0);
        }
    }
#endif

    out.insert(QStringLiteral("pulseAvailable"), pulseOk);
    out.insert(QStringLiteral("pactl"), pulseOk ? QStringLiteral("1") : QStringLiteral("0"));
    out.insert(QStringLiteral("balance"), balance);

    const QStringList soundDirs = {
        ctx.dataHome + QStringLiteral("/sounds/lerp"),
        QStringLiteral("/usr/share/sounds/freedesktop/stereo"),
    };
    out.insert(QStringLiteral("sounds"), AudioBridge::scanAlertSounds(soundDirs));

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


QVariantMap AudioBridge::soundInfo() const
{
    return buildSoundInfo(captureSoundContext());
}

void AudioBridge::refreshSoundInfo()
{
    const SoundContext ctx = captureSoundContext();
    m_async.run(
        QStringLiteral("soundInfo"),
        [ctx]() { return buildSoundInfo(ctx); },
        [this](QVariantMap info) { emit soundInfoReady(info); });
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


AudioBridge::AudioBridge(QObject *parent)
    : QObject(parent)
{
}

void AudioBridge::cancelPending()
{
    m_async.cancelAll();
}
