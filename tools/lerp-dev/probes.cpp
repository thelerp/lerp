#include "probes.h"
#include "io.h"

#include <QByteArray>
#include <QFile>

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <sys/xattr.h>

namespace {

constexpr qsizetype kMaxPpmBytes = 1024 * 1024;

bool readNextPpmToken(const QByteArray &data, qsizetype &pos, QByteArray *token)
{
    const qsizetype n = data.size();
    while (pos < n) {
        const unsigned char c = static_cast<unsigned char>(data.at(pos));
        if (c == '#') {
            while (pos < n && data.at(pos) != '\n')
                ++pos;
            if (pos < n)
                ++pos;
            continue;
        }
        if (std::isspace(c)) {
            ++pos;
            continue;
        }
        break;
    }
    if (pos >= n)
        return false;

    const qsizetype start = pos;
    while (pos < n) {
        const unsigned char c = static_cast<unsigned char>(data.at(pos));
        if (std::isspace(c) || c == '#')
            break;
        ++pos;
    }
    *token = data.mid(start, pos - start);
    return !token->isEmpty();
}

int capabilityBit(const QString &capName)
{
    QString low = capName.trimmed().toLower();
    if (low.startsWith(QLatin1String("cap_")))
        low.remove(0, 4);

    static constexpr struct {
        const char *name;
        int bit;
    } kCaps[] = {
        {"dac_override", 1},
        {"dac_read_search", 2},
        {"net_bind_service", 10},
        {"net_admin", 12},
        {"net_raw", 13},
        {"sys_rawio", 17},
        {"sys_ptrace", 19},
        {"sys_admin", 21},
        {"sys_nice", 23},
    };
    for (const auto &entry : kCaps) {
        if (low == QLatin1String(entry.name))
            return entry.bit;
    }

    bool ok = false;
    const int num = low.toInt(&ok);
    return (ok && num >= 0 && num < 64) ? num : -1;
}

uint32_t readLe32(const unsigned char *p)
{
    return static_cast<uint32_t>(p[0])
        | (static_cast<uint32_t>(p[1]) << 8)
        | (static_cast<uint32_t>(p[2]) << 16)
        | (static_cast<uint32_t>(p[3]) << 24);
}

struct AvCodecHeader {
    const char *name;
    const char *long_name;
    int type;
};

} // namespace

