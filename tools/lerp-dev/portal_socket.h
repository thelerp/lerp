#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

struct ScopedFd {
    int fd = -1;

    ScopedFd() = default;
    explicit ScopedFd(int f) : fd(f) {}
    ~ScopedFd() { close(); }

    ScopedFd(const ScopedFd &) = delete;
    ScopedFd &operator=(const ScopedFd &) = delete;

    ScopedFd(ScopedFd &&other) noexcept : fd(other.fd) { other.fd = -1; }
    ScopedFd &operator=(ScopedFd &&other) noexcept
    {
        if (this != &other) {
            close();
            fd = other.fd;
            other.fd = -1;
        }
        return *this;
    }

    bool valid() const { return fd >= 0; }
    void close();
};

enum class PortalReadStatus {
    Matched,
    Eof,
    Error,
};

QString getPortalRuntimeDir();
ScopedFd connectPortalSocket(int timeoutSec = 300);
bool sendPortalMessage(int fd, const QJsonObject &payload);
PortalReadStatus readPortalReply(int fd,
                                 const QString &expectedType,
                                 const QString &expectedReqId,
                                 QJsonObject *outMsg);
bool execHelperBinary(const QString &binary, const QStringList &args);
