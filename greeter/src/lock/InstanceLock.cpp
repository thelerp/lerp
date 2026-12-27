#include "InstanceLock.hpp"

#include <QByteArray>
#include <QDir>

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>

namespace lerp::greeter {

InstanceLock::~InstanceLock() {
  release();
}

QString InstanceLock::defaultLockPath() {
  const QString rt = qEnvironmentVariable("XDG_RUNTIME_DIR");
  if (!rt.isEmpty()) {
    return QDir(rt).filePath(QStringLiteral("lerp-lock.lock"));
  }
  return QStringLiteral("/tmp/lerp-lock-%1.lock").arg(static_cast<qulonglong>(::getuid()));
}

bool InstanceLock::acquire(const QString& path) {
  release();
  const QString target = path.isEmpty() ? defaultLockPath() : path;
  const QByteArray native = target.toLocal8Bit();

  const int fd = ::open(native.constData(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (fd < 0) {
    return false;
  }

  int lockRc = 0;
  do {
    lockRc = ::flock(fd, LOCK_EX | LOCK_NB);
  } while (lockRc != 0 && errno == EINTR);
  if (lockRc != 0) {
    ::close(fd);
    return false;
  }

  if (::ftruncate(fd, 0) == 0) {
    char pidBuf[32];
    const int n = std::snprintf(pidBuf, sizeof(pidBuf), "%ld\n", static_cast<long>(::getpid()));
    if (n > 0) {
      const ssize_t written = ::write(fd, pidBuf, static_cast<std::size_t>(n));
      Q_UNUSED(written);
    }
  }

  m_fd = fd;
  m_path = target;
  return true;
}

void InstanceLock::release() noexcept {
  if (m_fd >= 0) {
    ::close(m_fd);
    m_fd = -1;
  }
}

} // namespace lerp::greeter