int ppmPixelMain(const QStringList &)
{
    QFile in;
    if (!in.open(stdin, QIODevice::ReadOnly))
        return 1;
    QByteArray data;
    while (data.size() < kMaxPpmBytes) {
        const QByteArray chunk = in.read(kMaxPpmBytes - data.size());
        if (chunk.isEmpty())
            break;
        data.append(chunk);
    }
    if (data.isEmpty())
        return 1;

    qsizetype pos = 0;
    QByteArray magic, wTok, hTok, maxTok;
    if (!readNextPpmToken(data, pos, &magic) || magic != "P6")
        return 1;
    if (!readNextPpmToken(data, pos, &wTok) || !readNextPpmToken(data, pos, &hTok)
        || !readNextPpmToken(data, pos, &maxTok)) {
        return 1;
    }

    bool okW = false, okH = false, okM = false;
    const int width = wTok.toInt(&okW);
    const int height = hTok.toInt(&okH);
    const int maxval = maxTok.toInt(&okM);
    if (!okW || !okH || !okM || width <= 0 || height <= 0 || maxval <= 0 || maxval > 65535)
        return 1;

    // Skip optional comment before the single whitespace separator after maxval.
    while (pos < data.size() && data.at(pos) == '#') {
        while (pos < data.size() && data.at(pos) != '\n')
            ++pos;
    }
    if (pos >= data.size() || !std::isspace(static_cast<unsigned char>(data.at(pos))))
        return 1;
    ++pos;

    unsigned int r = 0, g = 0, b = 0;
    if (maxval <= 255) {
        if (pos + 3 > data.size())
            return 1;
        r = static_cast<unsigned char>(data.at(pos));
        g = static_cast<unsigned char>(data.at(pos + 1));
        b = static_cast<unsigned char>(data.at(pos + 2));
        if (maxval != 255) {
            r = (r * 255U) / static_cast<unsigned int>(maxval);
            g = (g * 255U) / static_cast<unsigned int>(maxval);
            b = (b * 255U) / static_cast<unsigned int>(maxval);
        }
    } else {
        if (pos + 6 > data.size())
            return 1;
        const unsigned int r16 = (static_cast<unsigned int>(static_cast<unsigned char>(data.at(pos))) << 8)
            | static_cast<unsigned int>(static_cast<unsigned char>(data.at(pos + 1)));
        const unsigned int g16 = (static_cast<unsigned int>(static_cast<unsigned char>(data.at(pos + 2))) << 8)
            | static_cast<unsigned int>(static_cast<unsigned char>(data.at(pos + 3)));
        const unsigned int b16 = (static_cast<unsigned int>(static_cast<unsigned char>(data.at(pos + 4))) << 8)
            | static_cast<unsigned int>(static_cast<unsigned char>(data.at(pos + 5)));
        r = (r16 * 255U) / static_cast<unsigned int>(maxval);
        g = (g16 * 255U) / static_cast<unsigned int>(maxval);
        b = (b16 * 255U) / static_cast<unsigned int>(maxval);
    }

    char hex[16];
    std::snprintf(hex, sizeof(hex), "#%02X%02X%02X\n", r & 0xFFU, g & 0xFFU, b & 0xFFU);
    out() << QLatin1String(hex);
    return 0;
}

int probeCapMain(const QStringList &args)
{
    if (args.size() < 2) {
        err() << "usage: lerp-dev probe-cap <path> <cap_name>\n";
        return 1;
    }

    const int bit = capabilityBit(args.at(1));
    if (bit < 0)
        return 1;

    unsigned char buf[64] = {};
    const QByteArray pathBytes = args.at(0).toUtf8();
    const ssize_t n = ::getxattr(pathBytes.constData(), "security.capability", buf, sizeof(buf));
    if (n < 8)
        return 1;

    if (bit < 32) {
        const uint32_t permittedLo = readLe32(buf + 4);
        return (permittedLo & (1U << static_cast<unsigned int>(bit))) ? 0 : 1;
    }
    if (n < 20)
        return 1;
    const uint32_t permittedHi = readLe32(buf + 12);
    return (permittedHi & (1U << static_cast<unsigned int>(bit - 32))) ? 0 : 1;
}

int probeAvcodecMain(const QStringList &args)
{
    if (args.isEmpty() || args.first().isEmpty()) {
        err() << "usage: lerp-dev probe-avcodec <libname>\n";
        return 1;
    }

    const QByteArray libBytes = args.first().toUtf8();
    void *handle = ::dlopen(libBytes.constData(), RTLD_LAZY);
    if (!handle)
        return 1;

    using IterateFn = const AvCodecHeader *(*)(void **);
    using IsEncoderFn = int (*)(const AvCodecHeader *);

    auto iterate = reinterpret_cast<IterateFn>(::dlsym(handle, "av_codec_iterate"));
    auto isEncoder = reinterpret_cast<IsEncoderFn>(::dlsym(handle, "av_codec_is_encoder"));
    if (!iterate || !isEncoder) {
        ::dlclose(handle);
        return 1;
    }

    QStringList names;
    void *opaque = nullptr;
    while (const AvCodecHeader *codec = iterate(&opaque)) {
        if (codec->type == 0 && isEncoder(codec) && codec->name != nullptr)
            names.append(QString::fromUtf8(codec->name));
    }

    ::dlclose(handle);
    out() << QLatin1Char(' ') << names.join(QLatin1Char(' ')) << QStringLiteral(" \n");
    return 0;
}
